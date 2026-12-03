#include "dsp/effects/reverb.h"

namespace sinter::dsp {

namespace {
constexpr std::array<double, 6> kCombMs{29.7, 32.3, 35.1, 37.1, 41.1, 43.7};
constexpr std::array<double, 3> kAllPassMs{5.0, 8.9, 12.6};
constexpr double kWidthMs = 0.6;  // the right side's lines are this much longer
constexpr float kFeedback = 0.88f, kDamping = 0.25f, kAllPassGain = 0.5f;
constexpr float kSend = 0.10f;  // the combs ring: brings the wash near the mix's own level
constexpr double kLowCutHz = 200.0;
}  // namespace

void Reverb::Line::prepare(double frames)
{
    buffer.assign(static_cast<size_t>(std::max(1.0, std::round(frames))), 0.0f);
}

void Reverb::Line::reset() noexcept
{
    std::fill(buffer.begin(), buffer.end(), 0.0f);
    at = 0;
    damped = 0.0f;
}

float Reverb::Line::comb(float in) noexcept
{
    const float out = buffer[at];
    damped = out + kDamping * (damped - out);
    buffer[at] = in + kFeedback * damped;
    if (++at == buffer.size()) at = 0;
    return out;
}

float Reverb::Line::allPass(float in) noexcept
{
    const float late = buffer[at];
    const float put = in + kAllPassGain * late;
    buffer[at] = put;
    if (++at == buffer.size()) at = 0;
    return late - kAllPassGain * put;
}

float Reverb::Side::process(float in) noexcept
{
    float out = 0.0f;
    for (auto& c : combs) out += c.comb(in);
    for (auto& a : allPasses) out = a.allPass(out);
    return out;
}

void Reverb::prepare(double sampleRate)
{
    for (size_t s = 0; s < sides_.size(); ++s) {
        const double wider = s == 1 ? kWidthMs : 0.0;
        for (size_t i = 0; i < kCombMs.size(); ++i) sides_[s].combs[i].prepare((kCombMs[i] + wider) * 0.001 * sampleRate);
        for (size_t i = 0; i < kAllPassMs.size(); ++i) sides_[s].allPasses[i].prepare((kAllPassMs[i] + wider) * 0.001 * sampleRate);
    }
    lowCut_.prepare(sampleRate);
    tailFrames_ = static_cast<int64_t>(kTailSeconds * sampleRate);
    dirty_ = true;
    reset();
}

void Reverb::reset() noexcept
{
    left_ = 0;
    if (!dirty_) return;
    for (auto& side : sides_) {
        for (auto& c : side.combs) c.reset();
        for (auto& a : side.allPasses) a.reset();
    }
    lowCut_.reset();
    dirty_ = false;
}

Stereo Reverb::process(Stereo in, const EffectTime&) noexcept
{
    if (in.l != 0.0f || in.r != 0.0f) left_ = tailFrames_;
    else if (left_ > 0) --left_;
    dirty_ = true;
    const Stereo cut = lowCut_.process(in, kLowCutHz, Svf::Type::HighPass);
    return {sides_[0].process(cut.l * kSend), sides_[1].process(cut.r * kSend)};
}

}  // namespace sinter::dsp
