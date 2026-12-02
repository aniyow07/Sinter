#include "library/overrides.h"

#include "library/roles.h"

#include <algorithm>

namespace sinter::library {

std::vector<Role> applyRoleFixes(std::span<const StemRecord> stems, const Overrides& fixes)
{
    std::vector<Role> roles;
    roles.reserve(stems.size());
    for (const auto& stem : stems) {
        if (const auto fixed = fixes.role(stem.type)) roles.push_back(*fixed);
        else if (stem.suggestedRole) roles.push_back(stem.suggestedRole->role);
        else roles.push_back(typeRole(stem.type));
    }
    return roles;
}

BeatRecord applyBeatFixes(const BeatRecord& detected, const Overrides& fixes)
{
    BeatRecord r = detected;
    const auto count = static_cast<std::int32_t>(r.beats.size());
    if (fixes.tempoScale > 0 && count >= 2) {  // x2
        std::vector<double> beats;
        beats.reserve(r.beats.size() * 2);
        for (std::int32_t i = 0; i < count; ++i) {
            beats.push_back(r.beats[static_cast<size_t>(i)]);
            if (i + 1 < count) beats.push_back(0.5 * (r.beats[static_cast<size_t>(i)] + r.beats[static_cast<size_t>(i) + 1]));
        }
        r.beats = std::move(beats);
        for (auto& d : r.downbeats) d *= 2;
    } else if (fixes.tempoScale < 0 && count >= 2) {  // /2
        const std::int32_t parity = r.downbeats.empty() ? 0 : r.downbeats.front() % 2;
        std::vector<double> beats;
        for (std::int32_t i = parity; i < count; i += 2) beats.push_back(r.beats[static_cast<size_t>(i)]);
        std::vector<std::int32_t> downbeats;
        for (const auto d : r.downbeats)
            if (d % 2 == parity) downbeats.push_back((d - parity) / 2);
        r.beats = std::move(beats);
        r.downbeats = std::move(downbeats);
    }
    if (fixes.beatOneShift != 0 && !r.beats.empty()) {
        if (r.downbeats.empty()) r.downbeats.push_back(0);
        const auto size = static_cast<std::int32_t>(r.beats.size());
        std::vector<std::int32_t> moved;
        for (const auto d : r.downbeats) {
            const std::int32_t to = d + fixes.beatOneShift;
            if (to >= 0 && to < size) moved.push_back(to);
        }
        r.downbeats = std::move(moved);
    }
    return r;
}

KeyRecord applyKeyFix(const KeyRecord& detected, const Overrides& fixes)
{
    KeyRecord r = detected;
    if (fixes.key && *fixes.key >= 0 && *fixes.key < 24) {
        r.key = *fixes.key;
        r.confidence = 1.0f;
    }
    return r;
}

SectionsRecord applySectionFixes(const SectionsRecord& detected, const Overrides& fixes, double duration)
{
    if (fixes.sections.empty()) return detected;
    SectionsRecord r;
    r.modelVersion = detected.modelVersion;
    for (size_t i = 0; i < fixes.sections.size(); ++i) {
        SectionRecord s;
        s.start = fixes.sections[i].start;
        s.end = i + 1 < fixes.sections.size() ? fixes.sections[i + 1].start : std::max(duration, s.start);
        s.label = fixes.sections[i].label;
        const double middle = 0.5 * (s.start + s.end);
        for (const auto& d : detected.sections)
            if (d.start <= middle && middle < d.end) {
                s.key = d.key;
                s.keyConfidence = d.keyConfidence;
                break;
            }
        r.sections.push_back(std::move(s));
    }
    return r;
}

std::vector<SectionFix> sectionFixesOnBars(std::span<const int> startBars, std::span<const std::string> labels,
                                           std::span<const double> barStarts)
{
    std::vector<SectionFix> out;
    for (size_t i = 0; i < startBars.size() && i < labels.size(); ++i) {
        double start = 0.0;
        if (i > 0 && !barStarts.empty())
            start = barStarts[static_cast<size_t>(std::clamp(startBars[i], 0, static_cast<int>(barStarts.size()) - 1))];
        out.push_back({start, labels[i]});
    }
    return out;
}

}  // namespace sinter::library
