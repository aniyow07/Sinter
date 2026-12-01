#pragma once

// LowCut: 2nd-order Butterworth high-pass (12 dB/octave) for the master bus guardrail:
// removes rumble below about 30 Hz that eats limiter headroom without being heard.
//
//     LowCut cut;
//     cut.prepare(48000.0, 30.0);          // any time before the audio starts
//     cut.process(channels, 2, frames);    // audio thread, in place

#include <array>
#include <cmath>
#include <numbers>

namespace sinter::dsp {

class LowCut {
public:
    static constexpr int kMaxChannels = 2;

    void prepare(double sampleRate, double cutoffHz = 30.0) noexcept
    {
        // RBJ cookbook high-pass, Q = 1/sqrt(2).
        const double w = 2.0 * std::numbers::pi * cutoffHz / sampleRate;
        const double alpha = std::sin(w) / std::numbers::sqrt2;  // sin(w) / (2Q)
        const double cosw = std::cos(w);
        const double a0 = 1.0 + alpha;
        b0_ = (1.0 + cosw) / 2.0 / a0;
        b1_ = -(1.0 + cosw) / a0;
        b2_ = b0_;
        a1_ = -2.0 * cosw / a0;
        a2_ = (1.0 - alpha) / a0;
        reset();
    }

    void reset() noexcept { state_ = {}; }

    void process(float* const* channels, int numChannels, int frames) noexcept
    {
        for (int c = 0; c < numChannels && c < kMaxChannels; ++c) {
            auto& s = state_[static_cast<size_t>(c)];
            float* x = channels[c];
            for (int i = 0; i < frames; ++i) {  // transposed direct form II, double state
                const double in = x[i];
                const double out = b0_ * in + s[0];
                s[0] = b1_ * in - a1_ * out + s[1];
                s[1] = b2_ * in - a2_ * out;
                x[i] = static_cast<float>(out);
            }
        }
    }

private:
    double b0_ = 1.0, b1_ = 0.0, b2_ = 0.0, a1_ = 0.0, a2_ = 0.0;
    std::array<std::array<double, 2>, kMaxChannels> state_{};
};

}  // namespace sinter::dsp
