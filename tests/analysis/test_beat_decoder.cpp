// Beat and bar decoder: synthetic songs (steady, tempo drift, beatless gap, 3/4, a short bar,
// double-time hi-hats) and parity with tools/export/beat_decoder.py on the golden logits
// (skipped without data/golden/beats/<song>/decoded_beats.f64).

#include "analysis/beat_decoder.h"
#include "analysis/beat_tracker.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

using namespace sinter::analysis;
namespace fs = std::filesystem;

namespace {

constexpr double kFps = 50.0;

struct Activations {
    std::vector<double> beat, down;
};

// Beats at the given frames (Beat 1 where isDown), as a soft bump on a low floor.
Activations synth(int frames, const std::vector<double>& beatFrames, const std::vector<char>& isDown, double height = 0.9)
{
    Activations a{std::vector<double>(static_cast<size_t>(frames), 0.01), std::vector<double>(static_cast<size_t>(frames), 0.005)};
    for (size_t i = 0; i < beatFrames.size(); ++i)
        for (int d = -2; d <= 2; ++d) {
            const int f = static_cast<int>(std::lround(beatFrames[i])) + d;
            if (f < 0 || f >= frames) continue;
            const double v = height * std::exp(-0.5 * (f - beatFrames[i]) * (f - beatFrames[i]) / 0.5);
            a.beat[static_cast<size_t>(f)] = std::max(a.beat[static_cast<size_t>(f)], v);
            if (isDown[i]) a.down[static_cast<size_t>(f)] = std::max(a.down[static_cast<size_t>(f)], v * 0.95);
        }
    return a;
}

std::vector<double> grid(double first, double period, int count)
{
    std::vector<double> f;
    for (int i = 0; i < count; ++i) f.push_back(first + i * period);
    return f;
}

std::vector<char> everyNth(size_t count, int meter, int phase = 0)
{
    std::vector<char> d(count);
    for (size_t i = 0; i < count; ++i) d[i] = static_cast<int>(i) % meter == phase;
    return d;
}

// Largest distance (seconds) from each wanted beat to the nearest decoded one.
double worstMiss(const std::vector<double>& got, const std::vector<double>& wantFrames)
{
    double worst = 0.0;
    for (double w : wantFrames) {
        double best = 1e9;
        for (double g : got) best = std::min(best, std::abs(g - w / kFps));
        worst = std::max(worst, best);
    }
    return worst;
}

std::vector<double> readF64(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<double> data(fs::file_size(path) / sizeof(double));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(double)));
    return data;
}

std::vector<double> readF32AsSigmoid(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<float> data(fs::file_size(path) / sizeof(float));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(float)));
    std::vector<double> out(data.size());
    for (size_t i = 0; i < data.size(); ++i) out[i] = 1.0 / (1.0 + std::exp(-static_cast<double>(data[i])));
    return out;
}

}  // namespace

TEST_CASE("decoder: a steady 4/4 song gives every beat and every Beat 1")
{
    const auto frames = grid(20.0, 25.0, 64);  // 120 BPM
    const auto down = everyNth(frames.size(), 4, 1);
    const auto a = synth(1700, frames, down);
    const DecodedBeats d = decodeBeats(a.beat, a.down);
    CHECK(d.meter == 4);
    REQUIRE(d.beats.size() == frames.size());
    CHECK(worstMiss(d.beats, frames) < 0.005);
    REQUIRE(d.downbeats.size() == 16);
    CHECK(d.downbeats.front() == doctest::Approx(45.0 / kFps).epsilon(0.001));
}

TEST_CASE("decoder: 3/4 is found")
{
    const auto frames = grid(10.0, 30.0, 60);  // 100 BPM
    const auto a = synth(1900, frames, everyNth(frames.size(), 3));
    const DecodedBeats d = decodeBeats(a.beat, a.down);
    CHECK(d.meter == 3);
    CHECK(d.beats.size() == frames.size());
    CHECK(d.downbeats.size() == 20);
}

TEST_CASE("decoder: double-time hi-hats in the middle are not followed")
{
    auto frames = grid(20.0, 40.0, 48);  // 75 BPM
    const auto down = everyNth(frames.size(), 4);
    auto a = synth(2000, frames, down);
    // Strong off-beats for 3 bars in the middle, as loud as the beats.
    std::vector<double> offs;
    for (int i = 16; i < 28; ++i) offs.push_back(frames[static_cast<size_t>(i)] + 20.0);
    const auto h = synth(2000, offs, std::vector<char>(offs.size(), 0), 0.7);
    for (size_t i = 0; i < a.beat.size(); ++i) a.beat[i] = std::max(a.beat[i], h.beat[i]);
    const DecodedBeats d = decodeBeats(a.beat, a.down);
    CHECK(d.beats.size() == frames.size());
    CHECK(worstMiss(d.beats, frames) < 0.01);
    CHECK(d.downbeats.size() == 12);
}

