// Exporter: the file is what the live mixer plays from beat 0, exactly as long as asked, and a
// cancelled or failed export leaves nothing behind.

#include "audio/audio_file.h"
#include "audio/exporter.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace sinter;

namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 512;
#ifdef NDEBUG
constexpr std::chrono::milliseconds kLivePace{8};   // per block of 10.7 ms
#else
constexpr std::chrono::milliseconds kLivePace{60};  // the debug worker needs longer
#endif
constexpr size_t kBar = 96000;  // 120 BPM

std::filesystem::path testFolder(const char* name)
{
    const auto folder = std::filesystem::temp_directory_path() / "sinter_tests" / name;
    std::filesystem::remove_all(folder);
    return folder;
}

PartSource part(double hz, double amplitude, double seconds, double beat = 0.5)
{
    PartSource p;
    std::vector<float> x(static_cast<size_t>(seconds * kRate));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    p.channels = {std::move(x)};
    p.sampleRate = kRate;
    std::vector<double> beats;
    for (int i = 0; i < 80; ++i) beats.push_back(beat * i);
    p.warp = dsp::BeatWarp(beats, 0);
    return p;
}

// Stretched, transposed, looped and loud enough to limit: everything that could differ.
Mixer::Setup setup()
{
    Mixer::Setup s;
    s.slots[0] = part(220.0, 0.8, 30.0);
    s.slots[2] = part(331.0, 0.7, 30.0, 0.45);
    s.slots[2]->transposeSemitones = 2.0;
    s.slots[2]->matchGain = 0.7f;
    s.slots[5] = part(97.0, 0.5, 30.0);
    s.slots[5]->loop = PartSource::SectionLoop{4.0, 8.0};
    s.slots[6] = part(500.0, 0.5, 30.0);
    return s;
}

ExportJob job(const std::filesystem::path& folder)
{
    ExportJob j;
    j.load = setup;
    j.gains.fill(1.0f);
    j.gains[2] = 0.6f;
    j.mutes[6] = true;
    j.sampleRate = kRate;
    j.bars = 3;
    j.folder = folder;
    j.name = "test";
    return j;
}

Exporter::Status wait(const Exporter& exporter)
{
    for (int i = 0; i < 12000; ++i) {
        if (exporter.status().state != Exporter::State::Running) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return exporter.status();
}

AudioData readBack(const std::filesystem::path& path)
{
    const auto s = path.u8string();
    auto decoded = decodeAudioFile(std::string(s.begin(), s.end()));
    REQUIRE_MESSAGE(decoded.audio, decoded.error);
    return std::move(*decoded.audio);
}

int filesIn(const std::filesystem::path& folder)
{
    if (!std::filesystem::exists(folder)) return 0;
    int n = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(folder)) ++n;
    return n;
}

}  // namespace

TEST_CASE("exporter: the file is what the live mixer plays, sample for sample")
{
    const auto folder = testFolder("export_live");
    Exporter exporter;
    const ExportJob j = job(folder);
    REQUIRE(exporter.start(j));
    CHECK_FALSE(exporter.start(j));  // one at a time
    const auto status = wait(exporter);
    REQUIRE_MESSAGE(status.state == Exporter::State::Done, status.error);
    const auto file = readBack(status.file);
    REQUIRE(file.channels[0].size() == 3 * kBar);

    Mixer live;  // with its real worker thread, played block by block
    live.prepare(kRate, kBlock);
    live.setClicks(false);
    for (int s = 0; s < Mixer::kSlots; ++s) {
        live.setGain(s, j.gains[static_cast<size_t>(s)]);
        live.setMute(s, j.mutes[static_cast<size_t>(s)]);
    }
    live.start(setup());
    std::vector<float> heard, l(kBlock), r(kBlock);
    while (heard.size() < 4 * kBar + 4800) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        float* out[] = {l.data(), r.data()};
        const double before = live.masterBeat();
        live.render(out, 2, kBlock);
        if (live.masterBeat() != before) heard.insert(heard.end(), l.begin(), l.end());
        std::this_thread::sleep_for(kLivePace);
    }
    const auto skip = kBar + static_cast<size_t>(live.beatClock().latencyFrames);
    const auto liveStatus = live.status();
    live.stop();
    REQUIRE(liveStatus.underruns == 0);
    CHECK(liveStatus.limiterGain < 0.99f);  // the limiter worked too
    float worst = 0.0f, loudest = 0.0f;
    for (size_t f = 48; f < 3 * kBar - 480; ++f) {  // between the 1 ms fade-in and 10 ms fade-out
        worst = std::max(worst, std::abs(file.channels[0][f] - heard[skip + f]));
        loudest = std::max(loudest, std::abs(heard[skip + f]));
    }
    CHECK(worst == 0.0f);
    CHECK(loudest > 0.5f);
    CHECK(file.channels[0].back() == 0.0f);
    CHECK(filesIn(folder) == 1);  // no .part left
}

