// Beat warp (master beat -> song time) and key shift math.

#include "dsp/beat_warp.h"
#include "dsp/key_shift.h"

#include <doctest/doctest.h>

#include <vector>

using namespace sinter::dsp;

TEST_CASE("beat warp: master beat 0 is the first Beat 1, then the part's own beats")
{
    const std::vector<double> beats{1.0, 1.5, 2.0, 2.6, 3.2};  // speeds down after beat 2
    const BeatWarp warp(beats, 1);
    CHECK(warp.sourceTime(0.0) == doctest::Approx(1.5));
    CHECK(warp.sourceTime(1.0) == doctest::Approx(2.0));
    CHECK(warp.sourceTime(1.5) == doctest::Approx(2.3));  // halfway between 2.0 and 2.6
    CHECK(warp.sourceTime(3.0) == doctest::Approx(3.2));
    CHECK(warp.medianBeatSeconds() == doctest::Approx(0.55));
    // Outside the beats: the median beat length.
    CHECK(warp.sourceTime(4.0) == doctest::Approx(3.75));
    CHECK(warp.sourceTime(-2.0) == doctest::Approx(0.45));
}

TEST_CASE("beat warp: half and double time")
{
    const std::vector<double> beats{0.0, 1.0, 2.0, 3.0, 4.0};  // 60 BPM
    const BeatWarp half(beats, 0, 0.5);
    CHECK(half.sourceTime(2.0) == doctest::Approx(1.0));  // two master beats per source beat
    const BeatWarp twice(beats, 0, 2.0);
    CHECK(twice.sourceTime(1.0) == doctest::Approx(2.0));

    CHECK(halfOrDoubleTime(125.0, 120.0) == 1.0);
    CHECK(halfOrDoubleTime(65.0, 130.0) == 0.5);
    CHECK(halfOrDoubleTime(170.0, 85.0) == 2.0);
    CHECK(stretchRatio(65.0, 130.0, 0.5) == doctest::Approx(1.0));
    CHECK(stretchRatio(100.0, 120.0, 1.0) == doctest::Approx(1.2));
}

TEST_CASE("key shift: relative keys, smaller direction, tuning")
{
    const int cMajor = 0, aMinor = 19, gMajor = 14, fMajor = 10, bbMinor = 21, gsMajor = 16;
    CHECK(keyShiftSemitones(aMinor, cMajor) == 0);  // same notes
    CHECK(keyShiftSemitones(cMajor, aMinor) == 0);
    CHECK(keyShiftSemitones(cMajor, gMajor) == -5);  // down 5, not up 7
    CHECK(keyShiftSemitones(cMajor, fMajor) == 5);
    CHECK(keyShiftSemitones(gsMajor, bbMinor) == 5);  // F minor (relative) up to Bb minor
    CHECK(transposeSemitones(cMajor, 30.0, cMajor, 0.0) == doctest::Approx(-0.30));
}

TEST_CASE("clean beats: steady beats stay, extra beats go, skipped beats come back")
{
    std::vector<double> steady;
    for (int i = 0; i < 20; ++i) steady.push_back(1.0 + 0.5 * i);
    const auto same = cleanBeats(steady, 3);
    REQUIRE(same.beats.size() == steady.size());
    for (size_t i = 0; i < steady.size(); ++i) CHECK(same.beats[i] == doctest::Approx(steady[i]));
    CHECK(same.firstDownbeat == 3);

    auto broken = steady;
    broken.erase(broken.begin() + 10);                 // skipped beat at 6.0 s
    broken.insert(broken.begin() + 6, 3.6);            // extra beat between 3.5 and 4.0
    const int downbeat = 8;                            // 4.5 s
    const auto fixed = cleanBeats(broken, downbeat);
    REQUIRE(fixed.beats.size() == steady.size());
    for (size_t i = 0; i < steady.size(); ++i) CHECK(fixed.beats[i] == doctest::Approx(steady[i]));
    CHECK(fixed.beats[static_cast<size_t>(fixed.firstDownbeat)] == doctest::Approx(4.5));
}

TEST_CASE("clean beats: jitter is smoothed, a slow tempo change is followed")
{
    std::vector<double> beats;
    double t = 0.0;
    for (int i = 0; i < 40; ++i) {
        beats.push_back(t + (i % 2 ? 0.03 : -0.03));  // +-30 ms jitter
        t += 0.5 + 0.002 * i;                          // slowing down a little every beat
    }
    const auto cleaned = cleanBeats(beats, 0);
    REQUIRE(cleaned.beats.size() == beats.size());
    double worstJump = 0.0;
    for (size_t i = 2; i + 4 < cleaned.beats.size(); ++i) {
        const double a = cleaned.beats[i] - cleaned.beats[i - 1], b = cleaned.beats[i - 1] - cleaned.beats[i - 2];
        worstJump = std::max(worstJump, std::abs(a / b - 1.0));
    }
    CHECK(worstJump < 0.05);  // raw beats jump by ~25% from beat to beat
    CHECK(cleaned.beats[20] == doctest::Approx(beats[20]).epsilon(0.02));
}

TEST_CASE("stretch quality: clean within 20%, audible to 40%, heavy beyond")
{
    CHECK(stretchQuality(1.0) == StretchQuality::Clean);
    CHECK(stretchQuality(1.2) == StretchQuality::Clean);
    CHECK(stretchQuality(0.8) == StretchQuality::Clean);
    CHECK(stretchQuality(1.38) == StretchQuality::Audible);
    CHECK(stretchQuality(0.75) == StretchQuality::Audible);
    CHECK(stretchQuality(1.5) == StretchQuality::Heavy);
    CHECK(stretchQuality(0.55) == StretchQuality::Heavy);
}

TEST_CASE("beat warp: master beat from song time is the inverse, also outside the beats and in half time")
{
    const std::vector<double> beats{1.0, 1.5, 2.0, 2.6, 3.2};
    for (const double perMaster : {1.0, 0.5, 2.0}) {
        const BeatWarp warp(beats, 1, perMaster);
        for (const double m : {-3.0, -0.5, 0.0, 0.7, 1.5, 2.9, 6.0})
            CHECK(warp.masterBeat(warp.sourceTime(m)) == doctest::Approx(m));
    }
}
