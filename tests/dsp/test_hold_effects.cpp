// HoldEffects: what each effect does while its key is held; on release the live signal comes back
// exactly, without a click, and tails end by themselves.

#include "dsp/hold_effects.h"
#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <vector>

using sinter::dsp::HoldEffects;
using sinter::dsp::EffectTime;
using Kind = HoldEffects::Kind;
using Held = HoldEffects::Held;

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
std::vector<float> run(const std::vector<float>& input, const std::function<Held(size_t)>& held,
                       double stutterBeats = 0.125, bool sameSides = true)
{
    HoldEffects fx;
    fx.prepare(kRate);
    std::vector<float> out(input), right(input);
    for (size_t at = 0; at < input.size(); at += kBlock) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, input.size() - at));
        [[maybe_unused]] const sinter::rt::ScopedRealtime realtime;  // debug builds: no allocation
        fx.process(out.data() + at, right.data() + at, n, held(at), EffectTime{kFramesPerBeat, static_cast<double>(at) / kFramesPerBeat, stutterBeats});
    }
    for (size_t i = 0; sameSides && i < out.size(); ++i) REQUIRE(out[i] == right[i]);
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
    const auto out = run(in, [](size_t) { return 0u; });
    CHECK(out == in);
}

TEST_CASE("hold effects: stutter repeats the grid step it is pressed in, on the grid, then lands back in time")
{
    std::vector<float> in(96000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i) * 1e-5f;  // every frame its own value
    constexpr size_t kSlice = 3000;  // 1/8 of 24000
    for (const size_t press : {size_t{24000}, size_t{25234}}) {  // on a step, and in the middle of one
        CAPTURE(press);
        constexpr size_t kRelease = 48000;
        const auto out = run(in, [&](size_t f) { return f >= press && f < kRelease ? HoldEffects::bit(Kind::Stutter) : 0u; });
        const size_t step = press / kSlice * kSlice;  // the step it was pressed in
        for (size_t f = press; f < step + kSlice - 100; ++f) REQUIRE(out[f] == doctest::Approx(in[f]).epsilon(1e-6));  // heard live once
        for (size_t f = step + kSlice; f < kRelease; f += 97) {
            const size_t k = (f - step) % kSlice;
            if (k < 100 || k > kSlice - 100) continue;  // the 2 ms edge fades
            CHECK(out[f] == doctest::Approx(in[step + k]).epsilon(1e-6));  // the whole step, from its start
        }
        for (size_t f = kRelease + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);  // back on the grid
        CHECK(out[press - 1] == in[press - 1]);
    }
}

TEST_CASE("hold effects: stutter, press and release never click")
{
    const auto in = sine(220.0, 0.5, 96000);
    const float natural = maxStep(in, 0, in.size());
    for (double beats : {0.125, 0.25}) {
        const auto out = run(in, [](size_t f) { return f >= 12000 && f < 60000 ? HoldEffects::bit(Kind::Stutter) : 0u; }, beats);
        CAPTURE(beats);
        CHECK(maxStep(out, 0, out.size()) < natural + 0.012f);
    }
}

TEST_CASE("hold effects: the filter sweeps down to 300 Hz over 2 beats and lets the bass through")
{
    const auto high = sine(5000.0, 0.5, 96000);
    const auto low = sine(100.0, 0.5, 96000);
    auto heldFromStart = [](size_t) { return HoldEffects::bit(Kind::Filter); };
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
    const auto out = run(in, [&](size_t f) { return f >= kPress && f < kRelease ? HoldEffects::bit(Kind::TapeStop) : 0u; });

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
        if (f < 12000) return 0u;
        if (f < 36000) return HoldEffects::bit(Kind::Filter);
        if (f < 60000) return HoldEffects::bit(Kind::Stutter);
        return 0u;
    });
    CHECK(maxStep(out, 0, out.size()) < maxStep(in, 0, in.size()) + 0.012f);
    for (size_t f = 60000 + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);
}

