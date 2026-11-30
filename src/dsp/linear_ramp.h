#pragma once

// LinearRamp: moves a value (usually a gain) toward a target in a straight line
// over a fixed time, one sample at a time. Engine rule: every gain, mute or solo
// change is ramped over 5-10 ms so it never clicks.
//
//     LinearRamp gain;
//     gain.prepare(sampleRate, 0.010);   // 10 ms for a full 0 -> 1 move
//     gain.setTarget(0.5f);              // any time
//     out[i] = in[i] * gain.next();      // per sample, realtime safe

#include <algorithm>

namespace sinter::dsp {

class LinearRamp {
public:
    // fullScaleSeconds: time a full 0 -> 1 change takes. Smaller moves take proportionally less.
    void prepare(double sampleRate, double fullScaleSeconds) noexcept
    {
        const double samples = std::max(1.0, sampleRate * fullScaleSeconds);
        step_ = static_cast<float>(1.0 / samples);
    }

    // Jumps straight to a value (use only while silent, e.g. before playback starts).
    void reset(float value) noexcept
    {
        current_ = value;
        target_ = value;
    }

    void setTarget(float target) noexcept { target_ = target; }

    float next() noexcept
    {
        if (current_ < target_)      current_ = std::min(current_ + step_, target_);
        else if (current_ > target_) current_ = std::max(current_ - step_, target_);
        return current_;
    }

    float current() const noexcept { return current_; }
    float target() const noexcept { return target_; }
    bool isSettled() const noexcept { return current_ == target_; }

private:
    float current_ = 0.0f;
    float target_ = 0.0f;
    float step_ = 1.0f;
};

} // namespace sinter::dsp
