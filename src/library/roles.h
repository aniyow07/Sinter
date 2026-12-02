#pragma once

// Role suggestions (docs/DESIGN.md, Features 4): which job each stem of a song does in a mix.
//
//   drums  -> groove       bass -> low end       vocals -> lead
//   other, guitar, piano (melodic stems) -> texture, except in a song whose vocals are mostly
//   silent: there the melodic stem that carries the most of the song's mids (400 Hz - 6 kHz),
//   if at least half of its own energy is there, is the lead (the synth or guitar melody of an
//   instrumental).
//
// Only the stems' stored features are used (no audio), and nothing is tuned to particular songs.
// The user's reassignments (Overrides::roles) win over these; see applyRoleFixes in overrides.h.

#include "library/library_db.h"
#include "library/role.h"

#include <span>
#include <string_view>
#include <vector>

namespace sinter::library {

// Stored suggestions made by another version of the rule above are suggested again.
inline constexpr const char* kRoleRuleVersion = "roles-1 (type, instrumental lead by mids)";

// A frame counts as having vocals when the vocal stem is no more than this far below the whole
// mix (all stems summed) in that frame.
inline constexpr double kVocalPresenceDb = -20.0;
// A song is instrumental when vocals are present in less than this share of its audible frames.
inline constexpr double kInstrumentalVocalShare = 0.15;
// A melodic stem can lead an instrumental only with at least this share of its energy in the mids.
inline constexpr double kLeadMidShare = 0.5;

// The role a stem type gets on its own (melodic and unknown types: texture).
Role typeRole(std::string_view stemType);

// One suggested role per stem of a song (same order). Stems without features get their type's
// role, and so do all melodic stems when any stem lacks features.
std::vector<Role> suggestRoles(std::span<const StemRecord> stems);

// True if every stem has a suggestion from the current rule.
bool rolesSuggested(std::span<const StemRecord> stems);

}  // namespace sinter::library
