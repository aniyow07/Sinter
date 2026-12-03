#pragma once

// Filter: a low-pass gliding down over 2 beats, then staying there. BassCut: its opposite, a
// high-pass gliding up.

#include "dsp/effects/svf.h"

namespace sinter::dsp {

template <Svf::Type kType>
class FilterSweep final : public Effect {
public:
    static constexpr double kFromHz = kType == Svf::Type::LowPass ? 20000.0 : 20.0;
    static constexpr double kToHz = kType == Svf::Type::LowPass ? 300.0 : 800.0;
    static constexpr double kBeats = 2.0;
    void prepare(double sampleRate) override { svf_.prepare(sampleRate); }
    void reset() noexcept override { svf_.reset(); }
    void press(const EffectTime&) noexcept override
    {
        svf_.reset();
        glide_.restart();
    }
    bool usesAmount() const noexcept override { return true; }  // how far it glides
    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        return svf_.process(in, glide_.next(kFromHz, kFromHz * std::pow(kToHz / kFromHz, static_cast<double>(t.amount)), kBeats, t.framesPerBeat), kType);
    }

private:
    Svf svf_;
    Glide glide_;
};

using Filter = FilterSweep<Svf::Type::LowPass>;
using BassCut = FilterSweep<Svf::Type::HighPass>;

}  // namespace sinter::dsp
