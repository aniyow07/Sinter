#pragma once

// Limiter: look-ahead true-peak limiter for the master bus. Keeps the output at or below
// the ceiling (-1 dBTP by default), including the peaks between samples that appear when the
// signal is converted back to analog (found here by 8x oversampling).
//
//     Limiter limiter;
//     limiter.prepare(48000.0);               // allocates: before the audio starts
//     limiter.process(channels, 2, frames);   // audio thread, in place
//
// How: for every sample, the gain that would bring its true peak to the ceiling. The smallest
// such gain over the next 1.5 ms is held, then faded in over those 1.5 ms (a moving average),
// and the audio is delayed by the same time, so the gain is already down when the peak
// arrives. When the peaks stop, the gain comes back up over about 100 ms (release).
// Both channels get the same gain, so the stereo image does not move.

#include <array>
#include <vector>

namespace sinter::dsp {

class Limiter {
public:
    static constexpr int kMaxChannels = 2;

    void prepare(double sampleRate, float ceilingDb = -1.0f, double lookaheadSeconds = 0.0015,
                 double releaseSeconds = 0.100);
    void reset();  // silence, no gain reduction

    // In place. numChannels <= kMaxChannels. Realtime safe.
    void process(float* const* channels, int numChannels, int frames) noexcept;

    // Frames the output is delayed by.
    int latency() const noexcept { return lookahead_ + 2 * kHalfTaps; }
    // Gain applied to the last sample processed (1 = no limiting).
    float currentGain() const noexcept { return gain_; }

private:
    static constexpr int kHalfTaps = 16;  // interpolation filter: 32 taps per phase
    static constexpr int kTaps = 2 * kHalfTaps;
    static constexpr int kPhases = 8;  // 8x oversampling

    float ceiling_ = 0.891f;
    int lookahead_ = 72;
    float releaseCoefficient_ = 0.0f;
    std::array<std::array<float, kTaps>, kPhases - 1> phases_{};  // phases 1/8 .. 7/8

    // Input history for the interpolator (per channel, kTaps samples, circular).
    std::array<std::array<float, kTaps>, kMaxChannels> history_{};
    int historyAt_ = 0;
    // Audio delay line (per channel) and the gain pipeline.
    std::array<std::vector<float>, kMaxChannels> delay_;
    int delayAt_ = 0;
    std::vector<float> required_;  // gain each of the last latency() + 1 positions needs
    int requiredAt_ = 0;
    float released_ = 1.0f;        // held minimum after the release
    std::vector<float> smoothing_; // the last `lookahead_` released values (moving average)
    int smoothingAt_ = 0;
    double smoothingSum_ = 0.0;
    float gain_ = 1.0f;
};

}  // namespace sinter::dsp
