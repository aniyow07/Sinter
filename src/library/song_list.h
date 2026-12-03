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

enum class SongSort { Newest, Name, Tempo, Key, Match };

// How well a song goes with the main one (`songFit`, 0..1): green from kFitsWell, yellow from
// kFitsOkay, red below.
constexpr double kFitsWell = 0.75, kFitsOkay = 0.5;

struct ListedSong {
    std::string title;
    std::int64_t addedAt = 0;  // seconds since 1970; 0: not known
    double bpm = 0.0;          // 0: not found
    int key = -1;              // -1: not found
    bool working = false;      // being imported, or failed: shown first
    double fit = -1.0;         // with the main song, 0..1; -1: not known
    bool main = false;         // it is the main song
};

struct SongGroup {
    std::string title;          // "" (by name): no heading
    std::vector<size_t> songs;  // indices into the list, in order
};

ListedSong listed(const SongEntry& song);

// The same, with how well it fits `lead`, the main song (nullptr: there is none).
ListedSong listed(const SongEntry& song, const SongEntry* lead);

// Part of the name, the key ("a minor") or the tempo ("120"); several words must all fit.
bool matches(const ListedSong& song, std::string_view search);

// The groups with at least one match. `now`: seconds since 1970. Tempo: by tens. Key: around the
// circle of fifths, each major key with its relative minor, so neighbours mix well. Match: the main song, then green, yellow, red, the best
// first in each.
std::vector<SongGroup> groupSongs(std::span<const ListedSong> songs, SongSort sort, std::string_view search, std::int64_t now);

std::string addedText(std::int64_t addedAt, std::int64_t now);  // "Today", "3 Dec", "3 Dec 2025"; "" if not known

}  // namespace sinter::library
