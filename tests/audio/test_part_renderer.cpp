// PartRenderer: a part rendered onto a master grid at another tempo and sample rate must put
// its beats on the master beats, after the stretcher's latency is compensated.

#include "audio/part_renderer.h"

#include <doctest/doctest.h>

#include "audio/audio_file.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <numbers>
#include <vector>

using namespace sinter;

namespace {

// Clicks (10 ms of 2 kHz) on every beat of a part at `partBpm` from 0.3 s, rendered onto a
// `masterBpm` grid at `outRate`. Returns the mean and the worst offset (seconds, + = late) of
// each click's energy centre from its master beat.
std::pair<double, double> clickOffsets(double srcRate, double partBpm, double outRate, double masterBpm, double semitones = 0.0)
{
    const double beat = 60.0 / partBpm;
    std::vector<double> beats;
    for (int i = 0; i < 80; ++i) beats.push_back(0.3 + beat * i);
    const int click = static_cast<int>(0.010 * srcRate);
    std::vector<float> mono(static_cast<size_t>((beats.back() + 1.0) * srcRate));
    for (const double t : beats) {
        const auto at = static_cast<size_t>(std::llround(t * srcRate));
        for (int i = 0; i < click; ++i)
            mono[at + static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 2000.0 * i / srcRate));
    }
    PartSource source;
    source.channels = {mono, mono};
    source.sampleRate = srcRate;
    source.warp = dsp::BeatWarp(beats, 0);
    source.transposeSemitones = semitones;
    PartRenderer part(std::move(source), outRate, 512);

    const double beatsPerFrame = masterBpm / 60.0 / outRate;
    const double masterBeat = 60.0 / masterBpm;
    part.start(-1.0, beatsPerFrame);  // master beat k is at output (k + 1) beats
    const int total = static_cast<int>(22.0 * masterBeat * outRate);
    std::vector<float> left(static_cast<size_t>(total)), right(static_cast<size_t>(total));
    for (int at = 0; at < total; at += 512) {
        float* out[] = {left.data() + at, right.data() + at};
        part.render(out, std::min(512, total - at));
    }
    REQUIRE(part.masterBeat() == doctest::Approx(-1.0 + total * beatsPerFrame));

    // The click lasts 10 ms in the song, 10 ms / stretch at the output: its centre is half that.
    const double centre = 0.005 * partBpm / masterBpm;
    double sum = 0.0, worst = 0.0;
    const int clicks = 20;
    for (int k = 0; k < clicks; ++k) {
        const double want = (k + 1) * masterBeat;
        const auto lo = static_cast<int>((want - 0.4 * masterBeat) * outRate);
        const auto hi = static_cast<int>((want + 0.4 * masterBeat) * outRate);
        double energy = 0.0, moment = 0.0;
        for (int i = lo; i < hi; ++i) {
            const double e = static_cast<double>(left[static_cast<size_t>(i)]) * left[static_cast<size_t>(i)];
            energy += e;
            moment += e * i;
        }
        REQUIRE(energy > 1.0);
        const double offset = moment / energy / outRate - centre - want;
        sum += offset;
        if (std::abs(offset) > std::abs(worst)) worst = offset;
    }
    return {sum / clicks, worst};
}

}  // namespace

TEST_CASE("part renderer: clicks land on the master grid")
{
    struct Case { double srcRate, partBpm, outRate, masterBpm, semitones; };
    for (const Case c : {Case{44100, 120, 44100, 120, 0}, Case{44100, 120, 48000, 120, 0}, Case{44100, 100, 48000, 120, 0},
                         Case{44100, 140, 48000, 120, 0}, Case{48000, 125, 48000, 90, 3}}) {
        const auto [mean, worst] = clickOffsets(c.srcRate, c.partBpm, c.outRate, c.masterBpm, c.semitones);
        MESSAGE(c.partBpm << " BPM @ " << c.srcRate << " -> " << c.masterBpm << " BPM @ " << c.outRate << ", "
                          << c.semitones << " st: mean " << mean * 1000.0 << " ms, worst " << worst * 1000.0 << " ms");
        CHECK(std::abs(worst) < 0.002);  // 2 ms; measured under 0.5 ms
    }
}

