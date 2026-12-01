#include "library/fit_part.h"

#include "analysis/beat_tracker.h"

namespace sinter::library {

namespace {

double songBpm(const SongEntry& song) { return song.beats ? analysis::medianBpm(song.beats->beats) : 0.0; }

}  // namespace

analysis::FitPart fitPart(const SongEntry& song, int stem, int section)
{
    analysis::FitPart p;
    p.bpm = songBpm(song);
    if (song.key) {
        p.songKey = p.key = song.key->key;
        p.songKeyConfidence = p.keyConfidence = song.key->confidence;
    }
    double start = 0.0, end = song.durationSeconds;
    if (section >= 0 && section < static_cast<int>(song.sections.size())) {
        const SongSection& s = song.sections[static_cast<size_t>(section)];
        start = s.start;
        end = s.end;
        if (s.key && s.keyConfidence >= analysis::kKeyConfidenceFloor) {
            p.key = s.key;
            p.keyConfidence = s.keyConfidence;
        }
    }
    if (stem >= 0 && stem < static_cast<int>(song.stems.size())) {
        const StemRecord& r = song.stems[static_cast<size_t>(stem)];
        p.pitched = r.type != "drums";
        if (r.features) {
            p.features = analysis::summarize(*r.features, start, end, r.gain);
            p.songEnergyDb = analysis::summarize(*r.features, 0.0, song.durationSeconds, r.gain).energyDb;
        }
    }
    return p;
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
