#include "session/shuffle.h"

#include "analysis/beat_tracker.h"
#include "library/fit_part.h"
#include "library/pad_wave.h"
#include "session/pad_grid.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace sinter::session {

namespace {

constexpr int kShortestBars = 4;
constexpr float kLeastPresence = 0.2f;  // mean height of the part's picture (library/pad_wave.h)
constexpr double kSpread = 0.05;        // of the fit: the smaller, the more often the best one comes up
constexpr double kLately = 0.15;        // taken off the fit of a song this kind of stem came from lately
constexpr double kSameSong = 0.20;      // ... and of a song another row plays: a mashup, not the song
constexpr double kSlowest = 88.0, kFastest = 145.0;  // tempos to follow

int stemIndex(const library::SongEntry& song, std::string_view stem)  // -1: it has no such stem
{
    const auto it = std::find_if(song.stems.begin(), song.stems.end(), [&](const auto& s) { return s.type == stem; });
    return it == song.stems.end() ? -1 : static_cast<int>(it - song.stems.begin());
}

bool worthHearing(const library::SongEntry& song, int stem, int section)
{
    const auto& s = song.sections[static_cast<size_t>(section)];
    if (s.label == "silence" || s.endBar - s.startBar < kShortestBars) return false;
    const auto wave = library::padWave(song.stems[static_cast<size_t>(stem)], {s.start, s.end}, 32);
    if (wave.empty()) return false;
    return std::accumulate(wave.begin(), wave.end(), 0.0f) / static_cast<float>(wave.size()) >= kLeastPresence;
}

}  // namespace

std::vector<Fitting> fittingParts(Songs songs, std::string_view stem, const library::SongEntry& lead, std::span<const analysis::FitPart> mix)
{
    std::vector<Fitting> found;
    const auto target = library::fitMaster(lead);
    for (const auto* song : songs) {
        const int index = stemIndex(*song, stem);
        if (index < 0) continue;
        const auto options = library::fitParts(*song, index);  // [0] the whole song, then its sections
        const auto add = [&](int section) {
            found.push_back({{song->ticket, index, section}, analysis::fitScore(options[static_cast<size_t>(section + 1)], target, mix).total});
        };
        const size_t before = found.size();
        for (int s = 0; s < std::ssize(song->sections); ++s)
            if (worthHearing(*song, index, s)) add(s);
        if (found.size() == before) add(-1);
    }
    return found;
}

bool Shuffle::usedLately(std::int64_t ticket, std::string_view stem, size_t songs) const
{
    // Of few songs only the last ones count, or none would be left.
    size_t left = std::min<size_t>(6, songs / 3);
    for (const auto& u : used_) {
        if (left == 0) return false;
        if (u.stem != stem) continue;
        if (u.ticket == ticket) return true;
        --left;
    }
    return false;
}

void Shuffle::remember(std::int64_t ticket, std::string_view stem)
{
    used_.push_front({ticket, std::string(stem)});
    if (used_.size() > 64) used_.pop_back();
}

size_t Shuffle::draw(std::span<const double> weights)
{
    double at = std::accumulate(weights.begin(), weights.end(), 0.0) * (static_cast<double>(random_()) / 4294967296.0);
    for (size_t i = 0; i < weights.size(); ++i) {
        at -= weights[i];
        if (at < 0.0) return i;
    }
    return weights.size() - 1;
}

