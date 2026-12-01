#pragma once

// Fit score: how well a part (one stem of one song, over a section or the whole song) fits a mix
// locked to a master song (docs/DESIGN.md, Features 3 and 6). Drives the library map and the
// suggestions. Every part is stretched to the master tempo and shifted to the master key anyway,
// so the score is about how well that will sound:
//
//   tempo   how far the part must stretch (half or double time counts as close)
//   key     how far it must shift, and whether the part's own key (its section's key if known)
//           lands on or near the master key on the circle of fifths after the shift;
//           left out for drums
//   energy  how intense the part is within its own song, against the parts already in the mix
//   clash   how much its frequency bands overlap with the parts already in the mix
//
// Each piece is 0..1 (1 = best); the total is their weighted mean. Pure functions, cheap enough
// to score a whole library on the UI thread.

#include "analysis/features.h"

#include <optional>
#include <span>

namespace sinter::analysis {

struct FitPart {
    double bpm = 0.0;                   // its song's tempo (with manual fixes)
    std::optional<int> songKey;         // its song's key (0..23): what the lock shifts by
    float songKeyConfidence = 0.0f;
    std::optional<int> key;             // what it plays: its section's key, or the song's
    float keyConfidence = 0.0f;
    bool pitched = true;                // false for drums: key does not count
    FeatureSummary features;            // this stem over this part's time range
    double songEnergyDb = FeatureSummary::kSilentEnergyDb;  // this stem over its whole song
};

struct FitMaster {
    double bpm = 0.0;
    std::optional<int> key;
    float keyConfidence = 0.0f;
};

// Hand-set.
struct FitWeights {
    double tempo = 0.30;
    double key = 0.30;
    double clash = 0.25;
    double energy = 0.15;
};

struct FitScore {
    double total = 0.0;
    double tempo = 0.0, key = 0.0, energy = 0.0, clash = 0.0;  // each 0..1
    double stretch = 1.0;  // as the lock will stretch it
    int keyShift = 0;      // semitones, as the lock will shift it (0 if a key is unknown)
};

// Keys below this confidence count as unknown (the dev panel shows them with a "?").
inline constexpr float kKeyConfidenceFloor = 0.3f;

// `mix`: the other parts playing (empty: energy and clash score 1).
FitScore fitScore(const FitPart& part, const FitMaster& master, std::span<const FitPart> mix, const FitWeights& weights = {});

// Steps between two keys on the circle of fifths (0..6), each taken as its relative major
// (A minor = C major: 0 steps; G major: 1).
int fifthsDistance(int keyA, int keyB);

}  // namespace sinter::analysis
