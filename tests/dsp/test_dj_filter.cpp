// DjFilter: low-pass to the left, high-pass to the right, untouched in the middle, no clicks.

#include "dsp/dj_filter.h"
#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

using sinter::dsp::DjFilter;

namespace {

constexpr double kRate = 48000.0;

std::vector<float> sine(double hz, size_t frames)
{
    std::vector<float> x(frames);
    for (size_t i = 0; i < frames; ++i) x[i] = static_cast<float>(0.3 * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    return x;
}

std::vector<float> run(std::vector<float> x, const std::function<float(size_t)>& knob)
{
    DjFilter filter;
    filter.prepare(kRate);
    std::vector<float> right(x);
    for (size_t at = 0; at < x.size(); at += 256) {
        [[maybe_unused]] const sinter::rt::ScopedRealtime realtime;
        filter.process(x.data() + at, right.data() + at, static_cast<int>(std::min<size_t>(256, x.size() - at)), knob(at));
    }
    REQUIRE(x == right);
    return x;
}

double db(const std::vector<float>& out, const std::vector<float>& in, size_t from)
{
    double a = 0.0, b = 0.0;
    for (size_t i = from; i < out.size(); ++i) {
        a += static_cast<double>(out[i]) * out[i];
        b += static_cast<double>(in[i]) * in[i];
    }
    return 10.0 * std::log10(a / b);
}

}  // namespace

TEST_CASE("dj filter: the middle is untouched, left keeps the lows, right keeps the highs")
{
    const auto low = sine(60.0, 48000), high = sine(5000.0, 48000);
    CHECK(run(low, [](size_t) { return 0.0f; }) == low);
    CHECK(db(run(low, [](size_t) { return -1.0f; }), low, 24000) > -1.5);
    CHECK(db(run(high, [](size_t) { return -1.0f; }), high, 24000) < -40.0);
    CHECK(db(run(low, [](size_t) { return 1.0f; }), low, 24000) < -40.0);
    CHECK(db(run(high, [](size_t) { return 1.0f; }), high, 24000) > -1.5);
    CHECK(db(run(high, [](size_t) { return -0.3f; }), high, 24000) > db(run(high, [](size_t) { return -0.9f; }), high, 24000));
}

TEST_CASE("dj filter: turned from left to right through the middle, and back to it, without a click")
{
    const auto in = sine(200.0, 96000);
    const auto out = run(in, [](size_t f) { return f < 24000 ? -0.8f : f < 48000 ? 0.8f : 0.0f; });
    float step = 0.0f, inStep = 0.0f;
    for (size_t i = 1; i < in.size(); ++i) {
        step = std::max(step, std::abs(out[i] - out[i - 1]));
        inStep = std::max(inStep, std::abs(in[i] - in[i - 1]));
    }
    CHECK(step < 2.0f * inStep);
    for (size_t i = 90000; i < in.size(); ++i) REQUIRE(out[i] == in[i]);  // back in the middle: untouched again
}
