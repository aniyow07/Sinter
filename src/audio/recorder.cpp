#include "audio/recorder.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>

namespace sinter {

namespace {

constexpr std::size_t kRingFrames = 1 << 18;  // 5.5 s at 48 kHz: room for a slow disk
constexpr int kChunk = 8192;                  // frames the writer moves per step
constexpr float kSilence = 1e-5f;             // -100 dBFS: below this counts as silence

juce::File toJuce(const std::filesystem::path& path) { return juce::File(juce::String(path.wstring().c_str())); }

std::filesystem::path fromJuce(const juce::File& file)
{
    return std::filesystem::path(file.getFullPathName().toWideCharPointer());
}

// "Sinter 2026-12-01 07-30-12": local time, safe in file names, sorts by date.
std::string baseName()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[64];
    std::strftime(text, sizeof(text), "Sinter %Y-%m-%d %H-%M-%S", &local);
    return text;
}

}  // namespace

struct Recorder::Files {
    std::vector<std::unique_ptr<juce::AudioFormatWriter>> writers;  // [0] mix, then one per stem
    std::vector<std::filesystem::path> paths;
    std::vector<bool> sounded;  // per file: something above kSilence was written (writer thread)
};

Recorder::Recorder(int stemSlots)
{
    for (int i = 0; i < 1 + stemSlots; ++i) rings_.push_back(std::make_unique<AudioRing>(kRingFrames));
    scratch_.assign(rings_.size() * 2, std::vector<float>(kChunk));
}

Recorder::~Recorder() { stop(); }

