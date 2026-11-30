// RoFormer and htdemucs host code: chunk layout (values from the Python host code),
// whole-song separation with fake networks, and the golden data from
// tools/export/make_golden.py (skipped if data/golden/separation is missing).

#include "separation/demucs.h"
#include "separation/roformer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>

using namespace sinter::separation;

namespace {

Planar noiseAudio(int channels, size_t length, float level, unsigned seed)
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> dist(0.0f, level);
    Planar x(static_cast<size_t>(channels), std::vector<float>(length));
    for (auto& c : x)
        for (float& v : c) v = dist(rng);
    return x;
}

double maxDifference(const Planar& a, const Planar& b)
{
    double m = 0.0;
    for (size_t c = 0; c < a.size(); ++c)
        for (size_t i = 0; i < a[c].size(); ++i) m = std::max(m, static_cast<double>(std::abs(a[c][i] - b[c][i])));
    return m;
}

// Difference relative to the reference, in dB (-inf when equal).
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

std::filesystem::path goldenDir()
{
    return std::filesystem::path(SINTER_SOURCE_DIR) / "data" / "golden" / "separation";
}

std::vector<float> readGolden(const char* name)
{
    const auto path = goldenDir() / (std::string(name) + ".f32");
    std::ifstream in(path, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "cannot read " << path.string());
    std::vector<float> data(std::filesystem::file_size(path) / sizeof(float));
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(float)));
    return data;
}

}  // namespace

TEST_CASE("RoFormer chunk starts match the Python host code")
{
    CHECK(roformerChunkStarts(1000000, 352800, 88200) ==
          std::vector<int64_t>{0, 88200, 176400, 264600, 352800, 441000, 529200, 617400, 647200});
    CHECK(roformerChunkStarts(352800, 352800, 88200) == std::vector<int64_t>{0});
    CHECK(roformerChunkStarts(500000, 352800, 88200) == std::vector<int64_t>{0, 88200, 147200});
}

TEST_CASE("Hamming window is symmetric with 0.08 at the ends")
{
    const auto w = hammingWindow(11);
    CHECK(w[0] == doctest::Approx(0.08));
    CHECK(w[5] == doctest::Approx(1.0));
    CHECK(w[10] == doctest::Approx(w[0]));
}

TEST_CASE("htdemucs chunk placements match the Python host code")
{
    const auto p = demucsChunkPlacements(1000000, DemucsConfig{});
    REQUIRE(p.size() == 4);
    CHECK(p[1].offset == 257985);
    CHECK(p[1].inputStart == 257985);
    CHECK(p[3].offset == 773955);
    CHECK(p[3].valid == 226045);
    CHECK(p[3].trim == 58967);
    CHECK(p[3].inputStart == 714988);
}

TEST_CASE("separateRoformer with an all-pass mask returns the mix")
{
    RoformerConfig config;
    const RoformerNetwork identity = [](std::span<const float> features, std::vector<float>& mask) {
        mask.assign(features.size(), 0.0f);
        for (size_t i = 0; i < mask.size(); i += 2) mask[i] = 1.0f;  // 1 + 0i
    };
    SUBCASE("several chunks, loud input")
    {
        const auto mix = noiseAudio(2, 500000, 0.5f, 3);  // peaks above 0.9: exercises the input gain
        Planar vocals;
        REQUIRE(separateRoformer(mix, identity, config, vocals));
        CHECK(maxDifference(mix, vocals) < 1e-4);
    }
    SUBCASE("shorter than one chunk")
    {
        const auto mix = noiseAudio(2, 100000, 0.1f, 4);
        Planar vocals;
        REQUIRE(separateRoformer(mix, identity, config, vocals));
        CHECK(vocals[0].size() == mix[0].size());
        CHECK(maxDifference(mix, vocals) < 1e-4);
    }
    SUBCASE("progress can stop it")
    {
        const auto mix = noiseAudio(2, 500000, 0.1f, 5);
        Planar vocals;
        int calls = 0;
        CHECK_FALSE(separateRoformer(mix, identity, config, vocals, [&](int, int) { return ++calls < 2; }));
        CHECK(calls == 2);
    }
}

TEST_CASE("separateDemucs with a pass-through network returns the mix in every stem")
{
    DemucsConfig config;
    const int S = static_cast<int>(config.sources.size());
    // Frequency branch silent, time branch = the input: every stem equals the mix.
    const DemucsNetwork passThrough = [&](std::span<const float> mix, std::span<const float> mag,
                                          std::vector<float>& freqOut, std::vector<float>& timeOut) {
        freqOut.assign(mag.size() * S, 0.0f);
        timeOut.clear();
        for (int s = 0; s < S; ++s) timeOut.insert(timeOut.end(), mix.begin(), mix.end());
    };
    const auto mix = noiseAudio(2, 1000000, 0.2f, 6);
    std::vector<Planar> stems;
    int lastDone = 0, lastTotal = 0;
    REQUIRE(separateDemucs(mix, passThrough, config, stems, [&](int done, int total) {
        lastDone = done;
        lastTotal = total;
        return true;
    }));
    CHECK(lastDone == 4);
    CHECK(lastTotal == 4);
    REQUIRE(stems.size() == 4);
    for (const auto& stem : stems) CHECK(maxDifference(mix, stem) < 1e-5);
}

TEST_CASE("RoFormer host code matches the Python golden data")
{
    if (!std::filesystem::exists(goldenDir())) return;
    RoformerConfig config;
    RoformerChunk chunk(config);
    const auto input = readGolden("roformer_chunk");
    std::vector<float> features;
    auto t0 = std::chrono::steady_clock::now();
    chunk.features(input, features);
    MESSAGE("features took " << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() << " s");
    const auto wantFeatures = readGolden("roformer_features");
    REQUIRE(features.size() == wantFeatures.size());
    const double featuresDb = relativeDb(features, wantFeatures);
    MESSAGE("features: " << featuresDb << " dB");
    CHECK(featuresDb < -100.0);

    std::vector<float> out(input.size());
    const auto mask = readGolden("roformer_mask");
    t0 = std::chrono::steady_clock::now();
    chunk.applyMask(mask, out);
    MESSAGE("applyMask took " << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() << " s");
    const double maskedDb = relativeDb(out, readGolden("roformer_masked"));
    MESSAGE("masked audio: " << maskedDb << " dB");
    CHECK(maskedDb < -100.0);
}

TEST_CASE("htdemucs host code matches the Python golden data")
{
    if (!std::filesystem::exists(goldenDir())) return;
    DemucsConfig config;
    DemucsChunk chunk(config);
    std::vector<float> mag;
    const auto input = readGolden("demucs_chunk");
    auto t0 = std::chrono::steady_clock::now();
    chunk.inputs(input, mag);
    MESSAGE("inputs took " << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() << " s");
    const auto wantMag = readGolden("demucs_mag");
    REQUIRE(mag.size() == wantMag.size());
    const double magDb = relativeDb(mag, wantMag);
    MESSAGE("mag: " << magDb << " dB");
    CHECK(magDb < -100.0);

    std::vector<float> stems;
    const auto freqOut = readGolden("demucs_freq_out");
    const auto timeOut = readGolden("demucs_time_out");
    t0 = std::chrono::steady_clock::now();
    chunk.outputs(freqOut, timeOut, stems);
    MESSAGE("outputs took " << std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() << " s");
    const auto wantStems = readGolden("demucs_stems");
    REQUIRE(stems.size() == wantStems.size());
    const double stemsDb = relativeDb(stems, wantStems);
    MESSAGE("stems: " << stemsDb << " dB");
    CHECK(stemsDb < -100.0);
}
