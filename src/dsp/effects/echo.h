#pragma once

// Echo: repeats every 3/4 beat, each one quieter and a little duller. Fades out by itself.

#include "dsp/effects/history.h"

namespace sinter::dsp {

class Echo final : public Effect {
public:
    static constexpr double kBeats = 0.75;
    static constexpr double kLongestSeconds = 2.0;
    static constexpr float kFeedback = 0.6f;
    static constexpr float kLevel = 0.6f;
    static constexpr float kSoften = 0.6f;  // one-pole low-pass on the repeats, 1 = none
    static constexpr int kRepeats = 20;     // 0.6^20: below -88 dB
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
        if (ringing()) return;  // its tail plays on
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
        line_.push({in.l + kFeedback * low_.l, in.r + kFeedback * low_.r});
        return {kLevel * low_.l, kLevel * low_.r};
    }
    bool hasTail() const noexcept override { return true; }
    bool ringing() const noexcept override { return left_ > 0; }

private:
    History line_;
    Stereo low_;
    int64_t delay_ = 1;
    int64_t left_ = 0;  // frames until the tail is too quiet to hear
};

}  // namespace sinter::dsp
