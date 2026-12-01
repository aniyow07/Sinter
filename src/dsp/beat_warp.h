#pragma once

// BeatWarp: where a part's song is (in seconds) at any position of the master beat grid.
//
// Master beat 0 is the start of a bar. It maps to the part's first Beat 1; from there the
// part's own beats are followed one by one (its tempo map), so a song that speeds up or slows
// down stays locked. Between beats, time is interpolated linearly; before the first and after
// the last beat, the median beat length is used.
//
// Half or double time: `sourceBeatsPerMasterBeat` is 0.5 when a 65 BPM song follows a 130 BPM
// grid (one source beat every two master beats), 2 for the other way round, else 1.
//
// Pure math, no allocation after construction: safe anywhere.

#include <span>
#include <vector>

namespace sinter::dsp {

class BeatWarp {
public:
    BeatWarp() = default;
    // beats: seconds, ascending (at least 2). firstDownbeat: index of the beat that lands on
    // master beat 0.
    BeatWarp(std::span<const double> beats, int firstDownbeat, double sourceBeatsPerMasterBeat = 1.0);

    // Song time (seconds) at a master beat position.
    double sourceTime(double masterBeat) const;
    // The other way round: the master beat position where the song is at `seconds`.
    double masterBeat(double seconds) const;

    double sourceBeatsPerMasterBeat() const { return perMaster_; }
    double medianBeatSeconds() const { return median_; }
    // The part's own tempo (60 / median beat length).
    double bpm() const { return median_ > 0.0 ? 60.0 / median_ : 0.0; }

private:
    std::vector<double> beats_;
    int first_ = 0;
    double perMaster_ = 1.0;
    double median_ = 0.5;
};

// A beat map made safe to lock to. The tracker sometimes skips a beat, adds one, or wanders
// where a song has no steady pulse (a rubato piano intro); following those beats one by one
// makes the stretch speed jump from beat to beat (warbly, off the grid).
//   1. extra beats: a beat closer than 0.6 beat lengths to the previous one is dropped
//   2. skipped beats: a gap of about n beat lengths (n >= 2) gets n - 1 beats spread evenly
//   3. smoothing: each beat moves onto a straight line fitted through its neighbours
//      (+-4 beats), so the tempo changes over about a bar instead of from beat to beat
// The beat length is the median gap. `firstDownbeat` is moved to the beat nearest the old one.
struct CleanedBeats {
    std::vector<double> beats;
    int firstDownbeat = 0;
};
CleanedBeats cleanBeats(std::span<const double> beats, int firstDownbeat);

// 0.5, 1 or 2: whichever makes the part's tempo closest to the master tempo (smallest stretch).
double halfOrDoubleTime(double partBpm, double masterBpm);

// How much the part is stretched: master BPM / (part BPM * sourceBeatsPerMasterBeat). 1 = none.
double stretchRatio(double partBpm, double masterBpm, double sourceBeatsPerMasterBeat);

// How a stretch will sound (docs/DESIGN.md, stretch limits). Nothing is blocked: the UI
// colours parts by this so the user knows what to expect.
//   Clean   - within 20% either way
//   Audible - 20-40%: usually fine for drums and bass, vocals start to sound processed
//   Heavy   - beyond 40%
enum class StretchQuality { Clean, Audible, Heavy };
inline StretchQuality stretchQuality(double ratio)
{
    const double off = ratio > 1.0 ? ratio - 1.0 : 1.0 - ratio;
    return off <= 0.20 ? StretchQuality::Clean : off <= 0.40 ? StretchQuality::Audible : StretchQuality::Heavy;
}

}  // namespace sinter::dsp
