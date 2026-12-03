#pragma once

// Stutter: repeats the slice before the press (a beat or a part of one). The length may change
// while it is held: a roll.

#include "dsp/effects/slice_loop.h"

namespace sinter::dsp {

class Stutter final : public Effect {
public:
    void prepare(double sampleRate) override { loop_.prepare(sampleRate); }
    void reset() noexcept override { loop_.reset(); }
    void listen(Stereo in) noexcept override { loop_.listen(in); }
    void press(const EffectTime& t) noexcept override
    {
        beats_ = t.stutterBeats;
        loop_.start(fitting(t), t.framesPerBeat);
    }
    Stereo process(Stereo, const EffectTime& t) noexcept override
    {
        if (t.stutterBeats != beats_) {
            beats_ = t.stutterBeats;
            loop_.resize(fitting(t));
        }
        return loop_.next(false);
    }

private:
    double fitting(const EffectTime& t) const noexcept  // slow songs: shorter, so it still repeats in time
    {
        double frames = beats_ * t.framesPerBeat;
        while (frames > SliceLoop::kLongestSeconds * loop_.rate()) frames *= 0.5;
        return frames;
    }
    double beats_ = 0.125;
    SliceLoop loop_;
};

}  // namespace sinter::dsp
