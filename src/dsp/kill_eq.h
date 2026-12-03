#pragma once

// KillEq: takes the lows, mids or highs out of the whole mix (two 24 dB/octave crossovers, as DJ
// mixers do). With nothing taken out the audio passes through bit for bit. Every change fades.
// Audio thread; realtime safe after prepare().

#include "dsp/effects/svf.h"
#include "dsp/linear_ramp.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace sinter::dsp {

class KillEq {
public:
    static constexpr double kLowHz = 250.0, kHighHz = 2500.0;
    static constexpr double kFadeSeconds = 0.010;
    static constexpr std::uint32_t kLow = 1, kMid = 2, kHigh = 4;  // bits of `killed`

    void prepare(double sampleRate) noexcept
    {
        for (auto& c : crossovers_) c.prepare(sampleRate);
        for (auto& g : gains_) g.prepare(sampleRate, kFadeSeconds);
        wet_.prepare(sampleRate, kFadeSeconds);
        reset(0);
    }
    void reset(std::uint32_t killed) noexcept
    {
        for (auto& c : crossovers_) c.reset();
        for (std::size_t b = 0; b < 3; ++b) gains_[b].reset((killed >> b & 1u) != 0 ? 0.0f : 1.0f);
        wet_.reset(killed != 0 ? 1.0f : 0.0f);
    }

    void process(float* left, float* right, int frames, std::uint32_t killed) noexcept
    {
        bool whole = killed == 0;
        for (std::size_t b = 0; b < 3; ++b) {
            gains_[b].setTarget((killed >> b & 1u) != 0 ? 0.0f : 1.0f);
            whole = whole && gains_[b].isSettled();
        }
        if (whole && wet_.isSettled() && wet_.current() == 0.0f) {
            for (auto& c : crossovers_) c.reset();
            return;
        }
        for (int f = 0; f < frames; ++f) {
            const Stereo in{left[f], right[f]};
            Stereo low, rest, mid, high, lowA, lowB;
            crossovers_[0].split(in, kLowHz, low, rest);
            crossovers_[1].split(rest, kHighHz, mid, high);
            crossovers_[2].split(low, kHighHz, lowA, lowB);  // the same delay as the others have
            const float gl = gains_[0].next(), gm = gains_[1].next(), gh = gains_[2].next();
            const Stereo out{gl * (lowA.l + lowB.l) + gm * mid.l + gh * high.l, gl * (lowA.r + lowB.r) + gm * mid.r + gh * high.r};
            wet_.setTarget(killed == 0 && gl == 1.0f && gm == 1.0f && gh == 1.0f ? 0.0f : 1.0f);
            const float w = wet_.next();
            left[f] += w * (out.l - in.l);
            right[f] += w * (out.r - in.r);
        }
    }

private:
    struct Crossover {  // Linkwitz-Riley: two Butterworth filters in a row on each side
        std::array<Svf, 2> lows, highs;
        void prepare(double rate) noexcept
        {
            for (auto* pair : {&lows, &highs})
                for (auto& s : *pair) s.prepare(rate);
        }
        void reset() noexcept
        {
            for (auto* pair : {&lows, &highs})
                for (auto& s : *pair) s.reset();
        }
        void split(Stereo in, double hz, Stereo& low, Stereo& high) noexcept
        {
            low = lows[1].process(lows[0].process(in, hz, Svf::Type::LowPass), hz, Svf::Type::LowPass);
            high = highs[1].process(highs[0].process(in, hz, Svf::Type::HighPass), hz, Svf::Type::HighPass);
        }
    };
    std::array<Crossover, 3> crossovers_;
    std::array<LinearRamp, 3> gains_;
    LinearRamp wet_;
};

}  // namespace sinter::dsp
