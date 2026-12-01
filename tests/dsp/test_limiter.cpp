// Master bus: true-peak limiter and low-cut.

#include "dsp/limiter.h"
#include "dsp/low_cut.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

using namespace sinter::dsp;

namespace {

constexpr double kRate = 48000.0;

std::vector<float> sine(double hz, double amplitude, double seconds, double phase = 0.0)
{
    std::vector<float> x(static_cast<size_t>(seconds * kRate));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate + phase));
    return x;
}

// True peak measured independently: 16x oversampling with a long windowed sinc (64 taps).
double truePeak(const std::vector<float>& x)
{
    constexpr int kOver = 16, kHalf = 32;
    double peak = 0.0;
    for (size_t n = kHalf; n + kHalf < x.size(); ++n)
        for (int p = 0; p < kOver; ++p) {
            const double f = static_cast<double>(p) / kOver;
            double v = 0.0;
            for (int j = -kHalf + 1; j <= kHalf; ++j) {
                const double t = f - j;
                const double s = t == 0.0 ? 1.0 : std::sin(std::numbers::pi * t) / (std::numbers::pi * t);
                v += x[n + static_cast<size_t>(j)] * s * (0.5 + 0.5 * std::cos(std::numbers::pi * t / kHalf));
            }
            peak = std::max(peak, std::abs(v));
        }
    return peak;
}

double db(double x) { return 20.0 * std::log10(x); }

void run(Limiter& limiter, std::vector<float>& left, std::vector<float>& right)
{
    for (size_t at = 0; at < left.size(); at += 256) {
        float* ch[] = {left.data() + at, right.data() + at};
        limiter.process(ch, 2, static_cast<int>(std::min<size_t>(256, left.size() - at)));
    }
}

}  // namespace

TEST_CASE("limiter: quiet audio passes unchanged, only delayed")
{
    Limiter limiter;
    limiter.prepare(kRate);
    CHECK(limiter.latency() == 72 + 32);
    const auto in = sine(440.0, 0.5, 0.5);
    auto left = in, right = in;
    run(limiter, left, right);
    for (size_t i = limiter.latency(); i < in.size(); ++i) REQUIRE(left[i] == doctest::Approx(in[i - limiter.latency()]));
    CHECK(limiter.currentGain() == 1.0f);
}

TEST_CASE("limiter: loud audio never goes over -1 dBTP")
{
    struct Case { double hz, amplitude, phase; std::string what; };
    for (const Case c : {Case{1000.0, 2.0, 0.0, "sine 6 dB over full scale"},
                         Case{12000.0, 1.2, std::numbers::pi / 4, "samples under the ceiling, peaks between them over"},
                         Case{97.0, 4.0, 0.0, "low sine 12 dB over"}}) {
        Limiter limiter;
        limiter.prepare(kRate);
        auto left = sine(c.hz, c.amplitude, 1.0, c.phase), right = left;
        INFO(c.what << ": input true peak " << db(truePeak(left)) << " dB");
        run(limiter, left, right);
        const double out = db(truePeak(left));
        MESSAGE(c.what << ": output true peak " << out << " dBTP");
        CHECK(out <= -1.0);
        CHECK(out > -1.5);  // and not much lower: the gain matches the peak
    }
}

TEST_CASE("limiter: a sudden spike is caught (look-ahead) and the gain recovers")
{
    Limiter limiter;
    limiter.prepare(kRate);
    auto left = sine(440.0, 0.3, 1.0), right = left;
    for (size_t i = 24000; i < 24010; ++i) left[i] = right[i] = 1.8f;  // a 10-sample spike, +5 dB
    run(limiter, left, right);
    MESSAGE("spike: output true peak " << db(truePeak(left)) << " dBTP");
    CHECK(db(truePeak(left)) <= -1.0);
    CHECK(limiter.currentGain() > 0.99f);  // 0.5 s later the gain is back
}

TEST_CASE("low cut: removes rumble, keeps the bass")
{
    auto level = [](double hz) {
        LowCut cut;
        cut.prepare(kRate, 30.0);
        auto x = sine(hz, 1.0, 2.0);
        float* ch[] = {x.data()};
        cut.process(ch, 1, static_cast<int>(x.size()));
        float peak = 0.0f;
        for (size_t i = x.size() / 2; i < x.size(); ++i) peak = std::max(peak, std::abs(x[i]));  // after it settles
        return db(peak);
    };
    CHECK(level(30.0) == doctest::Approx(-3.0).epsilon(0.05));
    CHECK(level(10.0) < -15.0);
    CHECK(level(100.0) > -0.2);
}
