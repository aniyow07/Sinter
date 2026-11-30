#pragma once

#include "audio/realtime_source.h"
#include "dsp/linear_ramp.h"

#include <atomic>

namespace sinter {

// A 440 Hz sine test tone. Controls are set from the main thread.
class ToneGenerator final : public RealtimeSource {
public:
    void setOn(bool on) noexcept { on_.store(on, std::memory_order_relaxed); }
    void setVolume(float volume) noexcept;

    void prepare(double sampleRate, int maxBlockSize) override;
    void render(float* const* out, int numChannels, int numFrames) noexcept override;

private:
    std::atomic<bool> on_{false};
    std::atomic<float> volume_{0.2f};

    // Audio thread only.
    double sampleRate_ = 48000.0;
    double phase_ = 0.0;
    dsp::LinearRamp gain_;
};

} // namespace sinter
