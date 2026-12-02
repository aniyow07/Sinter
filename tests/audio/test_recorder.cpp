// Recorder: what the audio thread pushes comes back from the files sample for sample, without
// the leading silence; through the Mixer, the file is exactly what was heard, minus the clicks.

#include "audio/audio_file.h"
#include "audio/mixer.h"
#include "audio/recorder.h"
#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <thread>
#include <vector>

using namespace sinter;

namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

// A fresh, empty folder for one test.
std::filesystem::path testFolder(const char* name)
{
    const auto folder = std::filesystem::temp_directory_path() / "sinter_tests" / name;
    std::filesystem::remove_all(folder);
    return folder;
}

std::string utf8(const std::filesystem::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

AudioData readBack(const std::filesystem::path& path)
{
    auto decoded = decodeAudioFile(utf8(path));
    REQUIRE_MESSAGE(decoded.audio, decoded.error);
    return std::move(*decoded.audio);
}

// Pushes `left`/`right` the way the mixer's render() does, one block at a time.
void pushAll(Recorder& recorder, const std::vector<float>& left, const std::vector<float>& right, bool stem = false)
{
    for (size_t at = 0; at < left.size(); at += kBlock) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, left.size() - at));
        [[maybe_unused]] const rt::ScopedRealtime realtime;  // debug builds: pushing must not allocate
        if (recorder.beginBlock()) {
            if (stem) recorder.pushStem(0, left.data() + at, right.data() + at, n);
            recorder.pushMix(left.data() + at, right.data() + at, n);
        }
        recorder.endBlock();
    }
}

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

// Plays the mixer as the audio thread would; returns the left channel of every block it read.
std::vector<float> play(Mixer& mixer, double seconds)
{
    std::vector<float> left;
    std::vector<float> l(kBlock), r(kBlock);
    while (left.size() < static_cast<size_t>(seconds * kRate)) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        float* out[] = {l.data(), r.data()};
        const double before = mixer.masterBeat();
        {
            [[maybe_unused]] const rt::ScopedRealtime realtime;
            mixer.render(out, 2, kBlock);
        }
        if (mixer.masterBeat() != before) left.insert(left.end(), l.begin(), l.end());
        std::this_thread::sleep_for(std::chrono::microseconds(4000));
    }
    return left;
}

}  // namespace

TEST_CASE("recorder: WAV comes back sample-exact, leading silence left out")
{
    const auto folder = testFolder("recorder_wav");
    Recorder recorder(1);
    REQUIRE(recorder.start({folder, Recorder::Format::Wav, false}, kRate));
    CHECK(recorder.recording());

    std::vector<float> left(5000, 0.0f), right(5000, 0.0f);  // 1000 frames of silence, then a ramp
    for (size_t i = 1000; i < left.size(); ++i) {
        left[i] = static_cast<float>(i) / 5000.0f;
        right[i] = -left[i];
    }
    pushAll(recorder, left, right);
    const auto files = recorder.stop();
    REQUIRE(files.size() == 1);
    CHECK(files[0].extension() == ".wav");
    CHECK(recorder.status().droppedFrames == 0);

    const AudioData back = readBack(files[0]);
    CHECK(back.sampleRate == kRate);
    REQUIRE(back.numChannels() == 2);
    REQUIRE(back.numFrames() == 4000);
    for (size_t i = 0; i < 4000; ++i) {
        REQUIRE(back.channels[0][i] == left[i + 1000]);
        REQUIRE(back.channels[1][i] == right[i + 1000]);
    }
}

