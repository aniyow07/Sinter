// Manual fixes applied to detected beats and key.

#include "library/overrides.h"

#include <doctest/doctest.h>

using namespace sinter::library;

namespace {

// Beats every 0.5 s from 0; Beat 1 on beats 1, 5, 9 (the tracker put it one beat late).
BeatRecord detected()
{
    BeatRecord r;
    for (int i = 0; i < 12; ++i) r.beats.push_back(0.5 * i);
    r.downbeats = {1, 5, 9};
    r.modelVersion = "beats/1";
    return r;
}

}  // namespace

TEST_CASE("fixes: none leave the beats as detected")
{
    const auto r = applyBeatFixes(detected(), Overrides{});
    CHECK(r.beats == detected().beats);
    CHECK(r.downbeats == detected().downbeats);
    CHECK(r.modelVersion == "beats/1");
}

TEST_CASE("fixes: Beat 1 one beat earlier or later")
{
    Overrides o;
    o.beatOneShift = -1;
    CHECK(applyBeatFixes(detected(), o).downbeats == std::vector<std::int32_t>{0, 4, 8});
    o.beatOneShift = 1;
    CHECK(applyBeatFixes(detected(), o).downbeats == std::vector<std::int32_t>{2, 6, 10});
    o.beatOneShift = -2;  // the first one would land before the song: dropped
    CHECK(applyBeatFixes(detected(), o).downbeats == std::vector<std::int32_t>{3, 7});
}

TEST_CASE("fixes: x2 adds a beat between beats, /2 keeps every other from Beat 1")
{
    Overrides o;
    o.tempoScale = 1;
    const auto twice = applyBeatFixes(detected(), o);
    REQUIRE(twice.beats.size() == 23);
    CHECK(twice.beats[1] == doctest::Approx(0.25));
    CHECK(twice.beats[2] == doctest::Approx(0.5));
    CHECK(twice.downbeats == std::vector<std::int32_t>{2, 10, 18});  // still at 0.5, 2.5, 4.5 s
    CHECK(twice.beats[2] == doctest::Approx(0.5));

    o.tempoScale = -1;
    const auto half = applyBeatFixes(detected(), o);  // keeps beats 1, 3, 5, ... (Beat 1 is odd)
    CHECK(half.beats == std::vector<double>{0.5, 1.5, 2.5, 3.5, 4.5, 5.5});
    CHECK(half.downbeats == std::vector<std::int32_t>{0, 2, 4});  // 0.5, 2.5, 4.5 s

    o.beatOneShift = -1;  // then Beat 1 one (half-tempo) beat earlier
    CHECK(applyBeatFixes(detected(), o).downbeats == std::vector<std::int32_t>{1, 3});
}

TEST_CASE("fixes: a chosen key replaces the detected one, tuning stays")
{
    KeyRecord k;
    k.key = 19;
    k.confidence = 0.2f;
    k.tuningCents = 14.0;
    CHECK(applyKeyFix(k, Overrides{}).key == 19);
    Overrides o;
    o.key = 0;
    const auto fixed = applyKeyFix(k, o);
    CHECK(fixed.key == 0);
    CHECK(fixed.confidence == 1.0f);
    CHECK(fixed.tuningCents == 14.0);
}
