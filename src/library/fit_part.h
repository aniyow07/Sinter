#pragma once

// A library song's part as the fit score sees it (analysis/fit_score.h): tempo and key with the
// manual fixes applied, and the stem's features over the chosen section or the whole song.

#include "analysis/fit_score.h"
#include "library/library.h"

namespace sinter::library {

// `stem`: index into song.stems; `section`: index into song.sections, -1 for the whole song.
analysis::FitPart fitPart(const SongEntry& song, int stem, int section);

// One stem's parts: [0] the whole song, then each section in order (like fitPart with section
// -1, 0, 1, ...), sharing the work that is the same for all of them.
std::vector<analysis::FitPart> fitParts(const SongEntry& song, int stem);

analysis::FitMaster fitMaster(const SongEntry& song);

}  // namespace sinter::library
