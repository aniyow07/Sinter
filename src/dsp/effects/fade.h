#pragma once

// Fade: while held, the whole mix fades out over 1 bar (4 beats) of the master tempo; after the
// release it fades back in over the same time, from wherever it got to (no jump on a quick
// press). The amount is how far down it goes: 1 to silence, 0.5 to half the level.
//
// A replacing effect that rings: the runner keeps it in after the release until it is back up.

#include "dsp/effects/effect.h"

#include <algorithm>

namespace sinter::dsp {

class Fade final : public Effect {
public:
    static constexpr double kBeats = 4.0;  // a full fade, out or back in

    void prepare(double) override {}
    void reset() noexcept override
    {
        depth_ = 0.0;
        held_ = false;
    }
    void press(const EffectTime&) noexcept override { held_ = true; }
    void release() noexcept override { held_ = false; }

    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        const double step = 1.0 / (kBeats * std::max(1.0, t.framesPerBeat));
        depth_ = held_ ? std::min(1.0, depth_ + step) : std::max(0.0, depth_ - step);
        const auto g = gain(depth_, t.amount);
        return {in.l * g, in.r * g};
    }

    bool usesAmount() const noexcept override { return true; }
    bool ringing() const noexcept override { return !held_ && depth_ > 0.0; }

    // The level at `depth` (0 none, 1 all the way). Full depth at amount 1 is (1 - depth)^2: the
    // ear hears loudness roughly in dB, so a straight line in gain would seem to hang on and
    // then drop away at the end; the square spreads the fade evenly over the bar.
    static float gain(double depth, float amount) noexcept
    {
        const double d = std::clamp(depth, 0.0, 1.0);
        const double shape = 1.0 - (1.0 - d) * (1.0 - d);
        return static_cast<float>(1.0 - std::clamp(static_cast<double>(amount), 0.0, 1.0) * shape);
    }

private:
    double depth_ = 0.0;  // how far the fade has gone, 0 to 1
    bool held_ = false;
};

}  // namespace sinter::dsp
