#include "library/fit_part.h"

#include "analysis/beat_tracker.h"

namespace sinter::library {

namespace {

double songBpm(const SongEntry& song) { return song.beats ? analysis::medianBpm(song.beats->beats) : 0.0; }

// The stem over the whole song.
analysis::FitPart wholeSong(const SongEntry& song, int stem)
{
    analysis::FitPart p;
    p.bpm = songBpm(song);
    if (song.key) {
        p.songKey = p.key = song.key->key;
        p.songKeyConfidence = p.keyConfidence = song.key->confidence;
    }
    if (stem >= 0 && stem < static_cast<int>(song.stems.size())) {
        const StemRecord& r = song.stems[static_cast<size_t>(stem)];
        p.pitched = r.type != "drums";
        if (r.features) {
            p.features = analysis::summarize(*r.features, 0.0, song.durationSeconds, r.gain);
            p.songEnergyDb = p.features.energyDb;
        }
    }
    return p;
}

// `whole` narrowed to one section: its features and, if sure enough, its key.
analysis::FitPart inSection(analysis::FitPart p, const SongEntry& song, int stem, const SongSection& s)
{
    if (s.key && s.keyConfidence >= analysis::kKeyConfidenceFloor) {
        p.key = s.key;
        p.keyConfidence = s.keyConfidence;
    }
    if (stem >= 0 && stem < static_cast<int>(song.stems.size())) {
        const StemRecord& r = song.stems[static_cast<size_t>(stem)];
        if (r.features) p.features = analysis::summarize(*r.features, s.start, s.end, r.gain);
    }
    return p;
}

}  // namespace

analysis::FitPart fitPart(const SongEntry& song, int stem, int section)
{
    analysis::FitPart whole = wholeSong(song, stem);
    if (section < 0 || section >= static_cast<int>(song.sections.size())) return whole;
    return inSection(std::move(whole), song, stem, song.sections[static_cast<size_t>(section)]);
}

std::vector<analysis::FitPart> fitParts(const SongEntry& song, int stem)
{
    std::vector<analysis::FitPart> parts{wholeSong(song, stem)};
    for (const auto& s : song.sections) parts.push_back(inSection(parts.front(), song, stem, s));
    return parts;
}

analysis::FitMaster fitMaster(const SongEntry& song)
{
    analysis::FitMaster m;
    m.bpm = songBpm(song);
    if (song.key) {
        m.key = song.key->key;
        m.keyConfidence = song.key->confidence;
    }
    return m;
}

}  // namespace sinter::library
