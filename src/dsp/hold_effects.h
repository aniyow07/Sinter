#pragma once

// HoldEffects: performance effects on the master bus that play only while a key is held
// (docs/DESIGN.md, Features 11). Realtime safe after prepare().
//
//   Stutter   repeats the last slice before the press (1/8 or 1/4 beat), each repeat with a
//             short fade at its edges so the loop point never clicks.
//   Filter    low-pass gliding from 20 kHz down to 300 Hz over 2 beats, then held there.
//   TapeStop  the mix slows to a halt over 1 beat (playback rate falls linearly to 0).
//
// The input keeps flowing underneath every effect (the mixer's beat grid never stops), and
// the output is  dry + wet * (effect - dry)  with `wet` ramped over 10 ms. So a press fades
// the effect in, and a release fades straight back to the live mix: whatever was skipped
// while holding is gone, and the music lands exactly where it would have been.
//
// One effect at a time: pressing another fades the first out while the new one fades in.

#include "dsp/linear_ramp.h"

#include <array>
#include <cstdint>
#include <vector>

namespace sinter::dsp {

class HoldEffects {
public:
    enum class Effect : int { None = 0, Stutter, Filter, TapeStop };
    static constexpr int kEffects = 3;              // Stutter, Filter, TapeStop
    static constexpr double kHistorySeconds = 2.0;  // longest slice / tape stop it can serve
    static constexpr double kFadeSeconds = 0.010;   // press and release crossfades
    static constexpr double kSliceFadeSeconds = 0.002;
    static constexpr double kFilterTopHz = 20000.0;
    static constexpr double kFilterBottomHz = 300.0;
    static constexpr double kFilterBeats = 2.0;     // the glide down takes this long
    static constexpr double kTapeStopBeats = 1.0;

    // Allocates the history. Not realtime safe.
    void prepare(double sampleRate);
    void reset() noexcept;  // forget the past (a new playback)

    // Audio thread. `held`: the effect whose key is down now. `framesPerBeat`: master tempo.
    // `stutterBeats`: slice length (1/8 or 1/4 beat). In place, stereo.
    void process(float* left, float* right, int frames, Effect held, double framesPerBeat,
                 double stutterBeats) noexcept;

    bool active() const noexcept;  // an effect is held or still fading out

private:
    struct Stereo {
        float l = 0.0f, r = 0.0f;
    };
    Stereo historyAt(double frame) const noexcept;  // linear interpolation; absolute frame index
    Stereo stutter() noexcept;
    Stereo filter(Stereo in, double framesPerBeat) noexcept;
    Stereo tapeStop(double framesPerBeat) noexcept;
    void start(int effect, double framesPerBeat, double stutterBeats) noexcept;

    double rate_ = 48000.0;
    std::vector<float> histL_, histR_;
    int64_t written_ = 0;  // frames written to the history so far (absolute index of the next one)

    std::array<LinearRamp, kEffects> wet_;
    int held_ = -1;  // index of the held effect, -1 none

    // Stutter: the slice before the press, copied (the history keeps moving under it)
    std::vector<float> sliceL_, sliceR_;
    int64_t sliceLength_ = 1;
    int64_t sliceAge_ = 0;  // frames since the press
    // Filter (TPT state-variable low-pass, Butterworth Q)
    double filterAge_ = 0.0;
    std::array<double, 2> ic1_{}, ic2_{};
    // Tape stop
    double tapeRead_ = 0.0;  // absolute frame being read
    double tapeAge_ = 0.0;   // frames since the press
};

}  // namespace sinter::dsp
