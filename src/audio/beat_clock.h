#pragma once

// BeatClock: a snapshot of the mixer's playback clock, for anything that must follow the beat
// that is being heard (the beat lights, beat-synced UI). Taken on the main thread with Mixer::beatClock();
// heardBeat() then works out the beat at any moment between audio callbacks.
//
// The mixer counts the frames it hands to the device. What the listener hears lags behind that
// by the limiter's look-ahead (inside the mixer, `latencyFrames`) plus the device's output
// latency and any user calibration (Bluetooth headphones), passed in as `extraLatencySeconds`.

#include <cstdint>

namespace sinter {

struct BeatClock {
    bool playing = false;
    double sampleRate = 0.0;
    double startBeat = 0.0;      // master beat of frame 0
    double beatsPerFrame = 0.0;  // master tempo
    int beatsPerBar = 4;
    std::int64_t frames = 0;     // frames handed to the device before the latest callback
    std::int64_t nanos = 0;      // when that callback ran (steady_clock nanoseconds)
    bool clockValid = false;     // a callback has run since the mixer started
    int latencyFrames = 0;       // the limiter's look-ahead

    // Callbacks are at most this far apart in normal running; past it the clock stops moving
    // (the device stalled or was closed), so the lights freeze instead of running away.
    static constexpr double kMaxExtrapolationSeconds = 0.1;

    // The master beat heard at `nowNanos` (steady_clock). Before the first callback: the start.
    double heardBeat(std::int64_t nowNanos, double extraLatencySeconds) const noexcept;
    double bpm() const noexcept { return beatsPerFrame * sampleRate * 60.0; }
};

}  // namespace sinter