TEST_CASE("hold effects: the replacing effects give the live signal back exactly, without a click")
{
    const auto in = sine(220.0, 0.5, 96000);
    constexpr size_t kPress = 12000, kRelease = 60000;
    for (const Kind k : {Kind::BassCut, Kind::Reverse, Kind::Gate, Kind::Crush}) {
        const auto out = run(in, [&](size_t f) { return f >= kPress && f < kRelease ? HoldEffects::bit(k) : 0u; });
        CAPTURE(static_cast<int>(k));
        for (size_t f = 0; f < kPress; ++f) REQUIRE(out[f] == in[f]);
        for (size_t f = kRelease + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);
        if (k != Kind::Crush) CHECK(maxStep(out, 0, out.size()) < maxStep(in, 0, in.size()) + 0.012f);
        double change = 0.0;
        for (size_t f = kPress + kFade; f < kRelease; ++f) change = std::max<double>(change, std::abs(out[f] - in[f]));
        CHECK(change > 0.01);  // it does something
    }
}

TEST_CASE("hold effects: bass cut takes the lows and keeps the highs")
{
    const auto low = sine(60.0, 0.5, 96000), high = sine(5000.0, 0.5, 96000);
    const auto held = [](size_t) { return HoldEffects::bit(Kind::BassCut); };
    const auto outLow = run(low, held), outHigh = run(high, held);
    CHECK(20.0 * std::log10(rms(outLow, 60000, 96000) / rms(low, 60000, 96000)) < -35.0);
    CHECK(rms(outHigh, 60000, 96000) > 0.9 * rms(high, 60000, 96000));
}

TEST_CASE("hold effects: reverse plays the last beat backwards")
{
    std::vector<float> in(96000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i) * 1e-5f;
    constexpr size_t kPress = 48000;
    const auto out = run(in, [&](size_t f) { return f >= kPress ? HoldEffects::bit(Kind::Reverse) : 0u; });
    for (size_t k = 1000; k < 23000; k += 97) CHECK(out[kPress + k] == doctest::Approx(in[kPress - 1 - k]).epsilon(1e-5));
}

TEST_CASE("hold effects: the gate follows the master grid, not the press")
{
    const std::vector<float> in(48000, 0.5f);
    const auto out = run(in, [](size_t f) { return f >= 7200 ? HoldEffects::bit(Kind::Gate) : 0u; });  // off the grid
    for (size_t step = 2; step < 8; ++step) {  // steps of 6000 frames: on for 3000, off for 3000
        CHECK(out[step * 6000 + 1500] == doctest::Approx(0.5f));
        CHECK(out[step * 6000 + 4500] == 0.0f);
    }
}

TEST_CASE("hold effects: echo repeats every 3/4 beat, then is silent by itself")
{
    std::vector<float> in(30 * 48000, 0.0f);
    for (size_t i = 0; i < 2400; ++i) in[12000 + i] = static_cast<float>(0.5 * std::sin(0.03 * static_cast<double>(i)));
    const auto out = run(in, [](size_t f) { return f < 24000 ? HoldEffects::bit(Kind::Echo) : 0u; });
    CHECK(rms(out, 30000, 32400) > 0.1);  // the first repeat (18000 frames later), after the release
    CHECK(rms(out, 48000, 50400) > 0.05);
    CHECK(rms(out, 33000, 47900) < 1e-3);  // quiet between them
    for (size_t f = 20 * 48000; f < in.size(); ++f) REQUIRE(out[f] == 0.0f);
}

TEST_CASE("hold effects: reverb rings on, dies away and ends without a step")
{
    auto in = sine(500.0, 0.5, 8 * 48000);
    std::fill(in.begin() + 48000, in.end(), 0.0f);
    const auto out = run(in, [](size_t f) { return f < 48000 ? HoldEffects::bit(Kind::Reverb) : 0u; }, 0.125, false);
    CHECK(rms(out, 49000, 60000) > 0.01);
    CHECK(rms(out, 4 * 48000, 5 * 48000) < 0.1 * rms(out, 49000, 60000));
    for (size_t f = 7 * 48000; f < out.size(); ++f) REQUIRE(out[f] == 0.0f);
    CHECK(maxStep(out, 5 * 48000, out.size()) < 1e-3f);
    float top = 0.0f;
    for (const float x : out) top = std::max(top, std::abs(x));
    CHECK(top < 2.0f);
}

