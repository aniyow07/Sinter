#pragma once

// RealtimeSource: anything that produces sound on the audio thread (test tone,
// song player, later the mixer). AudioOutput calls prepare() before the device
// starts and render() for every block.

namespace sinter {

class RealtimeSource {
public:
    virtual ~RealtimeSource() = default;

    // Called before audio starts (not on the realtime path): store the rate,
    // reset state. May be called again if the device restarts.
    virtual void prepare(double sampleRate, int maxBlockSize) = 0;

    // Audio thread. ADD this source's sound into `out` (do not overwrite:
    // other sources share the buffer). No allocation, locks or system calls.
    virtual void render(float* const* out, int numChannels, int numFrames) noexcept = 0;
};

} // namespace sinter
