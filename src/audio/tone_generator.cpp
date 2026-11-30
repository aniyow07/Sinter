#include "audio/tone_generator.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sinter {

namespace {
constexpr double kToneHz = 440.0;
constexpr double kRampSeconds = 0.010;
constexpr double kTwoPi = 2.0 * std::numbers::pi;
} // namespace

void ToneGenerator::setVolume(float volume) noexcept
{
    volume_.store(std::clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
}

void ToneGenerator::prepare(double sampleRate, int)
{
    sampleRate_ = sampleRate;
    phase_ = 0.0;
    gain_.prepare(sampleRate, kRampSeconds);
    gain_.reset(0.0f);
}

void ToneGenerator::render(float* const* out, int numChannels, int numFrames) noexcept
{
    gain_.setTarget(on_.load(std::memory_order_relaxed) ? volume_.load(std::memory_order_relaxed) : 0.0f);
    if (gain_.isSettled() && gain_.current() == 0.0f) return; // silent: nothing to add

    const double phaseStep = kTwoPi * kToneHz / sampleRate_;
    for (int i = 0; i < numFrames; ++i) {
        const float sample = gain_.next() * static_cast<float>(std::sin(phase_));
        phase_ += phaseStep;
        if (phase_ >= kTwoPi) phase_ -= kTwoPi;
        for (int ch = 0; ch < numChannels; ++ch) out[ch][i] += sample;
    }
}

} // namespace sinter
