#pragma once

// Suggestions (docs/DESIGN.md, Features 6): the library's parts ranked by how well they fit a
// mix (analysis/fit_score.h). Every stem of every usable song is scored over the whole song and
// over each of its sections; each stem keeps only its best section, so the list is not one stem
// in five sections. Stems already playing are left out. A part whose bands are already crowded
// ranks lower through the clash score. UI thread; about 20 ms for 200 songs (release).
//
// Roles (library/role.h): a slot can ask for one role. Then the list has two tiers: every part
// whose stem has that role (SongEntry::roles, the user's choice applied) comes first, best fit
// first, then the other parts, best fit first. A part of the wrong role never outranks one of
// the right role, however well it fits; any stem can still be picked from the second tier.

#include "analysis/fit_score.h"
#include "library/library.h"
#include "library/role.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sinter::library {

struct PartRef {
    std::int64_t ticket = 0;  // song
    int stem = 0;             // index into its stems
    int section = -1;         // index into its sections, -1 for the whole song
    bool operator==(const PartRef&) const = default;
};

struct Suggestion {
    PartRef part;
    analysis::FitScore score;
    bool roleMatch = false;  // its stem has the role asked for (false when no role was asked for)
};

// True if the song can play in the mixer: ready, with beats and stems.
bool mixable(const SongEntry& song);

// The stem's role with the user's choice applied (its type's role if roles are not known yet).
Role stemRole(const SongEntry& song, int stem);

// How well a song as a whole goes with another one, by tempo and key (0..1, 1 = best).
double songFit(const SongEntry& song, const SongEntry& master);

// The best `count` parts of `songs` (best first) against `master` and the parts in `mix`.
// `exclude`: stems not to suggest (their section does not matter), e.g. the ones playing.
// `role`: parts of this role first (see above); nullopt ranks by fit alone.
std::vector<Suggestion> suggest(std::span<const SongEntry> songs, const SongEntry& master, std::span<const PartRef> mix,
                                std::span<const PartRef> exclude, int count = 5, std::optional<Role> role = std::nullopt);

}  // namespace sinter::library
