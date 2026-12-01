#pragma once

// Beat and bar decoder (C++ port of tools/export/beat_decoder.py): Beat This!'s per-frame beat
// and downbeat probabilities -> one consistent list of beats and Beat 1s.
//
//   1. Viterbi over a bar pointer (beat length T in frames, position in the bar), as madmom's
//      DBN downbeat tracker: the tempo may drift slowly but not jump, every bar has the same
//      number of beats. Decoded with 3 and with 4 beats per bar; the better path wins.
//   2. Beats before the first and after the last clear beat are dropped.
//   3. A gap of 8+ beats without a clear beat gets evenly spaced beats (same bar count).
//   4. A hole of about n beat lengths gets its n - 1 beats back (short bars).
//   5. Each beat moves to the activation peak near it, between frames (parabola).
//
// Pure computation, background threads only (allocates; ~0.1-0.5 s for a song).

#include <span>
#include <vector>

namespace sinter::analysis {

struct DecoderConfig {
    double fps = 50.0;
    double minBpm = 55.0;
    double maxBpm = 215.0;
    std::vector<int> meters{3, 4};
    double tempoLambda = 100.0;
    double obsLambda = 16.0;
    double clear = 0.3;      // a beat is clear when its probability reaches this
    int gapBeats = 8;        // a gap: at least this many beats without a clear beat
    int refineFrames = 2;    // peak search range around a decoded beat
};

struct DecodedBeats {
    std::vector<double> beats;      // seconds
    std::vector<double> downbeats;  // seconds, each one of `beats`
    int meter = 4;                  // beats per bar the decoder chose
};

// Step 1 alone: decoded beat frames and whether each is a Beat 1; returns the path's log score.
double viterbiBeats(std::span<const double> beat, std::span<const double> down, int meter,
                    const DecoderConfig& config, std::vector<int>& frames, std::vector<char>& isDown);

// The whole decoder. beat, down: probabilities per frame (same length).
DecodedBeats decodeBeats(std::span<const double> beat, std::span<const double> down, const DecoderConfig& config = {});

// Mix and drum-stem probabilities -> one: the larger per frame (to the shorter length).
std::vector<double> combineActivations(std::span<const double> mix, std::span<const double> drums);

}  // namespace sinter::analysis
