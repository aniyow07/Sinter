// Beat This! host code: chunk layout (values from tools/export/beat_this_host.py), stitching
// with a fake network, peak picking, and the golden data from tools/export/parity_beat_this.py
// (skipped if data/golden/beats or models/beat_this_final0.onnx is missing).

#include "analysis/beat_model.h"
#include "analysis/beat_tracker.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>

using namespace sinter::analysis;
namespace fs = std::filesystem;

namespace {

fs::path repo() { return fs::path(SINTER_SOURCE_DIR); }

std::vector<float> readF32(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<float> data(fs::file_size(path) / sizeof(float));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(float)));
    return data;
}

std::vector<float> readF64AsF32(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<double> data(fs::file_size(path) / sizeof(double));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(double)));
    std::vector<float> out(data.size());
    std::transform(data.begin(), data.end(), out.begin(), [](double x) { return static_cast<float>(x); });
    return out;
}

double relativeDb(std::span<const float> got, std::span<const float> want)
{
    double diff = 0.0, ref = 0.0;
    for (size_t i = 0; i < want.size(); ++i) {
        const double d = static_cast<double>(got[i]) - want[i];
        diff += d * d;
        ref += static_cast<double>(want[i]) * want[i];
    }
    return 10.0 * std::log10(diff / ref);
}

double maxTimeDiff(const std::vector<double>& got, const std::vector<float>& want)
{
    double m = 0.0;
    for (size_t i = 0; i < want.size(); ++i) m = std::max(m, std::abs(got[i] - static_cast<double>(want[i])));
    return m;
}

std::vector<fs::path> goldenSongs()
{
    std::vector<fs::path> songs;
    const fs::path dir = repo() / "data" / "golden" / "beats";
    if (fs::is_directory(dir))
        for (const auto& entry : fs::directory_iterator(dir))
            if (entry.is_directory()) songs.push_back(entry.path());
    return songs;
}

}  // namespace

TEST_CASE("beat chunk starts match beat_this split_piece")
{
    const BeatConfig c;
    CHECK(beatChunkStarts(100, c) == std::vector<int>{-6});
    CHECK(beatChunkStarts(1488, c) == std::vector<int>{-6});
    CHECK(beatChunkStarts(1489, c) == std::vector<int>{-6, -5});
    CHECK(beatChunkStarts(9000, c) == std::vector<int>{-6, 1482, 2970, 4458, 5946, 7434, 7506});
}

TEST_CASE("frame logits stitch chunks back onto the right frames")
{
    // A fake network whose output for each frame is its first mel value: the stitched
    // logits must then equal the input frame by frame, whatever the chunking.
    const BeatConfig c;
    for (int frames : {50, 1488, 1500, 4000}) {
        std::vector<float> spect(static_cast<size_t>(frames) * c.mels, 0.0f);
        for (int t = 0; t < frames; ++t) spect[static_cast<size_t>(t) * c.mels] = static_cast<float>(t + 1);
        int calls = 0;
        const BeatNetwork fake = [&](std::span<const float> x, int n, std::vector<float>& b, std::vector<float>& d) {
            ++calls;
            b.resize(static_cast<size_t>(n));
            d.resize(static_cast<size_t>(n));
            for (int t = 0; t < n; ++t) b[static_cast<size_t>(t)] = d[static_cast<size_t>(t)] = -x[static_cast<size_t>(t) * c.mels];
        };
        std::vector<float> beat, downbeat;
        frameLogits(spect, frames, fake, c, beat, downbeat);
        bool same = true;
        for (int t = 0; t < frames; ++t) same &= beat[static_cast<size_t>(t)] == -static_cast<float>(t + 1);
        CHECK_MESSAGE(same, frames << " frames");
        CHECK(calls == static_cast<int>(beatChunkStarts(frames, c).size()));
    }
}

TEST_CASE("peaks: local maxima above 0, adjacent ones merged")
{
    const std::vector<float> x = {-1, 2, -1, -1, -1, -1, -1, 3, 3, -1, -1, -1, -1, -1, 0.5f, 1, -1, -1, -1, -1};
    // 1: peak. 7, 8: equal adjacent maxima -> 7.5. 15 beats 14 within 3 frames.
    CHECK(pickPeaks(x) == std::vector<double>{1.0, 7.5, 15.0});
    CHECK(pickPeaks(std::vector<float>{-1, -2, -0.5f}).empty());
}

