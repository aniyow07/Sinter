#pragma once

// Key lock: how many semitones to shift a part so it fits the master key.
//
// Keys are classes 0..23: tonic * 2 + (minor ? 1 : 0), tonic 0 = C (as the key detector).
// A part in the other mode is moved to its relative key first (A minor and C major use the same
// notes, so they need no shift). The shift takes the smaller direction: -5..+6 semitones.
// Tuning: a part tuned +30 cents is brought down by 0.30 semitones to the master's tuning.

#include <cmath>

namespace sinter::dsp {

inline int keyShiftSemitones(int partKey, int masterKey)
{
    const int partTonic = partKey / 2, masterTonic = masterKey / 2;
    const bool partMinor = partKey % 2 != 0, masterMinor = masterKey % 2 != 0;
    int tonic = partTonic;
    if (partMinor && !masterMinor) tonic += 3;  // relative major: 3 semitones up
    if (!partMinor && masterMinor) tonic += 9;  // relative minor: 3 semitones down
    int shift = ((masterTonic - tonic) % 12 + 12) % 12;  // 0..11
    if (shift > 6) shift -= 12;                         // -5..6
    return shift;
}

// Key shift plus tuning difference, in semitones.
inline double transposeSemitones(int partKey, double partTuningCents, int masterKey, double masterTuningCents)
{
    return keyShiftSemitones(partKey, masterKey) + (masterTuningCents - partTuningCents) / 100.0;
}

}  // namespace sinter::dsp
