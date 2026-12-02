#include "ui/visual_state.h"

#include <algorithm>
#include <cmath>

namespace sinter::ui {

float beatPulse(double phase) noexcept
{
    const double p = std::clamp(phase, 0.0, 1.0);
    return static_cast<float>(std::exp(-7.0 * p) * (1.0 - p));  // ~0.13 a quarter beat later, 0 at the next
}

float levelToUnit(float peak) noexcept
{
    if (!(peak > 0.0f)) return 0.0f;
    const float db = 20.0f * std::log10(peak);
    return std::clamp((db + 48.0f) / 48.0f, 0.0f, 1.0f);
}

void VisualState::update(const VisualInput& in, float dt, float time) noexcept
{
    VisualParams& p = params_;
    p.time = time;
    p.playing = in.playing ? 1.0f : 0.0f;

    if (in.playing) {
        const double whole = std::floor(in.beat);
        const double phase = in.beat - whole;
        const int bar = in.beatsPerBar > 0 ? in.beatsPerBar : 4;
        const auto index = static_cast<long long>(whole);
        const bool beatOne = ((index % bar) + bar) % bar == 0;
        p.beatPhase = static_cast<float>(phase);
        p.beatPulse = beatPulse(phase);
        p.barPulse = beatOne && in.beat >= 0.0 ? p.beatPulse : 0.0f;  // count-in bar: beats only
    } else {
        p.beatPhase = 0.0f;
        p.beatPulse = 0.0f;
        p.barPulse = 0.0f;
    }

    // Bands: the used slots, spread evenly across the window in slot order.
    int count = 0;
    for (const bool u : in.used) count += u ? 1 : 0;
    p.bandCount = static_cast<float>(count);
    const float fall = kReleasePerSecond * std::max(dt, 0.0f);
    int at = 0;
    for (int s = 0; s < kVisualSlots; ++s) {
        const auto i = static_cast<size_t>(s);
        const float target = in.playing && in.used[i] ? levelToUnit(in.levels[i]) : 0.0f;
        shown_[i] = std::max(target, shown_[i] - fall);
        auto& band = p.bands[i];
        if (!in.used[i]) {
            band = {0.0f, 0.0f, shown_[i], 0.0f};
            continue;
        }
        const float slotWidth = 1.0f / static_cast<float>(count);
        band = {(static_cast<float>(at) + 0.5f) * slotWidth, 0.35f * slotWidth, shown_[i], 1.0f};
        p.colours[i] = {in.colours[i][0], in.colours[i][1], in.colours[i][2], 0.0f};
        ++at;
    }
}

}  // namespace sinter::ui
