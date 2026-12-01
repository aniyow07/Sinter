#pragma once

// Manual fixes for what the analysis got wrong (docs/DESIGN.md, manual fixes): Beat 1 moved by
// whole beats, tempo doubled or halved, a different key. Stored apart from the detected beats
// and key (user_overrides table), and applied on top whenever a song is read, so a
// re-analysis keeps them.

#include "library/library_db.h"

namespace sinter::library {

// Beats with the fixes applied, in this order:
//   tempoScale +1 (x2): a beat added halfway between every two beats; Beat 1s keep their place
//   tempoScale -1 (/2): every other beat kept, counting from the first Beat 1
//   beatOneShift n:     every Beat 1 moved n beats later (earlier if negative)
BeatRecord applyBeatFixes(const BeatRecord& detected, const Overrides& fixes);

// The key with the fix applied: the chosen key with full confidence (tuning stays as measured).
KeyRecord applyKeyFix(const KeyRecord& detected, const Overrides& fixes);

}  // namespace sinter::library