TEST_CASE("Beat 1 snaps to the nearest beat, duplicates removed")
{
    const BeatConfig c;  // 50 fps
    std::vector<float> beat(200, -5.0f), down(200, -5.0f);
    for (int f : {10, 35, 60, 85, 110}) beat[static_cast<size_t>(f)] = 4.0f;
    for (int f : {12, 58, 62}) down[static_cast<size_t>(f)] = 4.0f;  // 12 -> 10, 58 and 62 -> 60
    const Beats b = beatsFromLogits(beat, down, c);
    CHECK(b.beats == std::vector<double>{0.2, 0.7, 1.2, 1.7, 2.2});
    CHECK(b.downbeats == std::vector<double>{0.2, 1.2});
    CHECK(medianBpm(b.beats) == doctest::Approx(120.0));
}

TEST_CASE("golden: log-mel spectrogram matches the Python host code")
{
    const auto songs = goldenSongs();
    if (songs.empty()) {
        MESSAGE("skipped: no data/golden/beats (run tools/export/parity_beat_this.py)");
        return;
    }
    const BeatConfig c;
    for (const auto& song : songs) {
        const auto mono = readF32(song / "mono22k.f32");
        const auto want = readF32(song / "log_mel.f32");
        const auto got = logMel(mono, c);
        REQUIRE(got.size() == want.size());
        const double db = relativeDb(got, want);
        MESSAGE(song.filename().string() << ": log-mel " << db << " dB");
        CHECK(db < -80.0);
    }
}

TEST_CASE("golden: beats from the Python logits match")
{
    const BeatConfig c;
    for (const auto& song : goldenSongs()) {
        const auto beat = readF32(song / "beat_logits.f32");
        const auto down = readF32(song / "downbeat_logits.f32");
        const auto wantBeats = readF32(song / "beats.f32");
        const auto wantDowns = readF32(song / "downbeats.f32");
        const Beats got = beatsFromLogits(beat, down, c);
        REQUIRE(got.beats.size() == wantBeats.size());
        REQUIRE(got.downbeats.size() == wantDowns.size());
        CHECK(maxTimeDiff(got.beats, wantBeats) < 1e-5);
        CHECK(maxTimeDiff(got.downbeats, wantDowns) < 1e-5);
    }
}

TEST_CASE("golden: whole chain with the ONNX network and the bar decoder matches (GPU if possible)")
{
    const fs::path models = repo() / "models";
    const auto songs = goldenSongs();
    if (songs.empty() || !fs::exists(models / "beat_this_final0.onnx")) {
        MESSAGE("skipped: needs data/golden/beats and models/beat_this_final0.onnx");
        return;
    }
    BeatModel model(models);
    for (const auto& song : songs) {
        const auto mono = readF32(song / "mono22k.f32");
        // Bar decoder output from tools/export/beat_decoder.py (float64).
        if (!fs::exists(song / "decoded_beats.f64")) {
            MESSAGE("skipped " << song.filename().string() << ": run tools/export/beat_decoder.py");
            continue;
        }
        const auto wantBeats = readF64AsF32(song / "decoded_beats.f64");
        const auto wantDowns = readF64AsF32(song / "decoded_downbeats.f64");

        const auto start = std::chrono::steady_clock::now();
        const Beats got = model.track(mono);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        MESSAGE(song.filename().string() << ": " << got.beats.size() << " beats (want " << wantBeats.size() << "), "
                                         << got.downbeats.size() << " Beat 1s (want " << wantDowns.size() << "), "
                                         << medianBpm(got.beats) << " BPM, " << seconds << " s");
        REQUIRE(got.beats.size() == wantBeats.size());
        REQUIRE(got.downbeats.size() == wantDowns.size());
        CHECK(maxTimeDiff(got.beats, wantBeats) <= 0.010);
        CHECK(maxTimeDiff(got.downbeats, wantDowns) <= 0.010);
    }
}

TEST_CASE("beat input: stereo 44.1 kHz becomes mono 22.05 kHz")
{
    sinter::separation::Planar stereo(2, std::vector<float>(44100, 0.0f));
    for (size_t i = 0; i < 44100; ++i) {
        stereo[0][i] = 0.5f;
        stereo[1][i] = -0.1f;
    }
    const auto mono = beatInput(stereo, 44100.0);
    CHECK(std::abs(static_cast<int>(mono.size()) - 22050) <= 1);
    CHECK(mono[11025] == doctest::Approx(0.2f).epsilon(0.01));
}
