#pragma once

// Slicer: cuts the music into half beats on the master grid and plays some of them again, in a
// fixed order.

#include "dsp/effects/history.h"

#include <array>

namespace sinter::dsp {

class Slicer final : public Effect {
public:
    static constexpr double kStepBeats = 0.5;
    static constexpr std::array<int, 8> kBack{0, 1, 2, 2, 0, 1, 3, 2};  // each step plays the one this many steps earlier
    static constexpr double kFadeSeconds = 0.003;
    static constexpr double kHistorySeconds = 4.0;

    void prepare(double sampleRate) override
    {
        history_.prepare(kHistorySeconds, sampleRate);
        fadeFrames_ = std::max(1.0, kFadeSeconds * sampleRate);
    }
    void reset() noexcept override { history_.reset(); }
    void listen(Stereo in) noexcept override { history_.push(in); }
    void press(const EffectTime&) noexcept override {}
    Stereo process(Stereo, const EffectTime& t) noexcept override
    {
        const double step = t.beat / kStepBeats, whole = std::floor(step);
        const double length = kStepBeats * t.framesPerBeat;
        const double frames = (step - whole) * length;  // since the step began
        const auto n = static_cast<size_t>(((static_cast<int64_t>(whole) % 8) + 8) % 8);
        const double back = kBack[n] * length;
        const Stereo s = history_.between(std::max(0.0, static_cast<double>(history_.written() - 1) - back));
        const auto g = static_cast<float>(std::clamp(std::min(frames, length - frames) / fadeFrames_, 0.0, 1.0));
        return {s.l * g, s.r * g};
    }

private:
    History history_;
    double fadeFrames_ = 144.0;
};

}  // namespace sinter::dsp
