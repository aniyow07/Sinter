#include "library/roles.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace sinter::library {

namespace {

constexpr int kFirstMidBand = 3;  // 400 Hz (analysis::kFeatureBandStarts)
constexpr int kLastMidBand = 5;   // up to 6 kHz
// Mix frames quieter than this (-80 dB) are silence and do not count.
constexpr double kAudibleFramePower = 1e-8;

bool melodic(std::string_view type)
{
    return type != "drums" && type != "bass" && type != "vocals";
}

// Power of `stem` in band `b` of frame `f`, as played (the file gain applied).
double power(const StemRecord& stem, int f, int b)
{
    const double g = static_cast<double>(stem.gain);
    return static_cast<double>(stem.features->power[static_cast<size_t>(f) * analysis::kFeatureBands + static_cast<size_t>(b)]) * g * g;
}

double framePower(const StemRecord& stem, int f)
{
    double sum = 0.0;
    for (int b = 0; b < analysis::kFeatureBands; ++b) sum += power(stem, f, b);
    return sum;
}

// True if the song's vocals are present in less than kInstrumentalVocalShare of its audible frames.
bool instrumental(std::span<const StemRecord> stems, int frames)
{
    const auto vocals = std::find_if(stems.begin(), stems.end(), [](const StemRecord& s) { return s.type == "vocals"; });
    if (vocals == stems.end()) return true;
    const double presence = std::pow(10.0, kVocalPresenceDb / 10.0);
    int audible = 0, voiced = 0;
    for (int f = 0; f < frames; ++f) {
        double mix = 0.0;
        for (const auto& s : stems) mix += framePower(s, f);
        if (mix < kAudibleFramePower) continue;
        ++audible;
        if (framePower(*vocals, f) >= presence * mix) ++voiced;
    }
    return audible > 0 && static_cast<double>(voiced) < kInstrumentalVocalShare * audible;
}

}  // namespace

Role typeRole(std::string_view stemType)
{
    if (stemType == "drums") return Role::Groove;
    if (stemType == "bass") return Role::LowEnd;
    if (stemType == "vocals") return Role::Lead;
    return Role::Texture;
}

std::vector<Role> suggestRoles(std::span<const StemRecord> stems)
{
    std::vector<Role> roles;
    roles.reserve(stems.size());
    for (const auto& s : stems) roles.push_back(typeRole(s.type));

    const bool measured = std::all_of(stems.begin(), stems.end(), [](const StemRecord& s) { return s.features.has_value(); });
    if (!measured || stems.empty()) return roles;
    int frames = std::numeric_limits<int>::max();
    for (const auto& s : stems) frames = std::min(frames, s.features->frames());
    if (frames == 0 || !instrumental(stems, frames)) return roles;

    // The melodic stem with the most energy in the mids leads, if the mids are where it lives.
    int best = -1;
    double bestMids = 0.0;
    for (size_t i = 0; i < stems.size(); ++i) {
        if (!melodic(stems[i].type)) continue;
        double mids = 0.0, total = 0.0;
        for (int f = 0; f < frames; ++f)
            for (int b = 0; b < analysis::kFeatureBands; ++b) {
                const double p = power(stems[i], f, b);
                total += p;
                if (b >= kFirstMidBand && b <= kLastMidBand) mids += p;
            }
        if (total <= 0.0 || mids < kLeadMidShare * total) continue;
        if (mids > bestMids) {
            bestMids = mids;
            best = static_cast<int>(i);
        }
    }
    if (best >= 0) roles[static_cast<size_t>(best)] = Role::Lead;
    return roles;
}

bool rolesSuggested(std::span<const StemRecord> stems)
{
    return std::all_of(stems.begin(), stems.end(), [](const StemRecord& s) {
        return s.suggestedRole && s.suggestedRole->version == kRoleRuleVersion;
    });
}

}  // namespace sinter::library
