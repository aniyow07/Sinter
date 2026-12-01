// Mixer: the render-ahead worker fills one ring per slot, the audio thread (played here by the
// test) reads them in step, applies faders and mutes, and limits the sum.

#include "audio/mixer.h"
#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <thread>
#include <vector>

using namespace sinter;

namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

// A part whose beats are every 0.5 s from 0 (120 BPM, Beat 1 = beat 0), at 48 kHz.
PartSource part(std::vector<float> mono)
{
    PartSource p;
    p.channels = {std::move(mono)};
    p.sampleRate = kRate;
    std::vector<double> beats;
    for (int i = 0; i < 40; ++i) beats.push_back(0.5 * i);
    p.warp = dsp::BeatWarp(beats, 0);
    return p;
}

std::vector<float> sine(double hz, double amplitude, double seconds)
{
    std::vector<float> x(static_cast<size_t>(seconds * kRate));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    return x;
}

// Plays `seconds` as the audio thread would (faster than real time, waiting for the worker).
// `beforeBlock(framesSoFar)` runs on this thread before each block.
std::vector<float> play(Mixer& mixer, double seconds, const std::function<void(size_t)>& beforeBlock = {})
{
    std::vector<float> left;
    std::vector<float> l(kBlock), r(kBlock);
    while (left.size() < static_cast<size_t>(seconds * kRate)) {
        if (beforeBlock) beforeBlock(left.size());
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        float* out[] = {l.data(), r.data()};
        const double before = mixer.masterBeat();
        {
            [[maybe_unused]] const rt::ScopedRealtime realtime;  // debug builds: any allocation in render() stops the test
            mixer.render(out, 2, kBlock);
        }
        if (mixer.masterBeat() != before) left.insert(left.end(), l.begin(), l.end());  // a block was read
        std::this_thread::sleep_for(std::chrono::microseconds(4000));  // ~1.3x real time (debug is slow)
    }
    return left;
}

}  // namespace

TEST_CASE("mixer: count-in bar, then Beat 1 on master beat 0, no underruns")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    Mixer::Setup setup;
    setup.slots[1] = part(std::vector<float>(static_cast<size_t>(kRate * 10), 0.0f));  // silent; only clicks
    setup.masterBpm = 120.0;
    mixer.start(std::move(setup));
    const auto left = play(mixer, 3.2);
    const auto status = mixer.status();
    mixer.stop();
    CHECK(status.underruns == 0);
    CHECK(status.playing);

    // Clicks every 0.5 s from frame 0 (master beat -4); Beat 1 (loud) at beats -4 and 0.
    // The limiter delays everything by 104 frames (2.2 ms), inside the 10 ms windows.
    auto peak = [&](double seconds) {
        float m = 0.0f;
        const auto at = static_cast<size_t>(seconds * kRate);
        for (size_t i = at; i < at + 480 && i < left.size(); ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    for (int k = 1; k < 7; ++k) {  // click 0 is under the 10 ms fade-in
        const bool beatOne = k % 4 == 0;
        INFO("click " << k);
        CHECK(peak(k * 0.5) > (beatOne ? 0.5f : 0.1f));
        CHECK(peak(k * 0.5) < (beatOne ? 0.9f : 0.3f));
        CHECK(peak(k * 0.5 - 0.02) < 0.05f);  // silence just before each click
    }
}

TEST_CASE("mixer: three loud slots are limited to -1 dBTP")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    for (auto& slot : setup.slots) slot = part(sine(220.0, 0.9, 10.0));  // each nearly full scale
    mixer.start(std::move(setup));
    const auto left = play(mixer, 4.0);  // 2 s count-in, then the slots
    const auto status = mixer.status();
    mixer.stop();
    float peak = 0.0f;
    for (const float v : left) peak = std::max(peak, std::abs(v));
    MESSAGE("three slots at -0.9 dBFS each: output peak " << 20.0 * std::log10(peak) << " dBFS, limiter gain "
                                                          << status.limiterGain);
    CHECK(peak <= 0.8913f);
    CHECK(peak > 0.85f);
    CHECK(status.limiterGain < 0.5f);
    CHECK(status.underruns == 0);
}

