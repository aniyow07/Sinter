#include "library/suggestions.h"

#include "library/fit_part.h"
#include "library/roles.h"

#include <algorithm>

namespace sinter::library {

bool mixable(const SongEntry& song)
{
    return song.state == SongEntry::State::Ready && song.beats && song.beats->beats.size() >= 2 && !song.stems.empty();
}

Role stemRole(const SongEntry& song, int stem)
{
    const auto i = static_cast<size_t>(stem);
    if (i < song.roles.size()) return song.roles[i];
    return i < song.stems.size() ? typeRole(song.stems[i].type) : Role::Texture;
}

double songFit(const SongEntry& song, const SongEntry& master)
{
    analysis::FitPart part = fitPart(song, 0, -1);
    part.pitched = true;  // the key counts, whatever its first stem is
    const auto score = analysis::fitScore(part, fitMaster(master), {});
    return 0.5 * (score.tempo + score.key);
}

std::vector<Suggestion> suggest(std::span<const SongEntry> songs, const SongEntry& master, std::span<const PartRef> mix,
                                std::span<const PartRef> exclude, int count, std::optional<Role> role)
{
    std::vector<analysis::FitPart> mixParts;
    for (const auto& ref : mix)
        for (const auto& song : songs)
            if (song.ticket == ref.ticket && mixable(song)) mixParts.push_back(fitPart(song, ref.stem, ref.section));
    const analysis::FitMaster target = fitMaster(master);

    std::vector<Suggestion> all;
    for (const auto& song : songs) {
        if (!mixable(song)) continue;
        for (int stem = 0; stem < static_cast<int>(song.stems.size()); ++stem) {
            const bool excluded = std::any_of(exclude.begin(), exclude.end(), [&](const PartRef& r) {
                return r.ticket == song.ticket && r.stem == stem;
            });
            if (excluded) continue;
            // Its best section (index 0 is the whole song).
            const auto parts = fitParts(song, stem);
            Suggestion best;
            best.score.total = -1.0;
            for (size_t i = 0; i < parts.size(); ++i) {
                const auto score = analysis::fitScore(parts[i], target, mixParts);
                if (score.total > best.score.total) best = {{song.ticket, stem, static_cast<int>(i) - 1}, score};
            }
            best.roleMatch = role && stemRole(song, stem) == *role;
            all.push_back(best);
        }
    }
    const auto keep = std::min(all.size(), static_cast<size_t>(std::max(count, 0)));
    std::partial_sort(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(keep), all.end(),
                      [](const Suggestion& a, const Suggestion& b) {
                          if (a.roleMatch != b.roleMatch) return a.roleMatch;  // the role asked for first
                          return a.score.total > b.score.total;
                      });
    all.resize(keep);
    return all;
}

}  // namespace sinter::library
