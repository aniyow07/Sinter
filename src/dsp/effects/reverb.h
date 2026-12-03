#pragma once

// Reverb: a big room (parallel combs with damping, then all-passes, after Schroeder and Moorer;
// the right side is a little longer, for width). The lows are kept out so it never gets muddy.

#include "dsp/effects/svf.h"

#include <cstdint>
#include <vector>

namespace sinter::dsp {

class Reverb final : public Effect {
public:
    static constexpr double kTailSeconds = 5.0;  // after the last sound sent: too quiet to hear by then
    void prepare(double sampleRate) override;
    void reset() noexcept override;
    void press(const EffectTime&) noexcept override {}
    Stereo process(Stereo in, const EffectTime& time) noexcept override;
    bool hasTail() const noexcept override { return true; }
    bool ringing() const noexcept override { return left_ > 0; }

private:
    struct Line {
        std::vector<float> buffer;
        size_t at = 0;
        float damped = 0.0f;
        void prepare(double frames);
        void reset() noexcept;
        float comb(float in) noexcept;
        float allPass(float in) noexcept;
    };
    struct Side {
        std::array<Line, 6> combs;
        std::array<Line, 3> allPasses;
        float process(float in) noexcept;
    };
    std::array<Side, 2> sides_;
    Svf lowCut_;
    int64_t tailFrames_ = 0, left_ = 0;
    bool dirty_ = false;  // the lines hold sound
};

}  // namespace sinter::dsp
