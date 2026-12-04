#pragma once

// DjFilter: one knob on the whole mix. Left of the middle a low-pass closes down (to 200 Hz at
// the far left), right of it a high-pass opens up (to 3 kHz at the far right); in the middle the
// sound passes untouched, bit for bit. The knob is smoothed (no zipper) and the filter fades in
// near the middle, so turning through it never clicks. Realtime safe.

#include "dsp/effects/svf.h"

#include <algorithm>
#include <cmath>

namespace sinter::dsp {

class DjFilter {
public:
    static constexpr double kLowestHz = 200.0;   // low-pass, far left
    static constexpr double kHighestHz = 3000.0; // high-pass, far right
    static constexpr double kSmoothSeconds = 0.03;
    static constexpr double kFadeIn = 0.06;     // of the knob's half: the filter fades in this far from the middle
    static constexpr double kDamping = 1.0;     // a little bump at the cutoff, like a DJ mixer's

    void prepare(double sampleRate) noexcept
    {
        rate_ = sampleRate;
        svf_.prepare(sampleRate);
        smooth_ = 1.0 - std::exp(-1.0 / (kSmoothSeconds * sampleRate));
        reset(0.0f);
    }
    void reset(float position) noexcept
    {
        svf_.reset();
        now_ = std::clamp(static_cast<double>(position), -1.0, 1.0);
    }

    // `position`: -1 (far left) .. 0 (off) .. 1 (far right). In place, stereo.
    void process(float* left, float* right, int frames, float position) noexcept
    {
        const double target = std::clamp(static_cast<double>(position), -1.0, 1.0);
        if (target == 0.0 && std::abs(now_) < 1e-4) {  // off: untouched
            now_ = 0.0;
            svf_.reset();
            return;
        }
        for (int f = 0; f < frames; ++f) {
            const double was = now_;
            now_ += smooth_ * (target - now_);
            if ((was < 0.0) != (now_ < 0.0)) svf_.reset();  // through the middle, where it is not heard
            const double amount = std::abs(now_);
            const auto wet = static_cast<float>(std::min(1.0, amount / kFadeIn));
            const bool low = now_ < 0.0;
            const double hz = low ? 20000.0 * std::pow(kLowestHz / 20000.0, amount) : 20.0 * std::pow(kHighestHz / 20.0, amount);
            const Stereo in{left[f], right[f]};
            const Stereo out = svf_.process(in, hz, low ? Svf::Type::LowPass : Svf::Type::HighPass, kDamping);
            left[f] = in.l + wet * (out.l - in.l);
            right[f] = in.r + wet * (out.r - in.r);
        }
    }

private:
    double rate_ = 48000.0, smooth_ = 0.001, now_ = 0.0;
    Svf svf_;
};

}  // namespace sinter::dsp
