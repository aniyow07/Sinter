#pragma once

// Freeze: holds the moment of the press as an endless wash on top of the music (many overlapping
// pieces of the last half second, with soft edges). Fades out over a second after the release.

#include "dsp/effects/history.h"
#include "dsp/effects/svf.h"

#include <array>
#include <numbers>
#include <vector>

namespace sinter::dsp {

class Freeze final : public Effect {
public:
    static constexpr double kSeconds = 0.6, kGrainSeconds = 0.3;
    static constexpr int kGrains = 6;
    static constexpr float kLevel = 0.45f;
    static constexpr double kFadeInSeconds = 0.15, kFadeOutSeconds = 1.0;
    static constexpr double kLowCutHz = 180.0;

    void prepare(double sampleRate) override
    {
        rate_ = sampleRate;
        history_.prepare(kSeconds, sampleRate);
        moment_.assign(static_cast<size_t>(kSeconds * sampleRate), {});
        grain_ = std::max<int64_t>(16, static_cast<int64_t>(kGrainSeconds * sampleRate));
        lowCut_.prepare(sampleRate);
        reset();
    }
    void reset() noexcept override
    {
        history_.reset();
        lowCut_.reset();
        level_ = 0.0f;
        held_ = false;
    }
    void listen(Stereo in) noexcept override { history_.push(in); }
    void press(const EffectTime&) noexcept override
    {
        if (level_ > 0.0f) {  // still fading out: that moment comes back
            held_ = true;
            return;
        }
        const auto n = static_cast<int64_t>(moment_.size());
        for (int64_t k = 0; k < n; ++k) moment_[static_cast<size_t>(k)] = history_.at(history_.written() - n + k);
        for (int g = 0; g < kGrains; ++g) grains_[static_cast<size_t>(g)] = {pick(), g * grain_ / kGrains};
        lowCut_.reset();
        held_ = true;
    }
    void release() noexcept override { held_ = false; }
    Stereo process(Stereo, const EffectTime& t) noexcept override
    {
        const double seconds = held_ ? kFadeInSeconds : -kFadeOutSeconds;
        level_ = std::clamp(level_ + static_cast<float>(1.0 / (seconds * rate_)), 0.0f, 1.0f);
        Stereo sum;
        for (auto& g : grains_) {
            const double at = static_cast<double>(g.age) / static_cast<double>(grain_);
            const auto w = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * at));
            const Stereo s = moment_[static_cast<size_t>(g.start + g.age)];
            sum.l += w * s.l;
            sum.r += w * s.r;
            if (++g.age >= grain_) g = {pick(), 0};
        }
        const Stereo out = lowCut_.process(sum, kLowCutHz, Svf::Type::HighPass);
        const float gain = kLevel * level_ * t.amount;
        return {gain * out.l, gain * out.r};
    }
    bool usesAmount() const noexcept override { return true; }
    bool hasTail() const noexcept override { return true; }
    bool ringing() const noexcept override { return held_ || level_ > 0.0f; }

private:
    struct Grain {
        int64_t start = 0, age = 0;
    };
    int64_t pick() noexcept  // a start, anywhere in the moment
    {
        seed_ ^= seed_ << 13;
        seed_ ^= seed_ >> 17;
        seed_ ^= seed_ << 5;
        const int64_t room = static_cast<int64_t>(moment_.size()) - grain_;
        return room > 0 ? static_cast<int64_t>(seed_) % room : 0;
    }
    double rate_ = 48000.0;
    History history_;
    std::vector<Stereo> moment_;
    std::array<Grain, kGrains> grains_{};
    int64_t grain_ = 14400;
    Svf lowCut_;
    float level_ = 0.0f;
    bool held_ = false;
    std::uint32_t seed_ = 2463534242u;
};

}  // namespace sinter::dsp
