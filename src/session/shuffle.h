#pragma once

// Shuffle: new parts that go together, a different set every time. Like a hand of cards from a
// good deck: every part is drawn at random, but the ones that fit the song the mix follows and the
// parts that stay (analysis/fit_score.h) come up far more often. UI thread; a few milliseconds.

#include "analysis/fit_score.h"
#include "library/library.h"
#include "library/suggestions.h"
#include "session/mix_session.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sinter::session {

using Songs = std::span<const library::SongEntry* const>;

struct Fitting {
    library::PartRef part;
    double fit = 0.0;  // 0..1
};

// Every part of this kind worth hearing (a section of some length with the stem in it; of a song
// without such sections the whole song), and how well it fits `lead` and the parts in `mix`.
std::vector<Fitting> fittingParts(Songs songs, std::string_view stem, const library::SongEntry& lead, std::span<const analysis::FitPart> mix);

class Shuffle {
public:
    struct Row {
        std::string_view stem;
        std::optional<library::PartRef> now;
        bool locked = false;  // stays as it is; the others are picked to go with it
    };
    enum class Outcome { Done, NoSongs, AllLocked, NothingElse, Loading };
    using Columns = std::set<std::string, std::less<>>;  // kinds of stem

    explicit Shuffle(std::uint32_t seed) : random_(seed) {}

    // Another part from any song of the library in place of every part of the mix, and one in every
    // empty column. Columns in `locked` stay as they are, empty ones too. Volumes and mutes stay.
    // While playing, all of it is heard together on a bar line.
    Outcome deal(MixSession& mix, const Columns& locked);

    // A part for every row that is not locked; nullopt: locked, or there is no other. Rows of the
    // same kind never get the same song.
    std::vector<std::optional<library::PartRef>> pick(Songs songs, const library::SongEntry& lead, std::span<const Row> rows);
    // A song to follow, for a start from nothing. nullptr: there are none.
    const library::SongEntry* pickLead(Songs songs);

private:
    struct Used {
        std::int64_t ticket = 0;
        std::string stem;  // "": followed
    };
    bool usedLately(std::int64_t ticket, std::string_view stem, size_t songs) const;
    void remember(std::int64_t ticket, std::string_view stem);
    size_t draw(std::span<const double> weights);

    std::mt19937 random_;
    std::deque<Used> used_;  // the last ones first
};

}  // namespace sinter::session
