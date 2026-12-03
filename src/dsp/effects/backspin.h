#pragma once

// Backspin: the record is pulled back. Plays backwards, fast, slowing to silence over 1 beat.

#include "dsp/effects/history.h"

namespace sinter::dsp {

class Backspin final : public Effect {
public:
    static constexpr double kBeats = 1.0;
    static constexpr double kSpeed = 3.0;  // backwards, at its fastest
    static constexpr double kRise = 0.12;  // part of the spin until it is that fast
    static constexpr double kHistorySeconds = 8.0;

    void prepare(double sampleRate) override { history_.prepare(kHistorySeconds, sampleRate); }
    void reset() noexcept override { history_.reset(); }
    void listen(Stereo in) noexcept override { history_.push(in); }
    void press(const EffectTime&) noexcept override
    {
        read_ = static_cast<double>(history_.written() - 1);
        age_ = 0.0;
    }
    Stereo process(Stereo, const EffectTime& t) noexcept override
    {
        const double at = age_ / std::max(1.0, kBeats * t.framesPerBeat);
        age_ += 1.0;
        if (at >= 1.0) return {};
        const double part = at < kRise ? at / kRise : (1.0 - at) / (1.0 - kRise);
        const Stereo s = history_.between(std::max(0.0, read_));
        read_ -= kSpeed * part;
        const auto g = static_cast<float>(std::sqrt(part));
        return {s.l * g, s.r * g};
    }

private:
    History history_;
    double read_ = 0.0;
    double age_ = 0.0;
};

}  // namespace sinter::dsp
