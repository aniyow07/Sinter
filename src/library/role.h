#pragma once

// A stem's role: the job it does in a mix (docs/DESIGN.md, Features 4, flexible slots). Slots
// are grouped by role, so a "lead" slot can take a vocal from one song or a synth melody from
// another. The stem type (vocals, drums, ...) never changes; the role is a tag on top of it.
// Suggested by library/roles.h, reassignable by the user (Overrides::roles).

#include <array>
#include <optional>
#include <string_view>

namespace sinter::library {

enum class Role { Groove, LowEnd, Lead, Texture };

inline constexpr std::array<Role, 4> kRoles = {Role::Groove, Role::LowEnd, Role::Lead, Role::Texture};

// Stable names, stored in the database: never change one.
constexpr std::string_view roleKey(Role r)
{
    switch (r) {
    case Role::Groove: return "groove";
    case Role::LowEnd: return "low_end";
    case Role::Lead: return "lead";
    case Role::Texture: return "texture";
    }
    return "texture";
}

// For the UI.
constexpr const char* roleLabel(Role r)
{
    switch (r) {
    case Role::Groove: return "Groove";
    case Role::LowEnd: return "Low end";
    case Role::Lead: return "Lead";
    case Role::Texture: return "Texture";
    }
    return "Texture";
}

// The role stored under `key`; nullopt for an unknown name.
constexpr std::optional<Role> roleFromKey(std::string_view key)
{
    for (const Role r : kRoles)
        if (roleKey(r) == key) return r;
    return std::nullopt;
}

}  // namespace sinter::library
