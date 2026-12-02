#pragma once

// The song list: which songs match a search, in which order, and under which headings. Pure; used
// by every screen that lists songs.

#include "library/library.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sinter::library {

enum class SongSort { Newest, Name, Tempo, Key };

struct ListedSong {
    std::string title;
    std::int64_t addedAt = 0;  // seconds since 1970; 0: not known
    double bpm = 0.0;          // 0: not found
    int key = -1;              // -1: not found
    bool working = false;      // being imported, or failed: shown first
};

struct SongGroup {
    std::string title;          // "" (by name): no heading
    std::vector<size_t> songs;  // indices into the list, in order
};

ListedSong listed(const SongEntry& song);

// Part of the name, the key ("a minor") or the tempo ("120"); several words must all fit.
bool matches(const ListedSong& song, std::string_view search);

// The groups with at least one match. `now`: seconds since 1970. Tempo: by tens. Key: around the
// circle of fifths, each major key with its relative minor, so neighbours mix well.
std::vector<SongGroup> groupSongs(std::span<const ListedSong> songs, SongSort sort, std::string_view search, std::int64_t now);

std::string addedText(std::int64_t addedAt, std::int64_t now);  // "Today", "3 Dec", "3 Dec 2025"; "" if not known

}  // namespace sinter::library
