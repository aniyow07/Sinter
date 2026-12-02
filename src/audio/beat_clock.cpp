#include "audio/beat_clock.h"

#include <algorithm>

namespace sinter {

double BeatClock::heardBeat(std::int64_t nowNanos, double extraLatencySeconds) const noexcept
{
    if (!(sampleRate > 0.0)) return startBeat;
    if (!clockValid) return startBeat - static_cast<double>(latencyFrames) * beatsPerFrame
                            - extraLatencySeconds * sampleRate * beatsPerFrame;
    const double elapsed = std::clamp(static_cast<double>(nowNanos - nanos) * 1e-9, 0.0, kMaxExtrapolationSeconds);
    const double frame = static_cast<double>(frames) + elapsed * sampleRate
                         - static_cast<double>(latencyFrames) - extraLatencySeconds * sampleRate;
    return startBeat + frame * beatsPerFrame;
}

}  // namespace sinter
