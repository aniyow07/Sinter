#pragma once

// Telephone: only the middle of the sound (about 400 Hz to 3 kHz, 24 dB/octave on each side),
// a little driven: a voice on the radio or a phone.

#include "dsp/effects/svf.h"

#include <cmath>

namespace sinter::dsp {

class Telephone final : public Effect {
public:
    static constexpr double kLowHz = 400.0, kHighHz = 3000.0;
    static constexpr float kDrive = 2.0f;

    void prepare(double sampleRate) override
    {
        for (auto* f : {&low1_, &low2_, &high1_, &high2_}) f->prepare(sampleRate);
    }
    void reset() noexcept override
    {
        for (auto* f : {&low1_, &low2_, &high1_, &high2_}) f->reset();
    }
    void press(const EffectTime&) noexcept override { reset(); }
    Stereo process(Stereo in, const EffectTime&) noexcept override
    {
        Stereo s = high2_.process(high1_.process(in, kLowHz, Svf::Type::HighPass), kLowHz, Svf::Type::HighPass);
        s = low2_.process(low1_.process(s, kHighHz, Svf::Type::LowPass), kHighHz, Svf::Type::LowPass);
        return {std::tanh(kDrive * s.l) / kDrive * 1.4f, std::tanh(kDrive * s.r) / kDrive * 1.4f};
    }

private:
    Svf low1_, low2_, high1_, high2_;
};

}  // namespace sinter::dsp
