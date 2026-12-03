#pragma once

// TapeStop: the mix slows to a halt over 1 beat (the playback rate falls evenly to 0).

#include "dsp/effects/history.h"

namespace sinter::dsp {

class TapeStop final : public Effect {
public:
    static constexpr double kBeats = 1.0;
    static constexpr double kHistorySeconds = 2.0;  // half of the stop's length is enough
    void prepare(double sampleRate) override { history_.prepare(kHistorySeconds, sampleRate); }
    void reset() noexcept override { history_.reset(); }
    void listen(Stereo in) noexcept override { history_.push(in); }
    void press(const EffectTime&) noexcept override
    {
        read_ = static_cast<double>(history_.written());  // the first frame of this block
        age_ = 0.0;
    }
    Stereo process(Stereo, const EffectTime& t) noexcept override
    {
        const double speed = std::max(0.0, 1.0 - age_ / std::max(1.0, kBeats * t.framesPerBeat));
        age_ += 1.0;
        if (speed <= 0.0) return {};
        const Stereo s = history_.between(read_);
        read_ += speed;  // never passes the newest frame: speed <= 1
        const auto g = static_cast<float>(std::sqrt(speed));  // the sound dies away as it stops
        return {s.l * g, s.r * g};
    }

private:
    History history_;
    double read_ = 0.0;  // absolute frame being read
    double age_ = 0.0;   // frames since the press
};

}  // namespace sinter::dsp