TEST_CASE("hold effects: several at once, and a stop fades the tails out")
{
    const auto in = sine(220.0, 0.5, 96000);
    Held all = 0;
    for (const auto& e : HoldEffects::kEffects) all |= HoldEffects::bit(e.kind);
    const auto out = run(in, [&](size_t f) { return f >= 12000 && f < 60000 ? all : 0u; }, 0.125, false);
    for (const float x : out) REQUIRE(std::isfinite(x));

    HoldEffects fx;
    fx.prepare(kRate);
    std::vector<float> l(in.begin(), in.begin() + 24000), r = l;
    fx.process(l.data(), r.data(), 24000, HoldEffects::bit(Kind::Echo), EffectTime{6000.0, 0.0, 0.125});
    CHECK(fx.active());
    std::vector<float> left(4800, 0.0f), right(4800, 0.0f);
    fx.process(left.data(), right.data(), 4800, 0u, EffectTime{6000.0, 0.0, 0.125}, false);
    CHECK_FALSE(fx.active());
    CHECK(left[kFade + 1] == 0.0f);
}

TEST_CASE("hold effects: the new replacing effects give the live signal back exactly, without a click")
{
    const auto in = sine(220.0, 0.4, 144000);
    constexpr size_t kPress = 48000, kRelease = 96000;
    for (const Kind k : {Kind::Backspin, Kind::Slicer, Kind::Flanger, Kind::Phaser}) {
        const auto out = run(in, [&](size_t f) { return f >= kPress && f < kRelease ? HoldEffects::bit(k) : 0u; });
        CAPTURE(static_cast<int>(k));
        for (size_t f = 0; f < kPress; ++f) REQUIRE(out[f] == in[f]);
        for (size_t f = kRelease + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);
        double change = 0.0;
        for (size_t f = kPress + kFade; f < kRelease; ++f) {
            REQUIRE(std::abs(out[f]) < 2.0f);
            change = std::max<double>(change, std::abs(out[f] - in[f]));
        }
        CHECK(change > 0.05);
        CHECK(maxStep(out, 0, out.size()) < 4.0f * maxStep(in, 0, in.size()));  // backspin plays 3x as fast
    }
}

TEST_CASE("hold effects: wah, phone, metal and lo-fi give the live signal back exactly, without a click")
{
    const auto in = sine(220.0, 0.4, 144000);
    constexpr size_t kPress = 48000, kRelease = 96000;
    for (const Kind k : {Kind::AutoWah, Kind::Telephone, Kind::Metal, Kind::LoFi}) {
        const auto out = run(in, [&](size_t f) { return f >= kPress && f < kRelease ? HoldEffects::bit(k) : 0u; });
        CAPTURE(static_cast<int>(k));
        for (size_t f = 0; f < kPress; ++f) REQUIRE(out[f] == in[f]);
        for (size_t f = kRelease + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);
        double change = 0.0;
        for (size_t f = kPress + kFade; f < kRelease; ++f) {
            REQUIRE(std::abs(out[f]) < 1.5f);
            change = std::max<double>(change, std::abs(out[f] - in[f]));
        }
        CHECK(change > 0.05);
        if (k != Kind::Telephone) CHECK(rms(out, kPress + kFade, kRelease) > 0.3 * rms(in, kPress, kRelease));  // not silenced (220 Hz is below the phone)
        CHECK(rms(out, kPress + kFade, kRelease) < 2.0 * rms(in, kPress, kRelease));  // nor blown up
        if (k != Kind::LoFi) CHECK(maxStep(out, 0, out.size()) < 4.0f * maxStep(in, 0, in.size()));  // lo-fi pops on purpose
    }
}

TEST_CASE("hold effects: phone takes the lows and the highs, keeps the middle")
{
    const auto held = [](size_t) { return HoldEffects::bit(Kind::Telephone); };
    const auto level = [&](double hz) {
        const auto in = sine(hz, 0.1, 48000);
        return 20.0 * std::log10(rms(run(in, held), 24000, 48000) / rms(in, 24000, 48000));
    };
    CHECK(level(60.0) < -25.0);
    CHECK(level(1000.0) > -3.0);
    CHECK(level(10000.0) < -25.0);
}

TEST_CASE("hold effects: the wah opens on every 1/8 note of the grid")
{
    const auto in = sine(2500.0, 0.2, 96000);  // high: loud when open, quiet when closed
    const auto out = run(in, [](size_t) { return HoldEffects::bit(Kind::AutoWah); });
    const size_t eighth = static_cast<size_t>(kFramesPerBeat / 2);
    const size_t at = 4 * eighth;  // a 1/8 line
    CHECK(rms(out, at + 1200, at + 2400) > 3.0 * rms(out, at + eighth - 1400, at + eighth - 200));
}