TEST_CASE("mixer: a mute fades out in 10 ms without a click, a fader change too")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 10.0));
    mixer.start(std::move(setup));
    // Block boundaries, after the 2 s count-in (the part starts at master beat 0).
    constexpr size_t kMuteAt = 563 * kBlock, kGainAt = 657 * kBlock;
    const auto left = play(mixer, 4.0, [&](size_t frames) {
        if (frames == kMuteAt) mixer.setMute(0, true);
        if (frames == kGainAt) {
            mixer.setMute(0, false);
            mixer.setGain(0, 0.5f);
        }
    });
    mixer.stop();
    // A 100 Hz sine at 0.25 moves at most 0.0033 per sample: a jump would be a click.
    float jump = 0.0f;
    for (size_t i = 1; i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.005f);
    auto level = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(kMuteAt - 4800, kMuteAt) > 0.2f);
    CHECK(level(kMuteAt + 1000, kGainAt) < 0.005f);   // -46 dB 21 ms after the mute (low-cut ringing)
    CHECK(level(kMuteAt + 4800, kGainAt) < 0.0005f);  // silent from 100 ms
    CHECK(level(kGainAt + 4800, kGainAt + 14400) == doctest::Approx(0.125f).epsilon(0.05));  // half gain
}

TEST_CASE("mixer: a swap lands on the next bar line with a 10 ms crossfade and no click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 12.0));
    mixer.start(std::move(setup));
    CHECK_FALSE(mixer.swap(3, std::nullopt));  // no such slot

    // Asked for at about 2.6 s (master beat 1.2): lands on the next bar line, beat 4 =
    // output frame (4 + 4) * 24000, plus the limiter's 104 frames.
    constexpr size_t kAskAt = 488 * kBlock;
    double pendingBeat = 0.0;
    bool swapped = false;
    const auto left = play(mixer, 5.0, [&](size_t frames) {
        if (frames == kAskAt) swapped = mixer.swap(0, part(sine(100.0, 0.5, 12.0)));
        if (frames == kAskAt + 20 * kBlock) pendingBeat = mixer.pendingSwapBeat(0);
    });
    const double after = mixer.pendingSwapBeat(0);
    mixer.stop();
    CHECK(swapped);
    CHECK(pendingBeat == 4.0);
    CHECK(std::isnan(after));  // done

    constexpr size_t kBar = 8 * 24000 + 104, kFade = 480;
    auto level = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(kBar - kFade - 4800, kBar - kFade) == doctest::Approx(0.25f).epsilon(0.05));  // old part to the fade
    CHECK(level(kBar, kBar + 4800) == doctest::Approx(0.5f).epsilon(0.05));                  // new part from the bar
    float jump = 0.0f;
    for (size_t i = 1; i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.01f);  // a 100 Hz sine at 0.5 moves at most 0.0066 per sample
}

TEST_CASE("mixer: loudness matching scales each part, and switches to raw without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 10.0));
    setup.slots[0]->matchGain = 0.5f;
    mixer.start(std::move(setup));
    constexpr size_t kRawAt = 600 * kBlock;  // 3.2 s, the part started at 2 s
    const auto left = play(mixer, 4.5, [&](size_t frames) {
        if (frames == kRawAt) mixer.setMatched(false);
    });
    mixer.setMatched(true);
    mixer.stop();
    float jump = 0.0f;
    for (size_t i = 1; i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.005f);
    auto level = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(kRawAt - 19200, kRawAt) == doctest::Approx(0.125f).epsilon(0.05));          // matched: -6 dB
    CHECK(level(kRawAt + 14400, kRawAt + 28800) == doctest::Approx(0.25f).epsilon(0.05));   // raw (heard ~0.1 s later)
}
