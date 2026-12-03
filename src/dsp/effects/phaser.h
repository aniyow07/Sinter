#pragma once

// Phaser: notches that sweep up and down through the sound over 4 beats (six all-pass filters).

#include "dsp/effects/effect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace sinter::dsp {

class Phaser final : public Effect {
public:
    static constexpr double kLowHz = 300.0, kHighHz = 3500.0;
    static constexpr double kSweepBeats = 4.0;
    static constexpr float kFeedback = 0.55f;

    void prepare(double sampleRate) override
    {
        rate_ = sampleRate;
        reset();
    }
    void reset() noexcept override
    {
        stages_ = {};
        last_ = {};
    }
    void press(const EffectTime&) noexcept override
    {
        reset();
        age_ = 0.0;
    }
    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        const double swing = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * age_ / (kSweepBeats * t.framesPerBeat));
        age_ += 1.0;
        const double hz = kLowHz * std::pow(kHighHz / kLowHz, swing);
        const double g = std::tan(std::numbers::pi * std::min(hz, 0.45 * rate_) / rate_);
        const auto a = static_cast<float>((g - 1.0) / (g + 1.0));
        last_ = {run(in.l + kFeedback * last_.l, a, 0), run(in.r + kFeedback * last_.r, a, 1)};
        return {0.6f * (in.l + last_.l), 0.6f * (in.r + last_.r)};
    }

private:
    float run(float x, float a, std::size_t ch) noexcept
    {
        for (auto& s : stages_[ch]) {
            const float y = a * x + s;
            s = x - a * y;
            x = y;
        }
        return x;
    }
    double rate_ = 48000.0, age_ = 0.0;
    std::array<std::array<float, 6>, 2> stages_{};
    Stereo last_;
};

}  // namespace sinter::dsp
