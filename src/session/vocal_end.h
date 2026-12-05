#pragma once

// Where a scene comes in "after the vocal": the first bar line after the playing vocal's last
// word, or the vocal's loop end, whichever comes first.
//
// The vocal is judged by its stored features (analysis/features.h): power in the bands where a
// voice lives, every 0.5 s. A bar line counts when the beat before it is quiet (the last word
// has ended) and the beat after it is quiet (no new line or pickup starts). "Quiet" is relative
// to that vocal's own loud level in its loop, since stems carry bleed and reverb. Breaths inside
// a bar cross no bar line, so they never count.
//
// Pure; allocates. UI/session thread.

#include "analysis/features.h"
#include "dsp/beat_warp.h"

#include <span>

namespace sinter::session {

// A vocal part as it plays now.
struct PlayingVocal {
    const analysis::FeatureFrames* frames = nullptr;  // its stem's features
    const dsp::BeatWarp* warp = nullptr;              // part beats -> song seconds
    double loopStart = 0.0, loopEnd = 0.0;            // the loop it repeats, in part beats
    double partBeat = 0.0;                            // where it is now, in part beats (inside the loop)
    float gain = 1.0f;                                // its fader times its file gain
};

// How far under the vocal's loud level counts as quiet.
inline constexpr double kVocalQuietDb = 18.0;

// The master beat where a scene clicked at `masterBeat` comes in: after the vocal (`chosen`
// when it is one of `vocals`, else the loudest now), or on the next bar line when none is
// heard. `chosen`: an index into `vocals`, or -1.
double sceneLandingBeat(std::span<const PlayingVocal> vocals, int chosen, double masterBeat, int beatsPerBar);

// The landing for one vocal: the first quiet bar line after `masterBeat`, else its loop end.
double afterVocalBeat(const PlayingVocal& vocal, double masterBeat, int beatsPerBar);

// The vocal's power in the voice bands (mean over frames overlapping [start, end) seconds),
// times gain squared. 0 when silent or not measured.
double voicePower(const analysis::FeatureFrames& frames, double start, double end, float gain = 1.0f);

}  // namespace sinter::session
