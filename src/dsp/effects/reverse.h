#pragma once

// Reverse: plays the last beat before the press backwards, over and over.

#include "dsp/effects/slice_loop.h"

namespace sinter::dsp {

class Reverse final : public Effect {
public:
    void prepare(double sampleRate) override { loop_.prepare(sampleRate); }
    void reset() noexcept override { loop_.reset(); }
    void listen(Stereo in) noexcept override { loop_.listen(in); }
    void press(const EffectTime& t) noexcept override
    {
        double beats = 1.0;  // slow songs: half a beat, so it still repeats in time
        while (beats * t.framesPerBeat > SliceLoop::kLongestSeconds * loop_.rate()) beats *= 0.5;
        loop_.start(beats * t.framesPerBeat);
    }
    Stereo process(Stereo, const EffectTime&) noexcept override { return loop_.next(true); }

private:
    SliceLoop loop_;
};

}  // namespace sinter::dsp