TEST_CASE("recorder: FLAC is 24-bit lossless, stems are WAV and line up with the mix")
{
    const auto folder = testFolder("recorder_flac");
    Recorder recorder(1);
    REQUIRE(recorder.start({folder, Recorder::Format::Flac, true}, kRate));
    const auto x = sine(440.0, 0.5, 1.0);
    pushAll(recorder, x, x, true);
    const auto files = recorder.stop();
    REQUIRE(files.size() == 2);
    CHECK(files[0].extension() == ".flac");
    CHECK(files[1].extension() == ".wav");

    const AudioData mix = readBack(files[0]);
    const AudioData stem = readBack(files[1]);
    REQUIRE(mix.numFrames() == stem.numFrames());
    // The sine starts at exactly 0, so the first frame is skipped as silence.
    REQUIRE(mix.numFrames() == static_cast<std::int64_t>(x.size()) - 1);
    float worst = 0.0f;
    for (size_t i = 0; i < x.size() - 1; ++i) {
        worst = std::max(worst, std::abs(mix.channels[0][i] - x[i + 1]));
        REQUIRE(stem.channels[0][i] == x[i + 1]);
    }
    CHECK(worst < 1.0f / (1 << 22));  // 24-bit rounding
}

TEST_CASE("recorder: nothing heard leaves no files; not armed means nothing is pushed")
{
    const auto folder = testFolder("recorder_empty");
    Recorder recorder(1);
    const std::vector<float> loud(1000, 0.5f);
    pushAll(recorder, loud, loud);  // before start: ignored
    REQUIRE(recorder.start({folder, Recorder::Format::Wav, false}, kRate));
    const std::vector<float> silent(1000, 0.0f);
    pushAll(recorder, silent, silent);
    CHECK(recorder.stop().empty());
    CHECK(std::filesystem::is_empty(folder));
}

TEST_CASE("recorder: through the mixer, the file is exactly what was heard, without the clicks")
{
    const auto folder = testFolder("recorder_mixer");
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(220.0, 0.9, 10.0));
    setup.slots[2] = part(sine(330.0, 0.9, 10.0));  // two loud slots: the limiter works
    REQUIRE(mixer.recorder().start({folder, Recorder::Format::Wav, true}, mixer.sampleRate()));
    mixer.start(std::move(setup));
    const auto heard = play(mixer, 4.0);
    mixer.stop();
    {  // the stop fade (play() would wait forever: the beat stops moving once it is silent)
        std::vector<float> l(kBlock), r(kBlock);
        float* out[] = {l.data(), r.data()};
        for (int b = 0; b < 10; ++b) mixer.render(out, 2, kBlock);
    }
    const auto files = mixer.recorder().stop();
    // The mix and the two slots that played; the six silent slots leave no file.
    REQUIRE(files.size() == 3);
    CHECK(files[1].filename().string().ends_with(" slot 1.wav"));
    CHECK(files[2].filename().string().ends_with(" slot 3.wav"));
    size_t left = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(folder)) ++left;
    CHECK(left == 3);

    const AudioData mix = readBack(files[0]);
    size_t first = 0;
    while (first < heard.size() && std::abs(heard[first]) < 1e-5f) ++first;
    REQUIRE(first < heard.size());
    REQUIRE(mix.numFrames() >= static_cast<std::int64_t>(heard.size() - first));
    for (size_t i = first; i < heard.size(); ++i) REQUIRE(mix.channels[0][i - first] == heard[i]);

    // Stems: same length as the mix, and loud.
    for (size_t s = 1; s < files.size(); ++s) {
        const AudioData stem = readBack(files[s]);
        CHECK(stem.numFrames() == mix.numFrames());
        float peak = 0.0f;
        for (const float v : stem.channels[0]) peak = std::max(peak, std::abs(v));
        INFO("file " << s);
        CHECK(peak > 0.5f);
    }
}

TEST_CASE("recorder: the metronome is heard but not recorded")
{
    const auto folder = testFolder("recorder_clicks");
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(true);
    Mixer::Setup setup;
    setup.slots[1] = part(std::vector<float>(static_cast<size_t>(kRate * 10), 0.0f));  // silent; only clicks
    REQUIRE(mixer.recorder().start({folder, Recorder::Format::Wav, false}, mixer.sampleRate()));
    mixer.start(std::move(setup));
    const auto heard = play(mixer, 2.5);
    mixer.stop();
    float peak = 0.0f;
    for (const float v : heard) peak = std::max(peak, std::abs(v));
    CHECK(peak > 0.5f);                        // the clicks played
    CHECK(mixer.recorder().stop().empty());    // and nothing was recorded
}
