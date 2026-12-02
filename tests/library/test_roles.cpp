// Role suggestions from stem features (library/roles.h) and the user's choices on top.

#include "library/overrides.h"
#include "library/roles.h"

#include <doctest/doctest.h>

#include <array>

using namespace sinter;
using namespace sinter::library;

namespace {

constexpr int kFrames = 40;
using Bands = std::array<float, analysis::kFeatureBands>;

// Bands: sub, bass, low mids, mids, upper mids, presence, brilliance, air.
constexpr Bands kDrums{0.2f, 0.3f, 0.1f, 0.1f, 0.1f, 0.1f, 0.2f, 0.1f};
constexpr Bands kBass{0.5f, 0.8f, 0.2f, 0.02f, 0.0f, 0.0f, 0.0f, 0.0f};
constexpr Bands kVoice{0.0f, 0.0f, 0.1f, 0.4f, 0.4f, 0.2f, 0.05f, 0.0f};
constexpr Bands kSynthLead{0.0f, 0.0f, 0.05f, 0.5f, 0.5f, 0.3f, 0.05f, 0.0f};
constexpr Bands kPad{0.3f, 0.3f, 0.2f, 0.05f, 0.05f, 0.05f, 0.2f, 0.3f};  // mostly lows and highs
constexpr Bands kSilent{};

// A stem whose every frame has `bands` times `scale`, the first `activeFrames` of them (the rest silent).
StemRecord stem(const std::string& type, const Bands& bands, float scale = 1.0f, int activeFrames = kFrames)
{
    StemRecord s{type, type + ".flac", 1.0f, "m/1"};
    analysis::FeatureFrames f;
    f.version = analysis::kFeatureVersion;
    for (int i = 0; i < kFrames; ++i)
        for (const float b : bands) f.power.push_back(i < activeFrames ? b * scale : 0.0f);
    s.features = std::move(f);
    return s;
}

std::vector<StemRecord> band(const StemRecord& vocals, const StemRecord& other)
{
    return {vocals, stem("drums", kDrums), stem("bass", kBass), other};
}

}  // namespace

TEST_CASE("roles: names round trip and unknown names are refused")
{
    for (const Role r : kRoles) CHECK(roleFromKey(roleKey(r)) == r);
    CHECK_FALSE(roleFromKey("solo"));
    CHECK(typeRole("drums") == Role::Groove);
    CHECK(typeRole("bass") == Role::LowEnd);
    CHECK(typeRole("vocals") == Role::Lead);
    CHECK(typeRole("other") == Role::Texture);
    CHECK(typeRole("guitar") == Role::Texture);
    CHECK(typeRole("piano") == Role::Texture);
}

TEST_CASE("roles: a song with vocals keeps the roles of its stem types")
{
    const auto stems = band(stem("vocals", kVoice), stem("other", kSynthLead));
    CHECK(suggestRoles(stems) == std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Texture});
}

TEST_CASE("roles: vocals in only a few frames still make a vocal song")
{
    // Vocals in 8 of 40 frames (20%): above the instrumental share.
    const auto stems = band(stem("vocals", kVoice, 1.0f, 8), stem("other", kSynthLead));
    CHECK(suggestRoles(stems)[3] == Role::Texture);
}

TEST_CASE("roles: in an instrumental the melodic stem with the mids leads")
{
    const auto silent = suggestRoles(band(stem("vocals", kSilent), stem("other", kSynthLead)));
    CHECK(silent == std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Lead});

    // Leftover voice far below the mix (about -30 dB) is not vocals.
    const auto bleed = suggestRoles(band(stem("vocals", kVoice, 0.001f), stem("other", kSynthLead)));
    CHECK(bleed[3] == Role::Lead);

    // Vocals in 4 of 40 frames (10%): still an instrumental.
    const auto shortVocal = suggestRoles(band(stem("vocals", kVoice, 1.0f, 4), stem("other", kSynthLead)));
    CHECK(shortVocal[3] == Role::Lead);
}

TEST_CASE("roles: a melodic stem without most of its energy in the mids stays texture")
{
    const auto r = suggestRoles(band(stem("vocals", kSilent), stem("other", kPad)));
    CHECK(r[3] == Role::Texture);
}

TEST_CASE("roles: only the melodic stem with the most mids leads (6 stems)")
{
    auto stems = band(stem("vocals", kSilent), stem("other", kPad));
    stems.push_back(stem("guitar", kSynthLead, 0.3f));
    stems.push_back(stem("piano", kSynthLead, 1.0f));
    CHECK(suggestRoles(stems) ==
          std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Texture, Role::Texture, Role::Lead});
}

TEST_CASE("roles: the file gain counts (a loud file saved quieter is still loud)")
{
    auto stems = band(stem("vocals", kVoice, 1.0f), stem("other", kSynthLead));
    stems[0].gain = 0.01f;  // vocals played 40 dB down: leftover voice, an instrumental
    CHECK(suggestRoles(stems)[3] == Role::Lead);
}

TEST_CASE("roles: unmeasured stems get the roles of their types")
{
    auto stems = band(stem("vocals", kSilent), stem("other", kSynthLead));
    stems[1].features.reset();
    CHECK(suggestRoles(stems) == std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Texture});
    CHECK(suggestRoles(std::vector<StemRecord>{}).empty());
}

TEST_CASE("roles: suggested only when every stem has a suggestion from the current rule")
{
    auto stems = band(stem("vocals", kVoice), stem("other", kPad));
    CHECK_FALSE(rolesSuggested(stems));
    for (auto& s : stems) s.suggestedRole = RoleSuggestion{Role::Texture, kRoleRuleVersion};
    CHECK(rolesSuggested(stems));
    stems[2].suggestedRole->version = "roles-0";
    CHECK_FALSE(rolesSuggested(stems));
}

TEST_CASE("roles: the user's choice wins over the suggestion, by stem type")
{
    auto stems = band(stem("vocals", kVoice), stem("other", kPad));
    stems[3].suggestedRole = RoleSuggestion{Role::Lead, kRoleRuleVersion};  // no suggestion for the rest yet
    Overrides fixes;
    CHECK(applyRoleFixes(stems, fixes) == std::vector<Role>{Role::Lead, Role::Groove, Role::LowEnd, Role::Lead});
    fixes.setRole("other", Role::Groove);
    fixes.setRole("drums", Role::Lead);
    fixes.setRole("drums", Role::Texture);  // replaces
    fixes.setRole("piano", Role::Lead);     // a stem this song does not have: ignored
    CHECK(applyRoleFixes(stems, fixes) == std::vector<Role>{Role::Lead, Role::Texture, Role::LowEnd, Role::Groove});
    CHECK_FALSE(fixes.empty());
    CHECK(fixes.roles == std::vector<RoleFix>{{"drums", Role::Texture}, {"other", Role::Groove}, {"piano", Role::Lead}});  // sorted
    fixes.setRole("drums", std::nullopt);
    CHECK_FALSE(fixes.role("drums"));
    CHECK(fixes.role("other") == Role::Groove);
}
