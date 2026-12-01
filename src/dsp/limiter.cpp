#include "dsp/limiter.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sinter::dsp {

void Limiter::prepare(double sampleRate, float ceilingDb, double lookaheadSeconds, double releaseSeconds)
{
    // 0.1 dB of safety: the 32-tap interpolator reads the sharpest peaks (a full-band step) a
    // little low compared with an ideal converter.
    ceiling_ = std::pow(10.0f, (ceilingDb - 0.1f) / 20.0f);
    lookahead_ = std::max(1, static_cast<int>(std::lround(lookaheadSeconds * sampleRate)));
    releaseCoefficient_ = static_cast<float>(1.0 - std::exp(-1.0 / (releaseSeconds * sampleRate)));

    // Windowed sinc: the value at fraction f between the two middle samples of the history.
    for (int p = 1; p < kPhases; ++p) {
        const double f = static_cast<double>(p) / kPhases;
        double sum = 0.0;
        auto& taps = phases_[static_cast<size_t>(p - 1)];
        for (int j = 0; j < kTaps; ++j) {
            const double t = f - (j - (kHalfTaps - 1));  // distance from tap j (oldest first)
            const double sinc = t == 0.0 ? 1.0 : std::sin(std::numbers::pi * t) / (std::numbers::pi * t);
            const double window = 0.5 + 0.5 * std::cos(std::numbers::pi * t / kHalfTaps);
            taps[static_cast<size_t>(j)] = static_cast<float>(sinc * window);
            sum += sinc * window;
        }
        for (auto& tap : taps) tap = static_cast<float>(tap / sum);  // unity gain at DC
    }
    for (auto& d : delay_) d.assign(static_cast<size_t>(latency()), 0.0f);
    // A true peak is shaped by the samples kHalfTaps either side of it: the gain must be down
    // for all of them, so it is held for the whole delay and the audio is delayed by the
    // look-ahead plus that span.
    required_.assign(static_cast<size_t>(latency() + 1), 1.0f);
    smoothing_.assign(static_cast<size_t>(lookahead_), 1.0f);
    reset();
}

void Limiter::reset()
{
    for (auto& h : history_) h.fill(0.0f);
    for (auto& d : delay_) std::fill(d.begin(), d.end(), 0.0f);
    std::fill(required_.begin(), required_.end(), 1.0f);
    std::fill(smoothing_.begin(), smoothing_.end(), 1.0f);
    historyAt_ = delayAt_ = requiredAt_ = smoothingAt_ = 0;
    smoothingSum_ = static_cast<double>(lookahead_);
    released_ = 1.0f;
    gain_ = 1.0f;
}

void Limiter::process(float* const* channels, int numChannels, int frames) noexcept
{
    numChannels = std::min(numChannels, kMaxChannels);
    const int delayLength = latency();
    for (int i = 0; i < frames; ++i) {
        // 1. True peak around the sample kHalfTaps back: the sample itself and 7 points after it.
        float peak = 0.0f;
        for (int c = 0; c < numChannels; ++c) {
            auto& h = history_[static_cast<size_t>(c)];
            h[static_cast<size_t>(historyAt_)] = channels[c][i];
            peak = std::max(peak, std::abs(h[static_cast<size_t>((historyAt_ + kHalfTaps) % kTaps)]));
            for (const auto& taps : phases_) {
                float v = 0.0f;
                for (int j = 0; j < kTaps; ++j) v += taps[static_cast<size_t>(j)] * h[static_cast<size_t>((historyAt_ + 1 + j) % kTaps)];
                peak = std::max(peak, std::abs(v));
            }
        }
        historyAt_ = (historyAt_ + 1) % kTaps;

        // 2. Gain this point needs; the smallest over the look-ahead window, with release.
        required_[static_cast<size_t>(requiredAt_)] = peak > ceiling_ ? ceiling_ / peak : 1.0f;
        requiredAt_ = (requiredAt_ + 1) % static_cast<int>(required_.size());
        const float held = *std::min_element(required_.begin(), required_.end());
        released_ = held < released_ ? held : released_ + (held - released_) * releaseCoefficient_;

        // 3. Moving average over the look-ahead: the gain glides down before the peak.
        smoothingSum_ += released_ - smoothing_[static_cast<size_t>(smoothingAt_)];
        smoothing_[static_cast<size_t>(smoothingAt_)] = released_;
        smoothingAt_ = (smoothingAt_ + 1) % lookahead_;
        gain_ = std::min(1.0f, static_cast<float>(smoothingSum_ / lookahead_));

        // 4. Delayed audio times the gain.
        for (int c = 0; c < numChannels; ++c) {
            auto& d = delay_[static_cast<size_t>(c)];
            const float delayed = d[static_cast<size_t>(delayAt_)];
            d[static_cast<size_t>(delayAt_)] = channels[c][i];
            channels[c][i] = delayed * gain_;
        }
        delayAt_ = (delayAt_ + 1) % delayLength;
    }
}

}  // namespace sinter::dsp
