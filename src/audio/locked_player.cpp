#include "audio/locked_player.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace sinter {

namespace {

constexpr int kBlock = 512;             // worker render block
constexpr double kAheadSeconds = 0.10;  // how far the worker keeps ahead of playback
constexpr double kFadeSeconds = 0.010;
constexpr int kMaxDeviceBlock = 8192;

}  // namespace

LockedPlayer::LockedPlayer()
    : ring_(1 << 15)  // 0.68 s at 48 kHz: the 100 ms look-ahead plus slack
{
    mixLeft_.resize(kBlock);
    mixRight_.resize(kBlock);
    partLeft_.resize(kBlock);
    partRight_.resize(kBlock);
    readLeft_.resize(kMaxDeviceBlock);
    readRight_.resize(kMaxDeviceBlock);
}

LockedPlayer::~LockedPlayer() { stop(); }

void LockedPlayer::start(Setup setup)
{
    stop();
    const double rate = deviceRate_.load();
    if (!(rate > 0.0)) throw std::logic_error("LockedPlayer: prepare() first");
    parts_.clear();
    for (auto& part : setup.parts) parts_.push_back(std::make_unique<PartRenderer>(std::move(part), rate, kBlock));

    const double beatsPerFrame = setup.masterBpm / 60.0 / rate;
    const double startBeat = -static_cast<double>(setup.beatsPerBar);  // one bar of count-in
    for (auto& part : parts_) part->start(startBeat, beatsPerFrame);
    clicker_ = Clicker{setup.beatsPerBar, rate};
    clicks_ = setup.clicks;
    workerBeat_ = startBeat;

    // The worker is stopped and the audio thread only reads, so the write position is stable.
    startPosition_.store(ring_.writePosition());
    startBeat_.store(startBeat);
    beatsPerFrame_.store(beatsPerFrame);
    underruns_.store(0);
    generation_.fetch_add(1, std::memory_order_release);
    active_.store(true, std::memory_order_release);
    quit_.store(false);
    worker_ = std::thread([this] { workerLoop(); });
}

void LockedPlayer::stop()
{
    active_.store(false, std::memory_order_release);
    if (worker_.joinable()) {
        quit_.store(true);
        worker_.join();
    }
}

LockedPlayer::Status LockedPlayer::status() const
{
    Status s;
    s.playing = active_.load();
    const int64_t heard = std::max<int64_t>(ring_.readPosition() - startPosition_.load(), 0);
    s.masterBeat = startBeat_.load() + static_cast<double>(heard) * beatsPerFrame_.load();
    s.underruns = underruns_.load();
    return s;
}

void LockedPlayer::workerLoop()
{
    const double rate = deviceRate_.load();
    const double beatsPerFrame = beatsPerFrame_.load();
    const auto ahead = static_cast<int64_t>(kAheadSeconds * rate);
    while (!quit_.load()) {
        if (ring_.available() >= ahead) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        std::fill(mixLeft_.begin(), mixLeft_.end(), 0.0f);
        std::fill(mixRight_.begin(), mixRight_.end(), 0.0f);
        for (auto& part : parts_) {
            float* out[] = {partLeft_.data(), partRight_.data()};
            part->render(out, kBlock);
            for (size_t i = 0; i < kBlock; ++i) {
                mixLeft_[i] += partLeft_[i];
                mixRight_[i] += partRight_[i];
            }
        }
        if (clicks_) clicker_.add(mixLeft_.data(), mixRight_.data(), kBlock, workerBeat_, beatsPerFrame);
        workerBeat_ += kBlock * beatsPerFrame;
        int written = 0;
        while (written < kBlock && !quit_.load()) {  // the check above leaves room; this is a guard
            written += ring_.write(mixLeft_.data() + written, mixRight_.data() + written, kBlock - written);
            if (written < kBlock) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

// The same sounds as Player's addClicks: Beat 1 a long loud 2 kHz beep, other beats a short 1 kHz tick.
void LockedPlayer::Clicker::add(float* left, float* right, int frames, double beatStart, double beatsPerFrame) noexcept
{
    constexpr double kTwoPi = 6.283185307179586;
    const auto length = static_cast<int64_t>(0.12 * sampleRate);
    // First whole beat at or after this block's first frame.
    double beat = std::ceil(beatStart - 1e-9);
    auto nextClick = static_cast<int>(std::llround((beat - beatStart) / beatsPerFrame));
    for (int i = 0; i < frames; ++i) {
        if (i == nextClick) {
            const auto whole = static_cast<int64_t>(beat);
            beatOne = ((whole % beatsPerBar) + beatsPerBar) % beatsPerBar == 0;
            age = 0;
            beat += 1.0;
            nextClick = static_cast<int>(std::llround((beat - beatStart) / beatsPerFrame));
        }
        if (age < 0) continue;
        const double t = static_cast<double>(age) / sampleRate;
        const double frequency = beatOne ? 2000.0 : 1000.0;
        const double level = beatOne ? 0.8 : 0.2;
        const double decay = beatOne ? 0.040 : 0.005;
        const auto v = static_cast<float>(level * std::exp(-t / decay) * std::sin(kTwoPi * frequency * t));
        left[i] += v;
        right[i] += v;
        if (++age >= length) age = -1;
    }
}

void LockedPlayer::prepare(double sampleRate, int /*maxBlockSize*/)
{
    deviceRate_.store(sampleRate);
    gain_.prepare(sampleRate, kFadeSeconds);
    gain_.reset(0.0f);
}

void LockedPlayer::render(float* const* out, int numChannels, int numFrames) noexcept
{
    const uint32_t generation = generation_.load(std::memory_order_acquire);
    if (generation != seenGeneration_) {  // a new start(): drop what is left of the old one
        seenGeneration_ = generation;
        ring_.skipTo(startPosition_.load(std::memory_order_acquire));
        primed_ = false;
        gain_.reset(0.0f);
    }
    const bool active = active_.load(std::memory_order_acquire);
    gain_.setTarget(active ? 1.0f : 0.0f);
    if (!active && gain_.isSettled()) {  // silent: discard what the stopped worker left
        ring_.skipTo(ring_.writePosition());
        return;
    }
    if (active && !primed_) {  // wait for the worker to get ahead before the first sound
        const auto half = static_cast<int64_t>(kAheadSeconds * 0.5 * deviceRate_.load(std::memory_order_relaxed));
        if (ring_.available() < half) return;
        primed_ = true;
    }

    for (int done = 0; done < numFrames;) {
        const int want = std::min(numFrames - done, kMaxDeviceBlock);
        const int got = ring_.read(readLeft_.data(), readRight_.data(), want);
        for (int i = 0; i < got; ++i) {
            const float g = gain_.next();
            out[0][done + i] += readLeft_[static_cast<size_t>(i)] * g;
            if (numChannels > 1) out[1][done + i] += readRight_[static_cast<size_t>(i)] * g;
        }
        if (got < want) {
            if (active) underruns_.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        done += got;
    }
}

}  // namespace sinter