std::vector<std::optional<library::PartRef>> Shuffle::pick(Songs songs, const library::SongEntry& lead, std::span<const Row> rows)
{
    std::vector<std::optional<library::PartRef>> picked(rows.size());
    std::vector<analysis::FitPart> mix;
    std::vector<std::int64_t> playing;  // the songs of `mix`
    const auto take = [&](const library::PartRef& part) {
        const auto song = std::find_if(songs.begin(), songs.end(), [&](const auto* s) { return s->ticket == part.ticket; });
        if (song == songs.end()) return;
        mix.push_back(library::fitPart(**song, part.stem, part.section));
        playing.push_back(part.ticket);
    };
    for (const auto& row : rows)
        if (row.locked && row.now) take(*row.now);

    for (size_t r = 0; r < rows.size(); ++r) {
        const auto& row = rows[r];
        if (row.locked) continue;
        auto options = fittingParts(songs, row.stem, lead, mix);
        // A pad plays once: not a song that another row of this kind has now or gets.
        for (size_t other = 0; other < rows.size(); ++other) {
            if (other == r || rows[other].stem != row.stem) continue;
            for (const auto& part : {rows[other].now, picked[other]})
                if (part) std::erase_if(options, [&](const Fitting& f) { return f.part.ticket == part->ticket; });
        }
        // Something else than now: another song, or at least another section.
        if (row.now) {
            const auto same = [&](const Fitting& f) { return f.part.ticket == row.now->ticket; };
            if (std::all_of(options.begin(), options.end(), same)) std::erase_if(options, [&](const Fitting& f) { return f.part == *row.now; });
            else std::erase_if(options, same);
        }
        if (options.empty()) continue;
        double best = -10.0;
        for (auto& f : options) {
            if (usedLately(f.part.ticket, row.stem, songs.size())) f.fit -= kLately;
            f.fit -= kSameSong * static_cast<double>(std::count(playing.begin(), playing.end(), f.part.ticket));
            best = std::max(best, f.fit);
        }
        std::vector<double> weights;
        for (const auto& f : options) weights.push_back(std::exp((f.fit - best) / kSpread));
        picked[r] = options[draw(weights)].part;
        take(*picked[r]);
        remember(picked[r]->ticket, row.stem);
    }
    return picked;
}

const library::SongEntry* Shuffle::pickLead(Songs songs)
{
    if (songs.empty()) return nullptr;
    std::vector<double> weights;
    for (const auto* song : songs) {
        const double bpm = analysis::medianBpm(song->beats->beats);
        weights.push_back((bpm >= kSlowest && bpm <= kFastest ? 1.0 : 0.05) * (usedLately(song->ticket, "", songs.size()) ? 0.05 : 1.0));
    }
    const auto* lead = songs[draw(weights)];
    remember(lead->ticket, "");
    return lead;
}

Shuffle::Outcome Shuffle::deal(MixSession& mix, const Columns& locked)
{
    if (mix.loading()) return Outcome::Loading;
    const auto songs = mix.songs();
    if (songs.empty()) return Outcome::NoSongs;

    std::vector<Row> rows;
    std::vector<int> slots;  // of each row; -1: none yet
    std::vector<std::string_view> empty;
    for (const std::string_view column : padColumns(mix)) {
        const bool stays = locked.contains(column);
        const size_t before = rows.size();
        for (int s = 0; s < Mixer::kSlots; ++s) {
            const auto& slot = mix.slot(s);
            const auto* song = slot.used && !mix.leaving(s) ? mix.song(slot.ticket) : nullptr;
            if (!song || song->stems[static_cast<size_t>(slot.stem)].type != column) continue;
            rows.push_back({column, library::PartRef{slot.ticket, slot.stem, slot.section}, stays});
            slots.push_back(s);
        }
        if (rows.size() == before && !stays) empty.push_back(column);
    }
    for (const auto column : empty) {
        rows.push_back({column, std::nullopt, false});
        slots.push_back(-1);
    }
    if (std::all_of(rows.begin(), rows.end(), [](const Row& r) { return r.locked; })) return Outcome::AllLocked;

    const auto* lead = mix.lead();
    if (!lead) lead = pickLead(songs);
    const auto picked = pick(songs, *lead, rows);
    if (std::none_of(picked.begin(), picked.end(), [](const auto& p) { return p.has_value(); })) return Outcome::NothingElse;

    if (!mix.changeTogether()) return Outcome::Loading;
    if (!mix.master()) mix.setMaster(lead->ticket);
    for (size_t r = 0; r < rows.size(); ++r) {
        const auto* song = picked[r] ? mix.song(picked[r]->ticket) : nullptr;
        if (!song) continue;
        int s = slots[r];
        if (s < 0) {
            s = freeSlot(mix, library::stemRole(*song, picked[r]->stem));
            if (s < 0) continue;  // all are taken
            mix.setMute(s, false);
            mix.setGain(s, 1.0f);
        }
        mix.addGuest(*song);
        mix.setPart(s, *picked[r]);
    }
    mix.dropIdleGuests();
    return Outcome::Done;
}

}  // namespace sinter::session
