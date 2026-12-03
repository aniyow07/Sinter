#pragma once

// Flanger: the sound against a slightly later copy of itself, sweeping over 4 beats: a jet plane.

#include "dsp/effects/history.h"

#include <numbers>

namespace sinter::dsp {

class Flanger final : public Effect {
public:
    static constexpr double kShortestSeconds = 0.0007, kLongestSeconds = 0.006;
    static constexpr double kSweepBeats = 4.0;
    static constexpr float kFeedback = 0.65f;

    void prepare(double sampleRate) override
    {
        rate_ = sampleRate;
        line_.prepare(0.02, sampleRate);
    }
    void reset() noexcept override { line_.reset(); }
    void press(const EffectTime&) noexcept override
    {
        line_.reset();
        age_ = 0.0;
    }
    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        const double swing = 0.5 + 0.5 * std::cos(2.0 * std::numbers::pi * age_ / (kSweepBeats * t.framesPerBeat));
        age_ += 1.0;
        const double delay = rate_ * (kShortestSeconds + (kLongestSeconds - kShortestSeconds) * swing * swing);
        const double at = static_cast<double>(line_.written()) - delay;
        const Stereo late = at > 0.0 ? line_.between(at) : Stereo{};
        line_.push({in.l + kFeedback * late.l, in.r + kFeedback * late.r});
        return {0.6f * (in.l + late.l), 0.6f * (in.r + late.r)};
    }

private:
    double rate_ = 48000.0;
    History line_;
    double age_ = 0.0;
};

}  // namespace sinter::dsp
