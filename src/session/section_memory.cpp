#include "session/section_memory.h"

namespace sinter::session {

void SectionMemory::remember(std::int64_t song, int stem, int section)
{
    if (song != 0) last_[{song, stem}] = section;
}

int SectionMemory::recall(std::int64_t song, int stem) const
{
    const auto it = last_.find({song, stem});
    return it == last_.end() ? -1 : it->second;
}

}  // namespace sinter::session
