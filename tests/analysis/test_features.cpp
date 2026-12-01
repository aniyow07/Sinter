// Stem features: band powers and summaries on made-up signals.

#include "analysis/features.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <random>
#include <vector>

using namespace sinter::analysis;

namespace {

constexpr double kRate = 44100.0;

std::vector<float> sine(double hz, double dbfs, double seconds)
{
    std::vector<float> x(static_cast<size_t>(seconds * kRate));
    const double a = std::pow(10.0, dbfs / 20.0);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(a * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    return x;
}

int loudestBand(const FeatureSummary& s)
{
    int best = 0;
    for (int b = 1; b < kFeatureBands; ++b)
        if (s.balance[static_cast<size_t>(b)] > s.balance[static_cast<size_t>(best)]) best = b;
    return best;
}

}  // namespace

TEST_CASE("features: a sine lands in its band with its power, any channel count")
{
    // One sine per band, well inside it.
    const double hz[kFeatureBands] = {40.0, 100.0, 250.0, 700.0, 1700.0, 4000.0, 9000.0, 16000.0};
    for (int b = 0; b < kFeatureBands; ++b) {
        INFO("band ", b);
        const std::vector<std::vector<float>> mono{sine(hz[b], -6.0, 4.0)};
        const FeatureFrames f = measureFeatures(mono, kRate);
        CHECK(f.frames() == 8);
        CHECK(f.version == kFeatureVersion);
        const FeatureSummary s = summarize(f, 1.0, 3.0);  // away from the edges
        CHECK(loudestBand(s) == b);
        CHECK(s.balance[static_cast<size_t>(b)] > 0.99f);
        CHECK(s.energyDb == doctest::Approx(-6.0 - 3.01).epsilon(0.01));  // a sine's mean square is half its peak squared
    }
    // Two identical channels read the same as one (channels are averaged, not summed).
    const auto x = sine(440.0, -6.0, 2.0);
    const std::vector<std::vector<float>> one{x}, two{x, x};
    CHECK(summarize(measureFeatures(two, kRate), 0.5, 1.5).energyDb ==
          doctest::Approx(summarize(measureFeatures(one, kRate), 0.5, 1.5).energyDb));
}

TEST_CASE("features: balance sums to 1, gain and level move the energy, silence is silent")
{
    std::mt19937 rng(1);
    std::normal_distribution<float> noise(0.0f, 0.1f);
    std::vector<float> x(static_cast<size_t>(3.0 * kRate));
    for (auto& v : x) v = noise(rng);
    const std::vector<std::vector<float>> channels{x};
    const FeatureFrames f = measureFeatures(channels, kRate);
    const FeatureSummary s = summarize(f, 0.5, 2.5);
    float total = 0.0f;
    for (const float share : s.balance) total += share;
    CHECK(total == doctest::Approx(1.0f).epsilon(1e-4));
    CHECK(s.energyDb == doctest::Approx(20.0 * std::log10(0.1)).epsilon(0.02));  // white noise: power = variance
    // White noise has most of its power in the widest (top) bands.
    CHECK(s.balance[7] > s.balance[0]);
    CHECK(summarize(f, 0.5, 2.5, 0.5f).energyDb == doctest::Approx(s.energyDb - 6.02).epsilon(0.001));

    const std::vector<std::vector<float>> quiet{std::vector<float>(x.size(), 0.0f)};
    const FeatureSummary none = summarize(measureFeatures(quiet, kRate), 0.0, 3.0);
    CHECK(none.silent());
    CHECK(none.balance[0] == 0.0f);
}

TEST_CASE("features: a range picks its own frames")
{
    // 2 s of bass, then 2 s of treble.
    auto x = sine(100.0, -6.0, 2.0);
    const auto high = sine(9000.0, -6.0, 2.0);
    x.insert(x.end(), high.begin(), high.end());
    const std::vector<std::vector<float>> channels{x};
    const FeatureFrames f = measureFeatures(channels, kRate);
    CHECK(loudestBand(summarize(f, 0.0, 1.75)) == 1);
    CHECK(loudestBand(summarize(f, 2.25, 4.0)) == 6);
    CHECK(loudestBand(summarize(f, 3.1, 3.2)) == 6);  // shorter than a frame: the frame it is in
    const FeatureSummary both = summarize(f, 0.0, 4.0);
    CHECK(both.balance[1] == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(both.balance[6] == doctest::Approx(0.5f).epsilon(0.05));
    // Past the end or empty input: the last frame, or silence.
    CHECK(loudestBand(summarize(f, 10.0, 11.0)) == 6);
    CHECK(summarize(FeatureFrames{}, 0.0, 1.0).silent());
    CHECK(measureFeatures(std::vector<std::vector<float>>{}, kRate).frames() == 0);
}
