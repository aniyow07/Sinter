// HoldEffects: stutter, low-pass sweep and tape stop while a key is held; on release the live
// signal comes back exactly, without a click.

#include "dsp/hold_effects.h"
#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

using sinter::dsp::HoldEffects;
using Effect = HoldEffects::Effect;

namespace {

constexpr double kRate = 48000.0;
constexpr double kFramesPerBeat = 24000.0;  // 120 BPM
constexpr int kBlock = 240;
constexpr int kFade = 480;  // 10 ms

std::vector<float> sine(double hz, double amplitude, size_t frames)
{
    std::vector<float> x(frames);
    for (size_t i = 0; i < frames; ++i)
        x[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    return x;
}

// Runs `input` (mono, the same in both channels) through the effects in blocks; `held(frame)`
// says which key is down at the start of each block.
std::vector<float> run(const std::vector<float>& input, const std::function<Effect(size_t)>& held,
                       double stutterBeats = 0.125)
{
    HoldEffects fx;
    fx.prepare(kRate);
    std::vector<float> out(input), right(input);
    for (size_t at = 0; at < input.size(); at += kBlock) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, input.size() - at));
        [[maybe_unused]] const sinter::rt::ScopedRealtime realtime;  // debug builds: no allocation
        fx.process(out.data() + at, right.data() + at, n, held(at), kFramesPerBeat, stutterBeats);
    }
    for (size_t i = 0; i < out.size(); ++i) REQUIRE(out[i] == right[i]);  // both channels alike
    return out;
}

float maxStep(const std::vector<float>& x, size_t from, size_t to)
{
    float step = 0.0f;
    for (size_t i = std::max<size_t>(from, 1); i < to; ++i) step = std::max(step, std::abs(x[i] - x[i - 1]));
    return step;
}

double rms(const std::vector<float>& x, size_t from, size_t to)
{
    double sum = 0.0;
    for (size_t i = from; i < to; ++i) sum += static_cast<double>(x[i]) * x[i];
    return std::sqrt(sum / static_cast<double>(to - from));
}

}  // namespace

TEST_CASE("hold effects: nothing held passes the signal through untouched")
{
    const auto in = sine(220.0, 0.5, 48000);
    const auto out = run(in, [](size_t) { return Effect::None; });
    CHECK(out == in);
}

TEST_CASE("hold effects: stutter repeats the 1/8 beat before the press, then lands back in time")
{
    std::vector<float> in(96000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i) * 1e-5f;  // every frame its own value
    constexpr size_t kPress = 24000, kRelease = 48000;
    const auto out = run(in, [&](size_t f) { return f >= kPress && f < kRelease ? Effect::Stutter : Effect::None; });

    constexpr size_t kSlice = 3000;  // 1/8 of 24000
    for (size_t f = kPress + kFade; f < kRelease; f += 97) {
        const size_t k = (f - kPress) % kSlice;
        if (k < 100 || k > kSlice - 100) continue;  // the 2 ms edge fades
        CHECK(out[f] == doctest::Approx(in[kPress - kSlice + k]).epsilon(1e-6));
    }
    for (size_t f = kRelease + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);  // back on the grid
    CHECK(out[kPress - 1] == in[kPress - 1]);
}

TEST_CASE("hold effects: stutter, press and release never click")
{
    const auto in = sine(220.0, 0.5, 96000);
    const float natural = maxStep(in, 0, in.size());
    for (double beats : {0.125, 0.25}) {
        const auto out = run(in, [](size_t f) { return f >= 12000 && f < 60000 ? Effect::Stutter : Effect::None; }, beats);
        CAPTURE(beats);
        CHECK(maxStep(out, 0, out.size()) < natural + 0.012f);
    }
}

TEST_CASE("hold effects: the filter sweeps down to 300 Hz over 2 beats and lets the bass through")
{
    const auto high = sine(5000.0, 0.5, 96000);
    const auto low = sine(100.0, 0.5, 96000);
    auto heldFromStart = [](size_t) { return Effect::Filter; };
    const auto outHigh = run(high, heldFromStart);
    const auto outLow = run(low, heldFromStart);
    // At first the filter is wide open; after 2 beats (48000 frames) it sits at 300 Hz.
    CHECK(rms(outHigh, 1000, 2000) > 0.9 * rms(high, 1000, 2000));
    const double cutDb = 20.0 * std::log10(rms(outHigh, 60000, 96000) / rms(high, 60000, 96000));
    MESSAGE("5 kHz after the sweep: " << cutDb << " dB");
    CHECK(cutDb < -40.0);
    CHECK(rms(outLow, 60000, 96000) > 0.85 * rms(low, 60000, 96000));
}

TEST_CASE("hold effects: tape stop slows to half speed halfway, to silence after 1 beat, then lands back")
{
    const auto in = sine(1000.0, 0.5, 96000);
    constexpr size_t kPress = 12000, kRelease = 60000;
    const auto out = run(in, [&](size_t f) { return f >= kPress && f < kRelease ? Effect::TapeStop : Effect::None; });

    // Halfway through the stop the pitch is about half: count zero crossings over 20 ms.
    const size_t mid = kPress + 12000;
    int crossings = 0;
    for (size_t i = mid - 480; i < mid + 480; ++i) crossings += (out[i - 1] < 0.0f) != (out[i] < 0.0f) ? 1 : 0;
    const double hz = crossings / 2.0 / 0.02;
    MESSAGE("tape stop halfway: " << hz << " Hz (from 1000)");
    CHECK(hz > 400.0);
    CHECK(hz < 600.0);
    CHECK(rms(out, kPress + 24000, kRelease) < 1e-4);  // stopped
    for (size_t f = kRelease + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);
    CHECK(maxStep(out, 0, out.size()) < maxStep(in, 0, in.size()) + 0.012f);
}

TEST_CASE("hold effects: switching from one effect to another crossfades without a click")
{
    const auto in = sine(220.0, 0.5, 96000);
    const auto out = run(in, [](size_t f) {
        if (f < 12000) return Effect::None;
        if (f < 36000) return Effect::Filter;
        if (f < 60000) return Effect::Stutter;
        return Effect::None;
    });
    CHECK(maxStep(out, 0, out.size()) < maxStep(in, 0, in.size()) + 0.012f);
    for (size_t f = 60000 + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);
}
