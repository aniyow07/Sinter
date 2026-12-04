// SectionMemory: a pad turned on again plays the section it played last.

#include "session/section_memory.h"

#include <doctest/doctest.h>

using sinter::session::SectionMemory;

TEST_CASE("section memory: the last section per song and stem, whole song when unknown")
{
    SectionMemory memory;
    CHECK(memory.recall(7, 1) == -1);
    memory.remember(7, 1, 3);
    memory.remember(7, 1, 4);
    memory.remember(7, 2, 0);
    memory.remember(9, 1, 2);
    CHECK(memory.recall(7, 1) == 4);
    CHECK(memory.recall(7, 2) == 0);
    CHECK(memory.recall(9, 1) == 2);
    memory.remember(7, 1, -1);  // back to the whole song
    CHECK(memory.recall(7, 1) == -1);
    memory.remember(0, 1, 5);  // an empty slot is not a song
    CHECK(memory.recall(0, 1) == -1);
    memory.clear();
    CHECK(memory.recall(9, 1) == -1);
}
