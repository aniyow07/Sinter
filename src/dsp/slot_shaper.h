#pragma once

// SlotShaper: what makes room between parts that play together, on one slot (audio thread).
//   thin  - takes the lows away (12 dB/octave below kThinHz), so another part keeps them
//   turns - heard only every `count`th run of `bars` bars; the change ends exactly on the bar line
// Both fade; off, the audio passes through bit for bit.

#include "dsp/effects/svf.h"
#include "dsp/linear_ramp.h"

#include <cmath>
#include <cstdint>

namespace sinter::dsp {

struct Turn {
    int bars = 0;  // 0: always heard
    int index = 0;
    int count = 1;
    bool operator==(const Turn&) const = default;

    bool heard(double beat, int beatsPerBar) const noexcept
    {
        if (bars <= 0 || count <= 1) return true;
        const auto run = static_cast<std::int64_t>(std::floor(beat / (bars * beatsPerBar)));
        return ((run % count) + count) % count == index;
    }
};

class SlotShaper {
public:
    static constexpr double kThinHz = 320.0;
    static constexpr double kFadeSeconds = 0.010;

    void prepare(double sampleRate) noexcept
    {
        svf_.prepare(sampleRate);
        thin_.prepare(sampleRate, 0.030);
        turn_.prepare(sampleRate, kFadeSeconds);
        fadeFrames_ = kFadeSeconds * sampleRate;
        reset(false);
    }

    void reset(bool thin) noexcept
    {
        svf_.reset();
        thin_.reset(thin ? 1.0f : 0.0f);
        turn_.reset(1.0f);
    }

    // `beat`: the master beat of the first frame.
    void process(float* left, float* right, int frames, bool thin, Turn turn, double beat, double beatsPerFrame, int beatsPerBar) noexcept
    {
        thin_.setTarget(thin ? 1.0f : 0.0f);
        if (!thin && thin_.isSettled()) {
            svf_.reset();
        } else {
            for (int f = 0; f < frames; ++f) {
                const float wet = thin_.next();
                const Stereo high = svf_.process({left[f], right[f]}, kThinHz, Svf::Type::HighPass);
                left[f] += (high.l - left[f]) * wet;
                right[f] += (high.r - right[f]) * wet;
            }
        }
        if (turn.bars <= 0 && turn_.isSettled() && turn_.current() == 1.0f) return;
        for (int f = 0; f < frames; ++f) {
            turn_.setTarget(turn.heard(beat + (f + fadeFrames_) * beatsPerFrame, beatsPerBar) ? 1.0f : 0.0f);
            const float gain = turn_.next();
            left[f] *= gain;
            right[f] *= gain;
        }
    }

private:
    Svf svf_;
    LinearRamp thin_, turn_;
    double fadeFrames_ = 480.0;
};

}  // namespace sinter::dsp