// Speed on a real song: the first MP3 in data/songs that has beats in data/golden/beats, the
// whole song at 125 BPM, 5 semitones up. Skipped without them. Release build for real numbers.
TEST_CASE("bench: a real song through the part renderer")
{
    namespace fs = std::filesystem;
    const fs::path repo = SINTER_SOURCE_DIR;
    std::vector<fs::path> songs;
    if (fs::is_directory(repo / "data/songs")) {
        for (const auto& entry : fs::directory_iterator(repo / "data/songs"))
            if (entry.path().extension() == ".mp3" && fs::exists(repo / "data/golden/beats" / entry.path().stem() / "beats.f32"))
                songs.push_back(entry.path());
    }
    if (songs.empty()) {
        MESSAGE("skipped: needs data/golden/beats and data/songs");
        return;
    }
    const fs::path song = *std::min_element(songs.begin(), songs.end());
    const fs::path golden = repo / "data/golden/beats" / song.stem();
    auto readF32 = [](const fs::path& p) {
        std::ifstream in(p, std::ios::binary);
        std::vector<float> v(fs::file_size(p) / sizeof(float));
        in.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
        return std::vector<double>(v.begin(), v.end());
    };
    const auto beats = readF32(golden / "beats.f32");
    const auto downs = readF32(golden / "downbeats.f32");
    const int rawFirst = static_cast<int>(std::lower_bound(beats.begin(), beats.end(), downs.front() - 1e-4) - beats.begin());
    // Beat-to-beat speed jumps in the first minute, before and after cleaning.
    auto worstJump = [](const std::vector<double>& b) {
        double worst = 0.0;
        for (size_t i = 2; i < b.size() && b[i] < 60.0; ++i)
            worst = std::max(worst, std::max((b[i] - b[i - 1]) / (b[i - 1] - b[i - 2]), (b[i - 1] - b[i - 2]) / (b[i] - b[i - 1])));
        return worst;
    };
    const auto cleaned = dsp::cleanBeats(beats, rawFirst);
    MESSAGE("first minute: biggest beat-to-beat tempo jump x" << worstJump(beats) << " raw, x" << worstJump(cleaned.beats)
                                                             << " cleaned; " << beats.size() << " -> " << cleaned.beats.size() << " beats");
    const int first = cleaned.firstDownbeat;
    DecodeResult decoded = decodeAudioFile(song.string());
    REQUIRE(decoded.audio);
    PartSource source;
    source.channels = std::move(decoded.audio->channels);
    source.sampleRate = decoded.audio->sampleRate;
    source.warp = dsp::BeatWarp(cleaned.beats, first);
    source.transposeSemitones = 5.0;
    PartRenderer part(std::move(source), 48000.0, 512);
    const double bpf = 125.0 / 60.0 / 48000.0;
    part.start(-4.0, bpf);
    std::vector<float> l(512), r(512);
    float* out[] = {l.data(), r.data()};
    const double blockSeconds = 512.0 / 48000.0;
    double total = 0.0, worst = 0.0, worstAt = 0.0;
    int slow = 0, blocks = 0;
    while (part.masterBeat() < static_cast<double>(cleaned.beats.size() - first)) {
        const auto t0 = std::chrono::steady_clock::now();
        part.render(out, 512);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        total += s;
        ++blocks;
        if (s > worst) { worst = s; worstAt = blocks * blockSeconds; }
        if (s > blockSeconds * 0.5) ++slow;
    }
    MESSAGE(blocks << " blocks (" << blocks * blockSeconds << " s of output): " << total << " s to render ("
                   << 100.0 * total / (blocks * blockSeconds) << "% of real time), worst block " << worst * 1000.0
                   << " ms at " << worstAt << " s (a block is " << blockSeconds * 1000.0 << " ms), " << slow
                   << " blocks over half real time");
}

TEST_CASE("section loop: a section's start and end rounded to bar lines of the warp")
{
    std::vector<double> beats;
    for (int i = 0; i < 64; ++i) beats.push_back(0.3 + 0.5 * i);  // Beat 1 = beat 0 at 0.3 s, bars of 2 s
    const dsp::BeatWarp warp(beats, 0);
    auto loop = sectionLoop(warp, 4.25, 12.4, 4);  // about bar 2 to bar 6
    CHECK(loop.start == 8.0);
    CHECK(loop.end == 24.0);
    loop = sectionLoop(warp, 0.0, 0.9, 4);  // shorter than a bar: still one bar
    CHECK(loop.start == 0.0);
    CHECK(loop.end == 4.0);
    const dsp::BeatWarp half(beats, 0, 0.5);  // 2 master beats per song beat: song bars are 2 master bars
    loop = sectionLoop(half, 4.3, 8.3, 4);
    CHECK(loop.start == 16.0);
    CHECK(loop.end == 32.0);
}

TEST_CASE("part renderer: an offset plays a later part of the song at the same master beat")
{
    const double rate = 48000.0;
    std::vector<double> beats;
    for (int i = 0; i < 40; ++i) beats.push_back(0.5 * i);
    std::vector<float> mono(static_cast<size_t>(20.0 * rate), 0.0f);
    for (size_t i = static_cast<size_t>(8.0 * rate); i < static_cast<size_t>(9.0 * rate); ++i) mono[i] = 0.5f;  // 8-9 s
    PartSource source;
    source.channels = {mono};
    source.sampleRate = rate;
    source.warp = dsp::BeatWarp(beats, 0);
    PartRenderer part(std::move(source), rate, 512);
    part.start(0.0, 120.0 / 60.0 / rate, 16.0);  // part beat 16 = 8 s at master beat 0
    std::vector<float> left(512), right(512);
    float* out[] = {left.data(), right.data()};
    float level = 0.0f;
    for (int block = 0; block < 60; ++block) {  // 0.64 s
        part.render(out, 512);
        if (block > 10) level = std::max(level, *std::max_element(left.begin(), left.end()));
    }
    CHECK(level == doctest::Approx(0.5f).epsilon(0.1));
    CHECK(part.partOffset() == 16.0);
}
