#include "dsp/hold_effects.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace sinter::dsp {

void HoldEffects::prepare(double sampleRate)
{
    rate_ = sampleRate;
    const auto history = static_cast<size_t>(std::ceil(kHistorySeconds * sampleRate));
    histL_.assign(history, 0.0f);
    histR_.assign(history, 0.0f);
    sliceL_.assign(history / 2, 0.0f);
    sliceR_.assign(history / 2, 0.0f);
    for (auto& w : wet_) w.prepare(sampleRate, kFadeSeconds);
    reset();
}

void HoldEffects::reset() noexcept
{
    std::fill(histL_.begin(), histL_.end(), 0.0f);
    std::fill(histR_.begin(), histR_.end(), 0.0f);
    written_ = 0;
    for (auto& w : wet_) w.reset(0.0f);
    held_ = -1;
}

bool HoldEffects::active() const noexcept
{
    if (held_ >= 0) return true;
    for (const auto& w : wet_)
        if (w.current() > 0.0f || w.target() > 0.0f) return true;
    return false;
}

HoldEffects::Stereo HoldEffects::historyAt(double frame) const noexcept
{
    const auto n = static_cast<int64_t>(histL_.size());
    const double whole = std::floor(frame);
    const float frac = static_cast<float>(frame - whole);
    const auto a = static_cast<int64_t>(whole);
    const auto i0 = static_cast<size_t>(((a % n) + n) % n);
    const auto i1 = static_cast<size_t>((((a + 1) % n) + n) % n);
    return {histL_[i0] + frac * (histL_[i1] - histL_[i0]), histR_[i0] + frac * (histR_[i1] - histR_[i0])};
}

void HoldEffects::start(int effect, double framesPerBeat, double stutterBeats) noexcept
{
    const int64_t now = written_;  // the first frame of this block is the first one affected
    switch (effect) {
    case 0: {  // Stutter: copy the slice before the press (the history keeps moving under it)
        const auto maxSlice = static_cast<int64_t>(sliceL_.size());
        sliceLength_ = std::clamp<int64_t>(static_cast<int64_t>(std::llround(stutterBeats * framesPerBeat)), 16, maxSlice);
        const int64_t from = now - sliceLength_;
        const auto n = static_cast<int64_t>(histL_.size());
        for (int64_t k = 0; k < sliceLength_; ++k) {
            const auto i = static_cast<size_t>((((from + k) % n) + n) % n);
            sliceL_[static_cast<size_t>(k)] = histL_[i];
            sliceR_[static_cast<size_t>(k)] = histR_[i];
        }
        sliceAge_ = 0;
        break;
    }
    case 1:  // Filter
        filterAge_ = 0.0;
        ic1_ = {};
        ic2_ = {};
        break;
    case 2:  // Tape stop: start reading at the press
        tapeRead_ = static_cast<double>(now);
        tapeAge_ = 0.0;
        break;
    default: break;
    }
}

HoldEffects::Stereo HoldEffects::stutter() noexcept
{
    const int64_t k = sliceAge_ % sliceLength_;
    ++sliceAge_;
    // A short fade in and out at every repeat, so the loop point never clicks.
    const double fade = std::max(1.0, std::min(kSliceFadeSeconds * rate_, static_cast<double>(sliceLength_) / 4.0));
    const double edge = std::min(static_cast<double>(k) + 1.0, static_cast<double>(sliceLength_ - k));
    const auto g = static_cast<float>(std::min(1.0, edge / fade));
    return {sliceL_[static_cast<size_t>(k)] * g, sliceR_[static_cast<size_t>(k)] * g};
}

HoldEffects::Stereo HoldEffects::filter(Stereo in, double framesPerBeat) noexcept
{
    const double t = std::min(1.0, filterAge_ / std::max(1.0, kFilterBeats * framesPerBeat));
    filterAge_ += 1.0;
    const double hz = std::min(kFilterTopHz * std::pow(kFilterBottomHz / kFilterTopHz, t), 0.45 * rate_);
    const double g = std::tan(std::numbers::pi * hz / rate_);
    constexpr double k = std::numbers::sqrt2;  // Butterworth: no resonant bump
    const double a1 = 1.0 / (1.0 + g * (g + k));
    const double a2 = g * a1;
    const double a3 = g * a2;
    auto run = [&](double v0, size_t ch) {
        const double v3 = v0 - ic2_[ch];
        const double v1 = a1 * ic1_[ch] + a2 * v3;
        const double v2 = ic2_[ch] + a2 * ic1_[ch] + a3 * v3;
        ic1_[ch] = 2.0 * v1 - ic1_[ch];
        ic2_[ch] = 2.0 * v2 - ic2_[ch];
        return static_cast<float>(v2);
    };
    return {run(in.l, 0), run(in.r, 1)};
}

HoldEffects::Stereo HoldEffects::tapeStop(double framesPerBeat) noexcept
{
    const double length = std::max(1.0, kTapeStopBeats * framesPerBeat);
    const double speed = std::max(0.0, 1.0 - tapeAge_ / length);
    tapeAge_ += 1.0;
    const Stereo s = historyAt(tapeRead_);
    tapeRead_ += speed;  // never passes the newest frame: speed <= 1
    const auto g = static_cast<float>(std::sqrt(speed));  // the sound dies away as it stops
    return {s.l * g, s.r * g};
}

void HoldEffects::process(float* left, float* right, int frames, Effect held, double framesPerBeat,
                          double stutterBeats) noexcept
{
    if (histL_.empty()) return;
    const int want = held == Effect::None ? -1 : static_cast<int>(held) - 1;
    if (want != held_) {
        if (want >= 0) start(want, framesPerBeat, stutterBeats);
        held_ = want;
    }
    for (int e = 0; e < kEffects; ++e) wet_[static_cast<size_t>(e)].setTarget(e == held_ ? 1.0f : 0.0f);

    const auto n = static_cast<int64_t>(histL_.size());
    for (int f = 0; f < frames; ++f) {
        const Stereo dry{left[f], right[f]};
        const auto at = static_cast<size_t>(written_ % n);
        histL_[at] = dry.l;
        histR_[at] = dry.r;
        ++written_;

        Stereo out = dry;
        for (int e = 0; e < kEffects; ++e) {
            auto& wet = wet_[static_cast<size_t>(e)];
            if (wet.current() == 0.0f && wet.target() == 0.0f) continue;  // off: costs nothing
            const float w = wet.next();
            Stereo fx;
            switch (e) {
            case 0: fx = stutter(); break;
            case 1: fx = filter(dry, framesPerBeat); break;
            default: fx = tapeStop(framesPerBeat); break;
            }
            out.l += w * (fx.l - dry.l);
            out.r += w * (fx.r - dry.r);
        }
        left[f] = out.l;
        right[f] = out.r;
    }
}

}  // namespace sinter::dsp
