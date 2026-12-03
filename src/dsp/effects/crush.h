#pragma once

// Crush: lo-fi. Holds each sample for a while (a low sample rate) and rounds it to few steps.

#include "dsp/effects/effect.h"

#include <algorithm>
#include <cmath>

namespace sinter::dsp {

class Crush final : public Effect {
public:
    static constexpr double kRateHz = 7000.0;
    static constexpr float kSteps = 24.0f;  // from 0 to full scale
    void prepare(double sampleRate) override { step_ = std::min(1.0, kRateHz / sampleRate); }
    void reset() noexcept override {}
    void press(const EffectTime&) noexcept override { phase_ = 1.0; }  // take a new sample at once
    Stereo process(Stereo in, const EffectTime&) noexcept override
    {
        if (phase_ >= 1.0) {
            phase_ -= 1.0;
            held_ = {std::round(in.l * kSteps) / kSteps, std::round(in.r * kSteps) / kSteps};
        }
        phase_ += step_;
        return held_;
    }

private:
    double step_ = 1.0, phase_ = 1.0;
    Stereo held_;
};

}  // namespace sinter::dsp
