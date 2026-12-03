#pragma once

// Stutter: repeats the slice before the press (1/8 or 1/4 beat).

#include "dsp/effects/slice_loop.h"

namespace sinter::dsp {

class Stutter final : public Effect {
public:
    void prepare(double sampleRate) override { loop_.prepare(sampleRate); }
    void reset() noexcept override { loop_.reset(); }
    void listen(Stereo in) noexcept override { loop_.listen(in); }
    void press(const EffectTime& t) noexcept override { loop_.start(t.stutterBeats * t.framesPerBeat); }
    Stereo process(Stereo, const EffectTime&) noexcept override { return loop_.next(false); }

private:
    SliceLoop loop_;
};

}  // namespace sinter::dsp
