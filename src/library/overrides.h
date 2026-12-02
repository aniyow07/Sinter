#pragma once

// Manual fixes for what the analysis got wrong (docs/DESIGN.md, manual fixes): Beat 1 moved by
// whole beats, tempo doubled or halved, a different key, sections edited by hand, a stem given
// another role. Stored apart from what was detected (user_overrides, user_sections, user_roles
// tables), and applied on top whenever a song is read, so a re-analysis keeps them.

#include "library/library_db.h"

#include <span>
#include <vector>

namespace sinter::library {

// Beats with the fixes applied, in this order:
//   tempoScale +1 (x2): a beat added halfway between every two beats; Beat 1s keep their place
//   tempoScale -1 (/2): every other beat kept, counting from the first Beat 1
//   beatOneShift n:     every Beat 1 moved n beats later (earlier if negative)
BeatRecord applyBeatFixes(const BeatRecord& detected, const Overrides& fixes);

// The key with the fix applied: the chosen key with full confidence (tuning stays as measured).
KeyRecord applyKeyFix(const KeyRecord& detected, const Overrides& fixes);

// The hand-edited sections in place of the detected ones (the detected ones if there are none).
// Each runs to the next one's start, the last to `duration`. A hand-edited section takes the
// key of the detected section at its middle.
SectionsRecord applySectionFixes(const SectionsRecord& detected, const Overrides& fixes, double duration);

// Each stem's role (same order as `stems`): the user's choice for its type, else its suggestion
// (library/roles.h), else the role of its type until one is suggested.
std::vector<Role> applyRoleFixes(std::span<const StemRecord> stems, const Overrides& fixes);

// A section list on the bar grid as SectionFixes: section i starts at Beat 1 of bar
// startBars[i] (barStarts: the Beat 1s in seconds), the first one at 0 s.
std::vector<SectionFix> sectionFixesOnBars(std::span<const int> startBars, std::span<const std::string> labels,
                                           std::span<const double> barStarts);

}  // namespace sinter::library
