#include "ui/now_playing.h"

#include "analysis/beat_tracker.h"
#include "analysis/key_detector.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace sinter::ui {

int beatLight(double beat, int lights)
{
    const auto whole = static_cast<long long>(std::floor(beat));
    return static_cast<int>(((whole % lights) + lights) % lights);
}

Hardware::Playing nowPlaying(const session::MixSession& mix, const Heard& heard)
{
    Hardware::Playing now;
    now.lights = std::clamp(heard.beatsPerBar, 1, Hardware::kMostLights);
    if (heard.playing) now.lit = beatLight(heard.beat, now.lights);
    if (const auto* lead = mix.master()) {
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f BPM", analysis::medianBpm(lead->beats->beats));
        now.tempo = text;
        if (const auto key = mix.mixKey()) {
            now.key = analysis::keyName(*key);
            if (mix.keyShift() != 0) now.key += (mix.keyShift() > 0 ? " +" : " ") + std::to_string(mix.keyShift());
        }
    }
    return now;
}

}  // namespace sinter::ui
