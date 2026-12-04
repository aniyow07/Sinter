#pragma once

// AutoWah: a ringing filter that opens at every 1/8 note of the master grid and closes over it,
// so the sound says "wow" in time.

#include "dsp/effects/svf.h"

#include <cmath>

namespace sinter::dsp {

class AutoWah final : public Effect {
public:
    static constexpr double kBeats = 0.5;  // one sweep
    static constexpr double kLowHz = 350.0, kHighHz = 3500.0;
    static constexpr double kDamping = 0.35;  // rings
    static constexpr float kLevel = 0.7f;     // as loud as the dry sound, about
    static constexpr double kAttack = 0.1;    // of a sweep: opens this fast, no click

    void prepare(double sampleRate) override { svf_.prepare(sampleRate); }
    void reset() noexcept override { svf_.reset(); }
    void press(const EffectTime&) noexcept override { svf_.reset(); }
    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        const double phase = std::fmod(std::fmod(t.beat, kBeats) + kBeats, kBeats) / kBeats;  // 0 on the grid
        const double open = phase < kAttack ? phase / kAttack : std::pow(1.0 - (phase - kAttack) / (1.0 - kAttack), 1.5);
        const Stereo s = svf_.process(in, kLowHz * std::pow(kHighHz / kLowHz, open), Svf::Type::LowPass, kDamping);
        return {kLevel * s.l, kLevel * s.r};
    }

private:
    Svf svf_;
};

}  // namespace sinter::dsp
