#pragma once

// Gate: chops the sound on and off 4 times a beat, on the master grid.

#include "dsp/effects/effect.h"

#include <algorithm>
#include <cmath>

namespace sinter::dsp {

class Gate final : public Effect {
public:
    static constexpr double kStepBeats = 0.25;  // on for the first half, off for the second
    static constexpr double kFadeSeconds = 0.005;
    void prepare(double sampleRate) override { fadeFrames_ = std::max(1.0, kFadeSeconds * sampleRate); }
    void reset() noexcept override {}
    void press(const EffectTime&) noexcept override {}
    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        const double at = t.beat / kStepBeats;
        const double frames = (at - std::floor(at)) * kStepBeats * t.framesPerBeat;  // since the step began
        const double half = 0.5 * kStepBeats * t.framesPerBeat;
        const auto g = static_cast<float>(std::clamp(std::min(frames, half - frames) / fadeFrames_, 0.0, 1.0));
        return {in.l * g, in.r * g};
    }

private:
    double fadeFrames_ = 240.0;
};

}  // namespace sinter::dsp
