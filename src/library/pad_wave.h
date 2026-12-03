#pragma once

// The picture of a part on its pad: how loud it is along the song or section it plays. Made from
// the stored features (analysis/features.h), so no audio is read. UI thread; pure.

#include "library/library.h"

#include <vector>

namespace sinter::library {

struct TimeRange {
    double start = 0.0, end = 0.0;  // seconds of the song
};

// What slot playback goes through: section `section`, or the whole song from its first Beat 1 (-1).
TimeRange playedRange(const SongEntry& song, int section);

// `count` heights from 0 to 1, where 1 is the loudest moment of the stem in the whole song. Empty:
// the stem is not measured yet, or silent.
std::vector<float> padWave(const StemRecord& stem, TimeRange range, int count);

}  // namespace sinter::library