TEST_CASE("hold effects: the slicer plays earlier half beats on the grid")
{
    std::vector<float> in(144000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i) * 5e-6f;
    const auto out = run(in, [](size_t f) { return f >= 48000 ? HoldEffects::bit(Kind::Slicer) : 0u; });
    constexpr size_t kStep = 12000;  // half a beat
    const size_t backs[] = {0, 1, 2, 2, 0, 1, 3, 2};
    for (size_t step = 5; step < 12; ++step) {
        const size_t f = step * kStep + kStep / 2;
        CHECK(out[f] == doctest::Approx(in[f - backs[step % 8] * kStep]).epsilon(1e-3));
    }
}

TEST_CASE("hold effects: a throw echoes only what came before the press, then ends by itself")
{
    std::vector<float> in(20 * 48000, 0.0f);
    for (size_t i = 0; i < 2400; ++i) in[24000 + i] = static_cast<float>(0.5 * std::sin(0.03 * static_cast<double>(i)));
    const auto out = run(in, [](size_t f) { return f >= 30000 && f < 33600 ? HoldEffects::bit(Kind::EchoThrow) : 0u; });
    CHECK(rms(out, 30000 + 6000, 30000 + 8400) > 0.08);   // 12000 frames after it was played
    CHECK(rms(out, 42000 + 6000, 42000 + 8400) > 0.05);   // again, after the release
    for (size_t f = 12 * 48000; f < in.size(); ++f) REQUIRE(out[f] == 0.0f);
}

TEST_CASE("hold effects: ping-pong echoes on the left, then on the right")
{
    HoldEffects fx;
    fx.prepare(kRate);
    std::vector<float> l(96000, 0.0f), r;
    for (size_t i = 0; i < 2400; ++i) l[i] = static_cast<float>(0.5 * std::sin(0.03 * static_cast<double>(i)));
    r = l;
    for (size_t at = 0; at < l.size(); at += kBlock)
        fx.process(l.data() + at, r.data() + at, kBlock, at < 4800 ? HoldEffects::bit(Kind::PingPong) : 0u,
                   EffectTime{kFramesPerBeat, static_cast<double>(at) / kFramesPerBeat, 0.125});
    CHECK(rms(l, 12000, 14400) > 0.1);
    CHECK(rms(r, 12000, 14400) < 1e-3);
    CHECK(rms(r, 24000, 26400) > 0.05);
    CHECK(rms(l, 24000, 26400) < 1e-3);
}

TEST_CASE("hold effects: freeze holds the moment while held, then fades out within a second")
{
    auto in = sine(440.0, 0.4, 5 * 48000);
    std::fill(in.begin() + 48000, in.end(), 0.0f);
    const auto out = run(in, [](size_t f) { return f >= 47520 && f < 2 * 48000 + 24000 ? HoldEffects::bit(Kind::Freeze) : 0u; }, 0.125, true);
    CHECK(rms(out, 60000, 110000) > 0.03);
    for (size_t f = 4 * 48000; f < out.size(); ++f) REQUIRE(out[f] == 0.0f);
    for (const float x : out) REQUIRE(std::abs(x) < 1.5f);
}

