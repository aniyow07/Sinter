#pragma once

// LibraryMap: the "Map" window. One dot per ready song, placed by tempo and key and coloured by
// energy (ui/map_layout.h). Clicking a dot grabs one of its stems (whole song or a section);
// the other songs then light up by how well their best part fits it (analysis/fit_score.h,
// the grabbed song as master). UI thread only.

#include "analysis/fit_score.h"
#include "library/library.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace sinter::ui {

class LibraryMap {
public:
    void draw(const library::Library& library);

private:
    struct SongDot {
        double energyDb = analysis::FeatureSummary::kSilentEnergyDb;  // all stems together, whole song
        // When a stem is grabbed: this song's best part against it.
        double bestFit = -1.0;
        int bestStem = -1;
        int bestSection = -1;  // -1: whole song
        analysis::FitScore bestScore;
    };

    void rebuild(const library::Library& library);
    // A cheap fingerprint of what the dots depend on; the cache is rebuilt when it changes.
    std::string signature(const library::Library& library) const;
    void drawGrabbed(const library::Library& library);

    std::int64_t grabbed_ = 0;  // song ticket (0 = none)
    int grabbedStem_ = 0;
    int grabbedSection_ = -1;
    std::unordered_map<std::int64_t, SongDot> dots_;  // by song ticket
    std::string builtFor_;
};

}  // namespace sinter::ui
