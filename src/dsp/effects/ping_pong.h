#pragma once

// PingPong: an echo every half beat that jumps from the left side to the right one and back.

#include "dsp/effects/history.h"

namespace sinter::dsp {

class PingPong final : public Effect {
public:
    static constexpr double kBeats = 0.5;
    static constexpr double kLongestSeconds = 1.5;
    static constexpr float kFeedback = 0.62f;
    static constexpr float kLevel = 0.75f;
    static constexpr float kSoften = 0.7f;
    static constexpr int kRepeats = 22;  // 0.62^22: below -90 dB

    void prepare(double sampleRate) override
    {
        line_.prepare(kLongestSeconds, sampleRate);
        reset();
    }
    void reset() noexcept override
    {
        line_.reset();
        low_ = {};
        left_ = 0;
    }
    void press(const EffectTime& t) noexcept override
    {
        if (ringing()) return;
        reset();
        delay_ = std::clamp<int64_t>(std::llround(kBeats * t.framesPerBeat), 1, line_.size() - 1);
    }
    Stereo process(Stereo in, const EffectTime&) noexcept override
    {
        if (in.l != 0.0f || in.r != 0.0f) left_ = kRepeats * delay_;
        else if (left_ > 0) --left_;
        const Stereo late = line_.at(line_.written() - delay_);
        low_.l += kSoften * (late.l - low_.l);
        low_.r += kSoften * (late.r - low_.r);
        // Sounds enter on the left; each side feeds the other.
        line_.push({0.5f * (in.l + in.r) + kFeedback * low_.r, kFeedback * low_.l});
        return {kLevel * low_.l, kLevel * low_.r};
    }
    bool hasTail() const noexcept override { return true; }
    bool ringing() const noexcept override { return left_ > 0; }

private:
    History line_;
    Stereo low_;
    int64_t delay_ = 1, left_ = 0;
};

}  // namespace sinter::dsp
