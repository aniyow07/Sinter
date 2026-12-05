#pragma once

// How a song's stem follows the master song's tempo and key, and loading it as a mixer part.

#include "audio/mixer.h"
#include "dsp/beat_warp.h"
#include "library/library.h"

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sinter::session {

// How a part follows the master song: tempo factor, stretch and key shift.
struct LockPlan {
    double masterBpm = 0.0, partBpm = 0.0;
    double perMaster = 1.0;  // part beats per master beat (0.5 half time, 2 double time)
    double stretch = 1.0;    // > 1: the part plays faster
    int keyShift = 0;        // semitones, without tuning
    double transpose = 0.0;  // semitones, with tuning
};

// Both need beats. The key may follow another song (`keyFrom`, needs a key), and move up or down
// `shift` semitones more (the whole mix in another key).
LockPlan lockPlan(const library::SongEntry& master, const library::SongEntry& part, const library::SongEntry* keyFrom = nullptr,
                  int shift = 0);

struct SlotRequest {  // what the loader needs for one slot
    std::string path;
    float gain = 1.0f;
    std::vector<std::pair<std::string, float>> added;  // more stems (path, gain) summed into this one
    float matchGain = 1.0f;
    library::BeatRecord beats;
    double perMaster = 1.0;
    double transpose = 0.0;
    std::optional<PartSource::SectionLoop> loop;
};
using SlotRequests = std::array<std::optional<SlotRequest>, Mixer::kSlots>;

// The warp a part follows: its cleaned beats, master beat 0 on its first Beat 1.
dsp::BeatWarp partWarp(const library::BeatRecord& beats, double perMaster);

// A song's section as a loop on its part's bar grid; nullopt for the whole song (-1).
std::optional<PartSource::SectionLoop> slotLoop(const library::SongEntry& song, int section, double perMaster);

// The gain that brings a stem to the matched loudness (1 if not measured).
float stemMatchGain(const library::StemRecord& stem);

// Decode a stem, or every slot's stem, locked to the master grid (background thread; throw on failure).
PartSource loadPart(const SlotRequest& request);
Mixer::Setup loadSetup(const SlotRequests& requests, double masterBpm);

}  // namespace sinter::session
