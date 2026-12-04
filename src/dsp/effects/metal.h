#pragma once

// Metal: the sound through four short delays that feed back into themselves, at lengths with no
// common note, so the whole mix rings like a sheet of metal without being tuned to any key.

#include "dsp/effects/history.h"

#include <array>
#include <cmath>

namespace sinter::dsp {

class Metal final : public Effect {
public:
    static constexpr std::array<double, 4> kSeconds{0.00311, 0.00467, 0.00631, 0.00889};
    static constexpr float kFeedback = 0.82f;
    static constexpr float kWet = 0.35f;  // each comb's share

    void prepare(double sampleRate) override
    {
        for (size_t i = 0; i < kSeconds.size(); ++i) {
            lines_[i].prepare(kSeconds[i] + 0.001, sampleRate);
            delays_[i] = static_cast<int64_t>(std::lround(kSeconds[i] * sampleRate));
        }
    }
    void reset() noexcept override
    {
        for (auto& l : lines_) l.reset();
    }
    void press(const EffectTime&) noexcept override { reset(); }
    Stereo process(Stereo in, const EffectTime&) noexcept override
    {
        Stereo out{0.4f * in.l, 0.4f * in.r};
        for (size_t i = 0; i < lines_.size(); ++i) {
            const Stereo late = lines_[i].at(lines_[i].written() - delays_[i]);
            lines_[i].push({in.l + kFeedback * late.l, in.r + kFeedback * late.r});
            out.l += kWet * late.l;
            out.r += kWet * late.r;
        }
        return {std::tanh(out.l), std::tanh(out.r)};  // the rings never run away
    }

private:
    std::array<History, kSeconds.size()> lines_;
    std::array<int64_t, kSeconds.size()> delays_{};
};

}  // namespace sinter::dsp
