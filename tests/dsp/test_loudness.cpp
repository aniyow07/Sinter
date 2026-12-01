// Integrated loudness (BS.1770) against the standard's reference values.

#include "dsp/loudness.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace sinter::dsp;

namespace {

std::vector<float> sine(double hz, double dbfs, double seconds, double rate)
{
    std::vector<float> x(static_cast<size_t>(seconds * rate));
    const double a = std::pow(10.0, dbfs / 20.0);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(a * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / rate));
    return x;
}

}  // namespace

TEST_CASE("loudness: a 0 dBFS 997 Hz sine in one channel reads -3.01 LUFS (BS.1770), at any rate")
{
    for (const double rate : {48000.0, 44100.0}) {
        const std::vector<std::vector<float>> one{sine(997.0, 0.0, 10.0, rate)};
        const auto lufs = integratedLoudness(one, rate);
        REQUIRE(lufs);
        INFO(rate);
        CHECK(*lufs == doctest::Approx(-3.01).epsilon(0.005));

        // Both channels: twice the energy, +3 dB. 20 dB quieter: 20 LU less.
        const std::vector<std::vector<float>> two{sine(997.0, -20.0, 10.0, rate), sine(997.0, -20.0, 10.0, rate)};
        CHECK(*integratedLoudness(two, rate) == doctest::Approx(-20.0).epsilon(0.005));
    }
}

TEST_CASE("loudness: silence is gated out, quiet passages do not drag the level down")
{
    const double rate = 48000.0;
    CHECK_FALSE(integratedLoudness(std::vector<std::vector<float>>{std::vector<float>(480000, 0.0f)}, rate));
    CHECK_FALSE(integratedLoudness(std::vector<std::vector<float>>{sine(997.0, 0.0, 0.3, rate)}, rate));  // < 400 ms

    // 10 s at -20 dBFS, then 10 s of silence and 10 s at -60 dBFS (more than 10 LU under: gated).
    auto x = sine(997.0, -20.0, 10.0, rate);
    x.resize(x.size() + 480000, 0.0f);
    const auto quiet = sine(997.0, -60.0, 10.0, rate);
    x.insert(x.end(), quiet.begin(), quiet.end());
    const auto lufs = integratedLoudness(std::vector<std::vector<float>>{x}, rate);
    REQUIRE(lufs);
    CHECK(*lufs == doctest::Approx(-23.01).epsilon(0.005));
}

TEST_CASE("match gain: to the target, boosts capped, silence left alone")
{
    CHECK(matchGain(-16.0) == doctest::Approx(1.0f));
    CHECK(matchGain(-10.0) == doctest::Approx(0.5012f).epsilon(0.001));  // 6 dB down
    CHECK(matchGain(-22.0) == doctest::Approx(1.9953f).epsilon(0.001));  // 6 dB up
    CHECK(matchGain(-40.0) == doctest::Approx(3.981f).epsilon(0.001));   // capped at +12 dB
    CHECK(matchGain(-60.0) == 1.0f);                                      // nearly silent
    CHECK(matchGain(-200.0) == 1.0f);
}
