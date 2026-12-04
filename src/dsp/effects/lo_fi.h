#pragma once

// LoFi: an old record: dull highs, a slow wobble in pitch, and crackle. The same on both sides.

#include "dsp/effects/history.h"
#include "dsp/effects/svf.h"

#include <cmath>
#include <cstdint>
#include <numbers>

namespace sinter::dsp {

class LoFi final : public Effect {
public:
    static constexpr double kHighHz = 3500.0, kLowHz = 120.0;
    static constexpr double kWobbleHz = 0.6, kWobbleSeconds = 0.0012;  // slow wow
    static constexpr double kFlutterHz = 6.0, kFlutterSeconds = 0.00015;
    static constexpr double kCracklesPerSecond = 9.0;
    static constexpr float kCrackle = 0.06f;

    void prepare(double sampleRate) override
    {
        rate_ = sampleRate;
        line_.prepare(0.01, sampleRate);
        low_.prepare(sampleRate);
        high_.prepare(sampleRate);
        clickLow_.prepare(sampleRate);
    }
    void reset() noexcept override
    {
        line_.reset();
        low_.reset();
        high_.reset();
        clickLow_.reset();
        age_ = 0.0;
        seed_ = 0x9e3779b9u;
    }
    void press(const EffectTime&) noexcept override { reset(); }
    Stereo process(Stereo in, const EffectTime&) noexcept override
    {
        line_.push(in);
        const double time = age_ / rate_;
        age_ += 1.0;
        const double wobble = kWobbleSeconds * (0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * kWobbleHz * time)) +
                              kFlutterSeconds * (0.5 + 0.5 * std::sin(2.0 * std::numbers::pi * kFlutterHz * time));
        const double at = static_cast<double>(line_.written() - 1) - (0.002 + wobble) * rate_;
        Stereo s = at > 0.0 ? line_.between(at) : Stereo{};
        s = high_.process(low_.process(s, kHighHz, Svf::Type::LowPass), kLowHz, Svf::Type::HighPass);
        // Crackle: rare single-sample pops, softened.
        float pop = 0.0f;
        if (static_cast<double>(random()) * (1.0 / 4294967296.0) < kCracklesPerSecond / rate_)
            pop = kCrackle * (static_cast<float>(random() & 0xffff) / 32768.0f - 1.0f);
        const float crackle = clickLow_.process({pop, pop}, 6000.0, Svf::Type::LowPass).l;
        return {s.l + crackle, s.r + crackle};
    }

private:
    std::uint32_t random() noexcept  // xorshift: the same crackle every time
    {
        seed_ ^= seed_ << 13;
        seed_ ^= seed_ >> 17;
        seed_ ^= seed_ << 5;
        return seed_;
    }
    double rate_ = 48000.0;
    History line_;
    Svf low_, high_, clickLow_;
    double age_ = 0.0;
    std::uint32_t seed_ = 0x9e3779b9u;
};

}  // namespace sinter::dsp
