#pragma once

// SectionMemory: the section each pad (a song's stem) played last, so a pad turned off and on
// again plays it again. For this sitting only: not saved with the project.

#include <cstdint>
#include <map>
#include <utility>

namespace sinter::session {

class SectionMemory {
public:
    // `section`: index into the song's sections, -1 for the whole song.
    void remember(std::int64_t song, int stem, int section);
    // -1 (the whole song) for a pad that has not played yet.
    int recall(std::int64_t song, int stem) const;
    void clear() { last_.clear(); }

private:
    std::map<std::pair<std::int64_t, int>, int> last_;  // (song ticket, stem index) -> section
};

}  // namespace sinter::session