std::filesystem::path Recorder::defaultFolder()
{
    return fromJuce(juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Sinter"));
}

bool Recorder::start(const Options& options, double sampleRate)
{
    if (armed_.load() || writer_.joinable()) return true;
    auto fail = [&](std::string message) {
        std::lock_guard lock(statusMutex_);
        error_ = std::move(message);
        return false;
    };
    if (!(sampleRate > 0.0)) return fail("Recorder: no audio device");

    const juce::File folder = toJuce(options.folder);
    if (!folder.createDirectory()) return fail("Cannot create the folder " + folder.getFullPathName().toStdString());

    // A new name every second; add a number if two recordings start within one.
    std::string base = baseName();
    const std::string mixExtension = options.format == Format::Flac ? ".flac" : ".wav";
    for (int n = 2; folder.getChildFile(juce::String::fromUTF8((base + mixExtension).c_str())).exists(); ++n)
        base = baseName() + " (" + std::to_string(n) + ")";

    auto files = std::make_unique<Files>();
    auto failAndClean = [&](std::string message) {  // no half-made recordings left behind
        auto paths = files->paths;
        files.reset();
        for (const auto& path : paths) toJuce(path).deleteFile();
        return fail(std::move(message));
    };
    const int count = options.stems ? static_cast<int>(rings_.size()) : 1;
    for (int i = 0; i < count; ++i) {
        const bool mix = i == 0;
        const bool flac = mix && options.format == Format::Flac;
        const std::string name = mix ? base + mixExtension : base + " slot " + std::to_string(i) + ".wav";
        const juce::File file = folder.getChildFile(juce::String::fromUTF8(name.c_str()));
        auto fileStream = std::make_unique<juce::FileOutputStream>(file);
        if (!fileStream->openedOk()) return failAndClean("Cannot write " + name);
        std::unique_ptr<juce::OutputStream> stream = std::move(fileStream);

        auto writerOptions = juce::AudioFormatWriterOptions{}.withSampleRate(sampleRate).withNumChannels(2);
        writerOptions = flac ? writerOptions.withBitsPerSample(24)
                             : writerOptions.withBitsPerSample(32).withSampleFormat(
                                   juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        juce::WavAudioFormat wav;
        juce::FlacAudioFormat flacFormat;
        juce::AudioFormat& format = flac ? static_cast<juce::AudioFormat&>(flacFormat) : wav;
        std::unique_ptr<juce::AudioFormatWriter> writer = format.createWriterFor(stream, writerOptions);
        if (!writer) {
            file.deleteFile();
            return failAndClean("Cannot create a writer for " + name);
        }
        files->writers.push_back(std::move(writer));
        files->paths.push_back(fromJuce(file));
        files->sounded.push_back(false);
    }

    // Nobody pushes or reads now (not armed, no writer): drop whatever an earlier run left.
    for (auto& ring : rings_) ring->skipTo(ring->writePosition());
    files_ = std::move(files);
    heardSound_ = false;
    dropped_.store(0);
    written_.store(0);
    sampleRate_.store(sampleRate);
    {
        std::lock_guard lock(statusMutex_);
        error_.clear();
    }
    finishing_.store(false);
    writer_ = std::thread([this] { writerLoop(); });
    stems_.store(options.stems, std::memory_order_relaxed);
    armed_.store(true);  // seq_cst: pairs with beginBlock()
    return true;
}

std::vector<std::filesystem::path> Recorder::stop()
{
    if (!writer_.joinable()) return {};
    armed_.store(false);  // seq_cst
    // A block that saw armed_ == true may still be pushing: wait for it (at most one callback).
    while (busy_.load()) std::this_thread::yield();
    finishing_.store(true);
    writer_.join();  // drains every ring first

    std::vector<std::filesystem::path> paths = files_->paths;
    const std::vector<bool> sounded = files_->sounded;
    files_.reset();  // closes the files (JUCE writes the headers on destruction)
    if (written_.load() == 0) {  // nothing was heard: no empty files
        for (const auto& path : paths) toJuce(path).deleteFile();
        paths.clear();
    } else {  // stems of slots that never made a sound: no silent files
        std::vector<std::filesystem::path> kept{paths.front()};
        for (std::size_t i = 1; i < paths.size(); ++i) {
            if (sounded[i]) kept.push_back(paths[i]);
            else toJuce(paths[i]).deleteFile();
        }
        paths = std::move(kept);
    }
    std::lock_guard lock(statusMutex_);
    lastFiles_ = paths;
    return paths;
}

Recorder::Status Recorder::status() const
{
    Status s;
    s.recording = armed_.load();
    const double rate = sampleRate_.load();
    s.seconds = rate > 0.0 ? static_cast<double>(written_.load()) / rate : 0.0;
    s.droppedFrames = dropped_.load();
    std::lock_guard lock(statusMutex_);
    s.error = error_;
    s.lastFiles = lastFiles_;
    return s;
}

bool Recorder::beginBlock() noexcept
{
    busy_.store(true);     // seq_cst, before reading armed_: stop() cannot miss this block
    return armed_.load();  // seq_cst
}

void Recorder::endBlock() noexcept { busy_.store(false, std::memory_order_release); }

void Recorder::push(AudioRing& ring, const float* left, const float* right, int frames) noexcept
{
    const int n = ring.write(left, right, frames);
    if (n < frames) dropped_.fetch_add(frames - n, std::memory_order_relaxed);
}

void Recorder::pushMix(const float* left, const float* right, int frames) noexcept
{
    push(*rings_[0], left, right, frames);
}

void Recorder::pushStem(int slot, const float* left, const float* right, int frames) noexcept
{
    const auto i = static_cast<std::size_t>(slot) + 1;
    if (i < rings_.size()) push(*rings_[i], left, right, frames);
}

void Recorder::writerLoop()
{
    while (true) {
        const bool last = finishing_.load();  // read before draining: nothing arrives after it
        while (drain(kChunk)) {}
        if (last) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

bool Recorder::drain(int maxFrames)
{
    const std::size_t count = files_->writers.size();
    // Only frames every open file has, so the files never slip against each other.
    std::int64_t available = maxFrames;
    for (std::size_t i = 0; i < count; ++i) available = std::min(available, rings_[i]->available());
    const int frames = static_cast<int>(available);
    if (frames <= 0) return false;
    for (std::size_t i = 0; i < count; ++i) rings_[i]->read(scratch_[2 * i].data(), scratch_[2 * i + 1].data(), frames);

    int from = 0;
    if (!heardSound_) {  // skip silence until the mix makes a sound
        const float* l = scratch_[0].data();
        const float* r = scratch_[1].data();
        while (from < frames && std::abs(l[from]) < kSilence && std::abs(r[from]) < kSilence) ++from;
        if (from == frames) return true;
        heardSound_ = true;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const float* channels[] = {scratch_[2 * i].data() + from, scratch_[2 * i + 1].data() + from};
        if (!files_->sounded[i])
            for (int f = 0; f < frames - from && !files_->sounded[i]; ++f)
                files_->sounded[i] = std::abs(channels[0][f]) >= kSilence || std::abs(channels[1][f]) >= kSilence;
        if (!files_->writers[i]->writeFromFloatArrays(channels, 2, frames - from)) {
            std::lock_guard lock(statusMutex_);
            if (error_.empty()) error_ = "Write failed (disk full?): " + toJuce(files_->paths[i]).getFullPathName().toStdString();
        }
    }
    written_.fetch_add(frames - from, std::memory_order_relaxed);
    return true;
}

}  // namespace sinter
