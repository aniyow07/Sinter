// Fit score: each piece on hand-made parts.

#include "analysis/fit_score.h"

#include <doctest/doctest.h>

#include <vector>

using namespace sinter::analysis;

namespace {

constexpr int kC = 0, kAm = 19, kG = 14, kFsharp = 12;  // key classes: tonic * 2 + minor

// A part with all its energy in one band, `intensity` dB over its song's average.
FitPart part(double bpm, int key, int band, double intensity = 0.0)
{
    FitPart p;
    p.bpm = bpm;
    p.songKey = p.key = key;
    p.songKeyConfidence = p.keyConfidence = 0.9f;
    p.features.energyDb = -20.0 + intensity;
    p.features.balance[static_cast<size_t>(band)] = 1.0f;
    p.songEnergyDb = -20.0;
    return p;
}

const FitMaster master{120.0, kC, 0.9f};

}  // namespace

TEST_CASE("fit: tempo, half and double time count as close")
{
    CHECK(fitScore(part(120.0, kC, 3), master, {}).tempo == doctest::Approx(1.0));
    CHECK(fitScore(part(60.0, kC, 3), master, {}).tempo == doctest::Approx(1.0));
    CHECK(fitScore(part(240.0, kC, 3), master, {}).tempo == doctest::Approx(1.0));
    CHECK(fitScore(part(100.0, kC, 3), master, {}).tempo == doctest::Approx(0.5));  // stretched 20% faster
    CHECK(fitScore(part(126.0, kC, 3), master, {}).tempo > fitScore(part(138.0, kC, 3), master, {}).tempo);
    FitPart unknown = part(0.0, kC, 3);
    CHECK(fitScore(unknown, master, {}).tempo == doctest::Approx(0.5));
}

TEST_CASE("fit: key, by shift and by the circle of fifths")
{
    CHECK(fifthsDistance(kC, kC) == 0);
    CHECK(fifthsDistance(kC, kAm) == 0);  // relative minor: same notes
    CHECK(fifthsDistance(kC, kG) == 1);
    CHECK(fifthsDistance(kC, kFsharp) == 6);

    CHECK(fitScore(part(120.0, kC, 3), master, {}).key == doctest::Approx(1.0));
    CHECK(fitScore(part(120.0, kAm, 3), master, {}).key == doctest::Approx(1.0));  // no shift needed
    const FitScore far = fitScore(part(120.0, kFsharp, 3), master, {});
    CHECK(far.keyShift == 6);
    CHECK(far.key < 0.1);
    CHECK(fitScore(part(120.0, 2, 3), master, {}).key > far.key);  // D: 2 semitones

    // A section in G of a song in C: shifted by 0, it lands a fifth away.
    FitPart section = part(120.0, kC, 3);
    section.key = kG;
    CHECK(fitScore(section, master, {}).key == doctest::Approx(0.8));
    // Unsure keys count as unknown.
    section.songKeyConfidence = 0.1f;
    CHECK(fitScore(section, master, {}).key == doctest::Approx(0.5));
    // Drums leave the key out of the total.
    FitPart drums = part(120.0, kFsharp, 3);
    drums.pitched = false;
    CHECK(fitScore(drums, master, {}).total == doctest::Approx(1.0));
}

TEST_CASE("fit: energy and clash against the mix")
{
    const std::vector<FitPart> mix{part(120.0, kC, 1, +3.0)};  // a chorus-level bass part
    CHECK(fitScore(part(120.0, kC, 5, +3.0), master, mix).energy == doctest::Approx(1.0));
    CHECK(fitScore(part(120.0, kC, 5, -3.0), master, mix).energy == doctest::Approx(0.5));  // 6 dB apart

    CHECK(fitScore(part(120.0, kC, 1), master, mix).clash == doctest::Approx(0.0));  // same band
    CHECK(fitScore(part(120.0, kC, 5), master, mix).clash == doctest::Approx(1.0));  // a free band
    CHECK(fitScore(part(120.0, kC, 1), master, {}).clash == doctest::Approx(1.0));   // nothing playing

    FitPart half = part(120.0, kC, 1);
    half.features.balance[1] = 0.5f;
    half.features.balance[5] = 0.5f;
    CHECK(fitScore(half, master, mix).clash == doctest::Approx(0.5));

    // All together: the part in a free band ranks above the one on top of the bass.
    CHECK(fitScore(part(120.0, kC, 5, 3.0), master, mix).total > fitScore(part(120.0, kC, 1, 3.0), master, mix).total);
}