TEST_CASE("hold effects: the roll length changes while stutter is held")
{
    std::vector<float> in(96000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<float>(i) * 1e-5f;
    HoldEffects fx;
    fx.prepare(kRate);
    std::vector<float> l = in, r = in;
    for (size_t at = 0; at < l.size(); at += kBlock)
        fx.process(l.data() + at, r.data() + at, kBlock, at >= 48000 ? HoldEffects::bit(Kind::Stutter) : 0u,
                   EffectTime{kFramesPerBeat, static_cast<double>(at) / kFramesPerBeat, at < 72000 ? 0.5 : 0.125});
    CHECK(l[48000 + 6000] == doctest::Approx(in[48000 + 6000]).epsilon(1e-5));          // half a beat: heard once live
    CHECK(l[48000 + 12000 + 6000] == doctest::Approx(in[48000 + 6000]).epsilon(1e-5));  // then repeated
    CHECK(l[84000 + 1500] == doctest::Approx(in[48000 + 1500]).epsilon(1e-4));          // 1/32: the start of the same step, on the grid
}

TEST_CASE("hold effects: the amount scales an effect, and none leaves the music as it is")
{
    const auto in = sine(5000.0, 0.5, 48000);
    const auto level = [&](float amount, Kind kind) {
        HoldEffects fx;
        fx.prepare(kRate);
        fx.setAmount(kind, amount);
        std::vector<float> l = in, r = in;
        for (size_t at = 0; at < l.size(); at += kBlock)
            fx.process(l.data() + at, r.data() + at, kBlock, HoldEffects::bit(kind), EffectTime{6000.0, static_cast<double>(at) / 6000.0, 0.125});
        return rms(l, 24000, 48000);
    };
    CHECK(level(0.0f, Kind::BassCut) > 0.95 * rms(in, 24000, 48000));
    CHECK(level(0.0f, Kind::Filter) > 0.8 * rms(in, 24000, 48000));
    CHECK(level(1.0f, Kind::Filter) < 0.05 * rms(in, 24000, 48000));
    CHECK(level(0.0f, Kind::Gate) == doctest::Approx(rms(in, 24000, 48000)));
    CHECK(level(0.5f, Kind::Gate) < level(0.0f, Kind::Gate));
    CHECK(level(1.0f, Kind::Gate) < level(0.5f, Kind::Gate));
}

TEST_CASE("hold effects: fade goes out over 1 bar while held, and back in over 1 bar after the release")
{
    const std::vector<float> in(312000, 0.5f);  // a steady level: the output is the fade's gain times 0.5
    constexpr size_t kPress = 24000, kBar = 96000, kRelease = kPress + kBar + 48000;
    const auto out = run(in, [](size_t f) { return f >= kPress && f < kRelease ? HoldEffects::bit(Kind::Fade) : 0u; });
    for (size_t f = 0; f < kPress; ++f) REQUIRE(out[f] == in[f]);
    CHECK(out[kPress + kBar / 2] == doctest::Approx(0.5 * 0.25).epsilon(0.01));  // halfway: (1 - 1/2)^2
    for (size_t f = kPress + kBar; f < kRelease; ++f) REQUIRE(std::abs(out[f]) < 1e-4f);  // silent after 1 bar
    CHECK(out[kRelease + kBar / 2] == doctest::Approx(0.5 * 0.25).epsilon(0.01));  // back in at the same speed
    for (size_t f = kRelease + kBar + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);  // the live signal, exactly
    // No step anywhere: the fade itself moves 0.5 * 2 / 96000 a frame at most (1e-5); its 10 ms
    // press ramp adds about as much again. A click would be thousands of times more.
    CHECK(maxStep(out, 0, out.size()) < 3e-5f);
}

TEST_CASE("hold effects: a short fade turns around where it got to, without a jump")
{
    const std::vector<float> in(192000, 0.5f);
    constexpr size_t kPress = 24000, kRelease = kPress + 24000;  // held 1 beat: a quarter of the way down
    const auto out = run(in, [](size_t f) { return f >= kPress && f < kRelease ? HoldEffects::bit(Kind::Fade) : 0u; });
    const float lowest = *std::min_element(out.begin(), out.end());
    CHECK(lowest == doctest::Approx(0.5 * (1.0 - (1.0 - 0.75 * 0.75))).epsilon(0.01));
    for (size_t f = kRelease + 24000 + kFade; f < in.size(); ++f) REQUIRE(out[f] == in[f]);  // back up after 1 beat
    CHECK(maxStep(out, 0, out.size()) < 3e-5f);
}

TEST_CASE("hold effects: the fade's amount is how far down it goes, at any tempo")
{
    for (const double framesPerBeat : {24000.0, 16000.0}) {
        CAPTURE(framesPerBeat);
        HoldEffects fx;
        fx.prepare(kRate);
        fx.setAmount(Kind::Fade, 0.5f);
        std::vector<float> l(static_cast<size_t>(6 * framesPerBeat), 0.5f), r = l;
        for (size_t at = 0; at < l.size(); at += kBlock)
            fx.process(l.data() + at, r.data() + at, kBlock, HoldEffects::bit(Kind::Fade), EffectTime{framesPerBeat, static_cast<double>(at) / framesPerBeat, 0.125});
        const auto bar = static_cast<size_t>(4 * framesPerBeat);
        CHECK(l[bar / 2] == doctest::Approx(0.5 * (1.0 - 0.5 * 0.75)).epsilon(0.01));
        CHECK(l[bar + 10] == doctest::Approx(0.25f));  // half the level after 1 bar, and it stays
        CHECK(l.back() == doctest::Approx(0.25f));
    }
}