TEST_CASE("decoder: a beatless gap is filled at the song's tempo, Beat 1 in step")
{
    const auto all = grid(20.0, 25.0, 80);
    const auto allDown = everyNth(all.size(), 4);
    std::vector<double> heard;
    std::vector<char> heardDown;
    for (size_t i = 0; i < all.size(); ++i)
        if (i < 32 || i >= 48) {  // four bars without any beat
            heard.push_back(all[i]);
            heardDown.push_back(allDown[i]);
        }
    const auto a = synth(2100, heard, heardDown);
    const DecodedBeats d = decodeBeats(a.beat, a.down);
    REQUIRE(d.beats.size() == all.size());
    CHECK(worstMiss(d.beats, all) < 0.01);
    CHECK(d.downbeats.size() == 20);
}

TEST_CASE("decoder: a single 2-beat bar keeps its beats")
{
    std::vector<double> frames;
    std::vector<char> down;
    double f = 20.0;
    for (int bar = 0; bar < 16; ++bar) {
        const int beats = bar == 8 ? 2 : 4;
        for (int b = 0; b < beats; ++b) {
            frames.push_back(f);
            down.push_back(b == 0);
            f += 25.0;
        }
    }
    const auto a = synth(1700, frames, down);
    const DecodedBeats d = decodeBeats(a.beat, a.down);
    CHECK(d.beats.size() == frames.size());
    CHECK(worstMiss(d.beats, frames) < 0.01);
}

TEST_CASE("decoder: beat timing between frames")
{
    const auto frames = grid(20.3, 24.6, 64);  // ~121.95 BPM, off the frame grid
    const auto a = synth(1700, frames, everyNth(frames.size(), 4));
    const DecodedBeats d = decodeBeats(a.beat, a.down);
    REQUIRE(d.beats.size() == frames.size());
    CHECK(worstMiss(d.beats, frames) < 0.004);  // well under one frame (20 ms)
}

TEST_CASE("decoder: silence and empty input give no beats")
{
    CHECK(decodeBeats(std::vector<double>{}, std::vector<double>{}).beats.empty());
    const std::vector<double> quiet(1000, 0.01);
    CHECK(decodeBeats(quiet, quiet).beats.empty());
}

TEST_CASE("decoder: mix and drum stem combine to the larger per frame")
{
    const std::vector<double> mix{0.1, 0.8, 0.3}, drums{0.5, 0.2};
    CHECK(combineActivations(mix, drums) == std::vector<double>{0.5, 0.8});
}

TEST_CASE("golden: the decoder matches tools/export/beat_decoder.py")
{
    const fs::path dir = fs::path(SINTER_SOURCE_DIR) / "data" / "golden" / "beats";
    int songs = 0;
    if (fs::is_directory(dir))
        for (const auto& entry : fs::directory_iterator(dir)) {
            const fs::path song = entry.path();
            if (!fs::exists(song / "decoded_beats.f64")) continue;
            ++songs;
            const auto beat = readF32AsSigmoid(song / "beat_logits.f32");
            const auto down = readF32AsSigmoid(song / "downbeat_logits.f32");
            const auto wantBeats = readF64(song / "decoded_beats.f64");
            const auto wantDowns = readF64(song / "decoded_downbeats.f64");
            const DecodedBeats got = decodeBeats(beat, down);
            INFO(song.filename().string());
            REQUIRE(got.beats.size() == wantBeats.size());
            REQUIRE(got.downbeats.size() == wantDowns.size());
            double worst = 0.0;
            for (size_t i = 0; i < wantBeats.size(); ++i) worst = std::max(worst, std::abs(got.beats[i] - wantBeats[i]));
            for (size_t i = 0; i < wantDowns.size(); ++i) worst = std::max(worst, std::abs(got.downbeats[i] - wantDowns[i]));
            CHECK(worst < 1e-9);
        }
    if (songs == 0) MESSAGE("skipped: run uv run --project tools tools/export/beat_decoder.py");
}

TEST_CASE("beat quality: steady songs pass, uneven bars or gaps are shaky")
{
    std::vector<double> beats;
    for (int i = 0; i < 64; ++i) beats.push_back(0.5 * i);
    std::vector<std::int32_t> downs;
    for (int i = 0; i < 64; i += 4) downs.push_back(i);
    BeatQuality q = beatQuality(beats, downs);
    CHECK(q.beatsPerBar == 4);
    CHECK(q.oddGaps == 0.0);
    CHECK(q.irregularBars == 0.0);
    CHECK_FALSE(q.shaky);

    // One 2-beat bar in 16 (6%): shaky.
    std::vector<std::int32_t> uneven{0, 4, 8, 12, 16, 20, 24, 28, 30, 34, 38, 42, 46, 50, 54, 58, 62};
    q = beatQuality(beats, uneven);
    CHECK(q.irregularBars == doctest::Approx(1.0 / 16.0));
    CHECK(q.shaky);

    // Rubato: every fourth gap 30% longer.
    std::vector<double> loose{0.0};
    for (int i = 1; i < 64; ++i) loose.push_back(loose.back() + (i % 4 == 0 ? 0.65 : 0.5));
    q = beatQuality(loose, downs);
    CHECK(q.oddGaps > 0.2);
    CHECK(q.shaky);

    CHECK_FALSE(beatQuality(std::vector<double>{}, std::vector<std::int32_t>{}).shaky);
}
