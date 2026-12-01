#include "analysis/fit_score.h"

#include "dsp/beat_warp.h"
#include "dsp/key_shift.h"

#include <algorithm>
#include <cmath>

namespace sinter::analysis {

namespace {

// 1 at 0, 0.5 at `half`, falling like a bell curve.
double bell(double x, double half) { return std::pow(0.5, (x / half) * (x / half)); }

constexpr double kNeutral = 0.5;            // a piece that cannot be judged (unknown key or tempo)
constexpr double kStretchHalf = 0.20;       // 20% stretch (the edge of "clean"): 0.5
constexpr double kShiftHalf = 3.0;          // 3 semitones: 0.5
constexpr double kEnergyHalfDb = 6.0;       // 6 dB more or less intense than the mix: 0.5
constexpr double kHarmony[] = {1.0, 0.8, 0.5, 0.25, 0.1, 0.05, 0.0};  // by steps on the circle of fifths

bool known(const std::optional<int>& key, float confidence)
{
    return key && *key >= 0 && *key < 24 && confidence >= kKeyConfidenceFloor;
}

// Major key with the same notes: its tonic 0..11.
int relativeMajorTonic(int key) { return (key / 2 + (key % 2 != 0 ? 3 : 0)) % 12; }

}  // namespace

int fifthsDistance(int keyA, int keyB)
{
    // Position on the circle of fifths: C 0, G 1, D 2, ... (7 semitones per step).
    const int a = relativeMajorTonic(keyA) * 7 % 12, b = relativeMajorTonic(keyB) * 7 % 12;
    const int d = std::abs(a - b);
    return std::min(d, 12 - d);
}

FitScore fitScore(const FitPart& part, const FitMaster& master, std::span<const FitPart> mix, const FitWeights& weights)
{
    FitScore s;

    // Tempo: the stretch the lock will use.
    if (part.bpm > 0.0 && master.bpm > 0.0) {
        s.stretch = dsp::stretchRatio(part.bpm, master.bpm, dsp::halfOrDoubleTime(part.bpm, master.bpm));
        s.tempo = bell(std::abs(s.stretch - 1.0), kStretchHalf);
    } else {
        s.tempo = kNeutral;
    }

    // Key: shift cost times how the shifted part sits against the master key.
    if (known(part.songKey, part.songKeyConfidence) && known(master.key, master.keyConfidence)) {
        s.keyShift = dsp::keyShiftSemitones(*part.songKey, *master.key);
        int played = *part.songKey;
        if (known(part.key, part.keyConfidence)) played = *part.key;
        const int shifted = ((played / 2 + s.keyShift) % 12 + 12) % 12 * 2 + played % 2;
        s.key = bell(s.keyShift, kShiftHalf) * kHarmony[fifthsDistance(shifted, *master.key)];
    } else {
        s.key = kNeutral;
    }

    // Energy: intensity within its own song (dB over the song's average) against the mix's.
    const auto intensity = [](const FitPart& p) { return p.features.energyDb - p.songEnergyDb; };
    const auto audible = [](const FitPart& p) {
        return !p.features.silent() && p.songEnergyDb > FeatureSummary::kSilentEnergyDb;
    };
    double mixIntensity = 0.0;
    int counted = 0;
    for (const auto& other : mix)
        if (audible(other)) {
            mixIntensity += intensity(other);
            ++counted;
        }
    s.energy = counted == 0 ? 1.0 : !audible(part) ? kNeutral : bell(intensity(part) - mixIntensity / counted, kEnergyHalfDb);

    // Clash: the part's band shares against how full each band already is (parts are loudness
    // matched in the mixer, so each counts the same). 0 if it sits where nothing else is.
    std::array<double, kFeatureBands> crowd{};
    for (const auto& other : mix)
        for (int b = 0; b < kFeatureBands; ++b) crowd[static_cast<size_t>(b)] += other.features.balance[static_cast<size_t>(b)];
    double clash = 0.0;
    for (int b = 0; b < kFeatureBands; ++b)
        clash += part.features.balance[static_cast<size_t>(b)] * std::min(1.0, crowd[static_cast<size_t>(b)]);
    s.clash = 1.0 - std::clamp(clash, 0.0, 1.0);

    const double keyWeight = part.pitched ? weights.key : 0.0;
    const double sum = weights.tempo + keyWeight + weights.energy + weights.clash;
    s.total = sum > 0.0 ? (weights.tempo * s.tempo + keyWeight * s.key + weights.energy * s.energy + weights.clash * s.clash) / sum
                        : 0.0;
    return s;
}

}  // namespace sinter::analysis
