#include "audio/beat_clock.h"

#include <doctest/doctest.h>

using sinter::BeatClock;

namespace {

// 120 BPM at 48 kHz: 24000 frames per beat. Frame 0 is master beat -4 (the count-in bar).
BeatClock clockAt(std::int64_t frames, std::int64_t nanos)
{
    BeatClock c;
    c.playing = true;
    c.sampleRate = 48000.0;
    c.startBeat = -4.0;
    c.beatsPerFrame = 1.0 / 24000.0;
    c.frames = frames;
    c.nanos = nanos;
    c.clockValid = true;
    return c;
}

constexpr std::int64_t kMs = 1'000'000;

}  // namespace

TEST_CASE("BeatClock: the beat at the callback, then moving on with time between callbacks")
{
    const BeatClock c = clockAt(4 * 24000, 1000 * kMs);  // beat 0 handed to the device at t = 1 s
    CHECK(c.heardBeat(1000 * kMs, 0.0) == doctest::Approx(0.0));
    CHECK(c.heardBeat(1000 * kMs + 50 * kMs, 0.0) == doctest::Approx(0.1));  // 50 ms = 0.1 beat
    CHECK(c.bpm() == doctest::Approx(120.0));
}

TEST_CASE("BeatClock: the limiter's look-ahead and the device latency are taken off")
{
    BeatClock c = clockAt(4 * 24000, 1000 * kMs);
    c.latencyFrames = 240;  // 5 ms
    CHECK(c.heardBeat(1000 * kMs, 0.0) == doctest::Approx(-0.01));
    CHECK(c.heardBeat(1000 * kMs, 0.020) == doctest::Approx(-0.05));   // + 20 ms device latency
    CHECK(c.heardBeat(1000 * kMs, -0.005) == doctest::Approx(0.0));    // calibration can go the other way
}

TEST_CASE("BeatClock: stops moving when callbacks stop, and never runs backwards before a callback")
{
    const BeatClock c = clockAt(4 * 24000, 1000 * kMs);
    const double far = c.heardBeat(1000 * kMs + 5000 * kMs, 0.0);  // 5 s with no callback
    CHECK(far == doctest::Approx(BeatClock::kMaxExtrapolationSeconds * 2.0));
    CHECK(c.heardBeat(900 * kMs, 0.0) == doctest::Approx(0.0));  // a "now" older than the callback

    BeatClock fresh = clockAt(0, 0);
    fresh.clockValid = false;  // started, nothing played yet
    CHECK(fresh.heardBeat(1000 * kMs, 0.0) == doctest::Approx(-4.0));
}
