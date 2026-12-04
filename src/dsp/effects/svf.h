#pragma once

// Svf: a TPT state-variable filter (12 dB/octave), stereo, whose cutoff may move every frame.
// `damping` 2 / Q: sqrt(2) is Butterworth (no bump); lower rings at the cutoff.

#include "dsp/effects/effect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace sinter::dsp {

class Svf {
public:
    enum class Type { LowPass, HighPass, BandPass };
    void prepare(double sampleRate) noexcept { rate_ = sampleRate; }
    void reset() noexcept { ic1_ = ic2_ = {}; }

    Stereo process(Stereo in, double hz, Type type, double damping = std::numbers::sqrt2) noexcept
    {
        const double g = std::tan(std::numbers::pi * std::min(hz, 0.45 * rate_) / rate_);
        const double k = damping;
        const double a1 = 1.0 / (1.0 + g * (g + k));
        const double a2 = g * a1;
        const double a3 = g * a2;
        const auto run = [&](double v0, size_t ch) {
            const double v3 = v0 - ic2_[ch];
            const double v1 = a1 * ic1_[ch] + a2 * v3;
            const double v2 = ic2_[ch] + a2 * ic1_[ch] + a3 * v3;
            ic1_[ch] = 2.0 * v1 - ic1_[ch];
            ic2_[ch] = 2.0 * v2 - ic2_[ch];
            return static_cast<float>(type == Type::LowPass ? v2 : type == Type::BandPass ? v1 : v0 - k * v1 - v2);
        };
        return {run(in.l, 0), run(in.r, 1)};
    }

private:
    double rate_ = 48000.0;
    std::array<double, 2> ic1_{}, ic2_{};
};

// A cutoff gliding from `from` to `to` (Hz, even steps in pitch) over `beats`, then staying there.
class Glide {
public:
    void restart() noexcept { age_ = 0.0; }
    double next(double from, double to, double beats, double framesPerBeat) noexcept
    {
        const double t = std::min(1.0, age_ / std::max(1.0, beats * framesPerBeat));
        age_ += 1.0;
        return from * std::pow(to / from, t);
    }

private:
    double age_ = 0.0;
};

}  // namespace sinter::dsp