TEST_CASE("exporter: the fade-out covers its bars and ends in silence; FLAC; names never overwrite")
{
    const auto folder = testFolder("export_fade");
    ExportJob j = job(folder);
    j.format = AudioFormat::Flac;
    j.bars = 4;
    j.fadeBars = 2;
    Exporter exporter;
    REQUIRE(exporter.start(j));
    const auto first = wait(exporter);
    REQUIRE_MESSAGE(first.state == Exporter::State::Done, first.error);
    const auto audio = readBack(first.file);
    REQUIRE(audio.channels[0].size() == 4 * kBar);
    auto peak = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(audio.channels[0][i]));
        return m;
    };
    const float full = peak(kBar, 2 * kBar);
    CHECK(peak(3 * kBar - 4800, 3 * kBar) < 0.62f * full);  // halfway down
    CHECK(peak(3 * kBar - 4800, 3 * kBar) > 0.35f * full);
    CHECK(peak(4 * kBar - 480, 4 * kBar) < 0.001f);

    REQUIRE(exporter.start(j));
    const auto second = wait(exporter);
    CHECK(second.state == Exporter::State::Done);
    CHECK(second.file != first.file);
    CHECK(filesIn(folder) == 2);
}

TEST_CASE("exporter: cancelled or failed, no file is left")
{
    const auto folder = testFolder("export_cancel");
    Exporter exporter;
    ExportJob j = job(folder);
    j.bars = 2000;
    REQUIRE(exporter.start(j));
    for (int i = 0; i < 1000 && exporter.status().progress == 0.0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(filesIn(folder) == 1);  // writing
    exporter.cancel();
    CHECK(wait(exporter).state == Exporter::State::Cancelled);
    CHECK(filesIn(folder) == 0);

    j.load = []() -> Mixer::Setup { throw std::runtime_error("no such stem"); };
    REQUIRE(exporter.start(j));
    const auto status = wait(exporter);
    CHECK(status.state == Exporter::State::Failed);
    CHECK(status.error == "no such stem");
    CHECK(filesIn(folder) == 0);
}

TEST_CASE("exporter: 32 bars of eight stretched parts render faster than real time")
{
    ExportJob j = job(testFolder("export_speed"));
    j.load = [] {
        Mixer::Setup s;
        for (auto& slot : s.slots) {
            slot = part(220.0, 0.1, 70.0, 0.45);
            slot->transposeSemitones = 1.0;
        }
        return s;
    };
    j.mutes = {};
#ifdef NDEBUG
    j.bars = 32;
#else
    j.bars = 2;  // debug code is several times slower
#endif
    Exporter exporter;
    REQUIRE(exporter.start(j));
    const auto status = wait(exporter);
    REQUIRE_MESSAGE(status.state == Exporter::State::Done, status.error);
    MESSAGE(j.bars << " bars (" << status.seconds << " s), 8 parts: exported in " << status.tookSeconds << " s");
    CHECK(status.seconds == doctest::Approx(2.0 * j.bars));
#ifdef NDEBUG
    CHECK(status.tookSeconds < status.seconds);
#endif
}

TEST_CASE("exporter: file names are valid whatever the titles hold")
{
    CHECK(exportName({"Song A", "Song B", "Song A"}, 16) == "Song A + Song B 16 bars");
    CHECK(exportName({"AC/DC: \"Who?\" <live>|*\\"}, 1) == "AC DC   Who    live 1 bar");
    CHECK(exportName({"a", "b", "c", "d", "e"}, 8) == "a + b + c + 2 more 8 bars");
    CHECK(exportName({"", " ..", "\n"}, 8) == "Sinter 8 bars");
    // Cut at a whole character: 39 letters, then a 2-byte one that does not fit in 40 bytes.
    const std::string accent = "\xC3\xA9";
    CHECK(exportName({std::string(39, 'x') + accent}, 8) == std::string(39, 'x') + " 8 bars");
    // Non-Latin titles survive, on disk too.
    ExportJob j = job(testFolder("export_names"));
    j.bars = 1;
    j.name = exportName({"caf" + accent + " \xE6\x9D\xB1\xE4\xBA\xAC"}, 1);
    Exporter exporter;
    REQUIRE(exporter.start(j));
    const auto status = wait(exporter);
    REQUIRE_MESSAGE(status.state == Exporter::State::Done, status.error);
    CHECK(status.file.filename().u8string() == u8"café 東京 1 bar.wav");
}
