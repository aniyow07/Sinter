#pragma once

// Ducker: how loud the other parts may be while the drums hit: they dip on every kick and come
// back (a pump). Follows the lows of the drums, measured against their own loudest hits, so it
// works at any volume. Audio thread; realtime safe after prepare().

#include "dsp/effects/svf.h"
#include "dsp/linear_ramp.h"

#include <algorithm>
#include <cmath>

namespace sinter::dsp {

class Ducker {
public:
    static constexpr float kDepth = 0.7f;  // at a full hit the others are at 30%
    static constexpr double kKickHz = 160.0;
    static constexpr double kAttackSeconds = 0.004, kReleaseSeconds = 0.18, kLoudestSeconds = 4.0;
    static constexpr float kQuietest = 0.01f;  // hits below this are no hits

    void prepare(double sampleRate) noexcept
    {
        svf_.prepare(sampleRate);
        depth_.prepare(sampleRate, 0.050);
        const auto per = [&](double seconds) { return static_cast<float>(std::exp(-1.0 / (seconds * sampleRate))); };
        attack_ = per(kAttackSeconds);
        release_ = per(kReleaseSeconds);
        forget_ = per(kLoudestSeconds);
        reset();
    }
    void reset() noexcept
    {
        svf_.reset();
        level_ = 0.0f;
        loudest_ = kQuietest;
        depth_.reset(0.0f);
    }
    bool off() const noexcept { return depth_.isSettled() && depth_.current() == 0.0f; }
    void setOn(bool on) noexcept { depth_.setTarget(on ? 1.0f : 0.0f); }

    float next(Stereo drums) noexcept  // the gain of the other parts for this frame
    {
        const Stereo low = svf_.process(drums, kKickHz, Svf::Type::LowPass);
        const float hit = std::max(std::abs(low.l), std::abs(low.r));
        level_ = hit + (hit > level_ ? attack_ : release_) * (level_ - hit);
        loudest_ = std::max({kQuietest, loudest_ * forget_, level_});
        return 1.0f - kDepth * depth_.next() * (level_ / loudest_);
    }

private:
    Svf svf_;
    LinearRamp depth_;
    float level_ = 0.0f, loudest_ = kQuietest;
    float attack_ = 0.0f, release_ = 0.0f, forget_ = 0.0f;
};

}  // namespace sinter::dsp
