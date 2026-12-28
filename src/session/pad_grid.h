#pragma once

// The pads: a row is a song, a column a kind of stem. A lit pad is a slot of the mix that plays
// that stem of that song. Pressing a pad puts it in place of what its column plays (at the next
// bar line while playing), pressing a lit one turns it off. A pad comes back with the section it
// played last.

#include "session/mix_session.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace sinter::session {

enum class PadState { None, Off, Waiting, On };  // None: the song has no such stem

std::span<const char* const> padColumns(const MixSession& mix);  // 4 or 6 stem types
PadState padState(const MixSession& mix, const library::SongEntry& song, std::string_view stem);

// The project's songs that can be played: the rows.
std::vector<const library::SongEntry*> padSongs(const MixSession& mix);

int padSlot(const MixSession& mix, const library::SongEntry& song, std::string_view stem);  // -1: off
int columnSlot(const MixSession& mix, std::string_view stem);  // the first slot that plays such a stem, or -1

// A slot for a new part: an empty one of its role, a new one, or any empty one; -1: all are taken.
// A slot waiting for a missing song is not empty.
int freeSlot(MixSession& mix, library::Role role);

// `add`: next to what the column plays, not in place of it. The first song pressed becomes the
// master if there is none. The slot that plays the pad now; -1 if it was turned off or there is
// no slot left.
int pressPad(MixSession& mix, const library::SongEntry& song, std::string_view stem, bool add);

}  // namespace sinter::session
