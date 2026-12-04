#pragma once

// Stutter (beat roll): repeats one step of the beat grid, a 1/4 to 1/32 note long, locked to the
// grid. A press keeps the step it lands in: its start was just heard and the rest plays on live,
// then that whole step repeats, every repeat on the grid. So it always grabs a whole step that
// starts on the beat (a hit, usually), never a sliver from before the press, and lets go on time.
// The length may change while held (a roll): shorter keeps the same start, longer takes the step
// of the new length that it is in now.

#include "dsp/effects/history.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace sinter::dsp {

class Stutter final : public Effect {
public:
    static constexpr double kLongestSeconds = 1.0;
    static constexpr double kFadeSeconds = 0.002;  // at each repeat's edges: never a click

    void prepare(double sampleRate) override
    {
        rate_ = sampleRate;
        history_.prepare(kLongestSeconds, sampleRate);
        slice_.assign(static_cast<size_t>(std::ceil(kLongestSeconds * sampleRate)) + 1, {});
    }
    void reset() noexcept override { history_.reset(); }
    void listen(Stereo in) noexcept override { history_.push(in); }
    void press(const EffectTime& t) noexcept override
    {
        beats_ = t.stutterBeats;
        begin(t, false);
    }
    Stereo process(Stereo in, const EffectTime& t) noexcept override
    {
        if (t.stutterBeats != beats_) {
            beats_ = t.stutterBeats;
            const double step = fitting(t);
            if (step <= step_ && copied_) {  // shorter: the same start (on the grid of both)
                step_ = step;
                length_ = frames(step, t);
            } else {
                begin(t, true);
            }
        }
        const double into = std::fmod(std::max(0.0, t.beat - from_), step_);  // beats into the step
        const auto k = std::min(static_cast<int64_t>(into * t.framesPerBeat + 1e-6), length_ - 1);
        const double fade = std::max(1.0, std::min(kFadeSeconds * rate_, static_cast<double>(length_) / 4.0));
        if (!copied_) {
            if (t.beat - from_ < step_) {  // the first time through: live, fading out at its end
                const auto g = static_cast<float>(std::min(1.0, static_cast<double>(length_ - k) / fade));
                return {in.l * g, in.r * g};
            }
            for (int64_t i = 0; i < length_; ++i) slice_[static_cast<size_t>(i)] = history_.at(start_ + i);
            copied_ = true;
        }
        const double edge = std::min(static_cast<double>(k) + 1.0, static_cast<double>(length_ - k));
        const auto g = static_cast<float>(std::min(1.0, edge / fade));
        const Stereo s = slice_[static_cast<size_t>(k)];
        return {s.l * g, s.r * g};
    }

private:
    double fitting(const EffectTime& t) const noexcept  // slow songs: shorter, so it still repeats in time
    {
        double step = beats_;
        while (step * t.framesPerBeat > kLongestSeconds * rate_) step *= 0.5;
        return step;
    }
    int64_t frames(double step, const EffectTime& t) const noexcept
    {
        return std::clamp<int64_t>(std::llround(step * t.framesPerBeat), 16, static_cast<int64_t>(slice_.size()) - 1);
    }
    // The grid step `t.beat` is in: its start is in the past, the rest comes live. `heard`: the
    // frame at t.beat is already in history_ (inside process(); press() comes before it).
    void begin(const EffectTime& t, bool heard) noexcept
    {
        step_ = fitting(t);
        length_ = frames(step_, t);
        from_ = std::floor(t.beat / step_ + 1e-9) * step_;
        start_ = history_.written() - (heard ? 1 : 0) - std::llround((t.beat - from_) * t.framesPerBeat);
        copied_ = false;
    }

    double rate_ = 48000.0;
    History history_;
    std::vector<Stereo> slice_;
    double beats_ = 0.125;
    double step_ = 0.125;   // beats
    double from_ = 0.0;     // the beat the step starts on
    int64_t start_ = 0;     // its first frame, in history_
    int64_t length_ = 16;   // frames
    bool copied_ = false;   // the step has been heard once and is in slice_
};

}  // namespace sinter::dsp
