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

TEST_CASE("fixes: hand-edited sections replace the detected ones and take their keys")
{
    SectionsRecord detected{{{0.0, 10.0, "intro", 3, 0.5f}, {10.0, 30.0, "verse", 7, 0.8f}, {30.0, 60.0, "chorus"}},
                            "songformer/1"};
    Overrides none;
    CHECK(applySectionFixes(detected, none, 60.0).sections.size() == 3);

    Overrides fixes;
    fixes.sections = {{0.0, "intro"}, {14.0, "verse"}, {24.0, "bridge"}};
    const auto r = applySectionFixes(detected, fixes, 60.0);
    REQUIRE(r.sections.size() == 3);
    CHECK(r.modelVersion == "songformer/1");
    CHECK(r.sections[0].end == doctest::Approx(14.0));
    CHECK(r.sections[1].start == doctest::Approx(14.0));
    CHECK(r.sections[1].end == doctest::Approx(24.0));
    CHECK(r.sections[2].label == "bridge");
    CHECK(r.sections[2].end == doctest::Approx(60.0));
    CHECK(r.sections[0].key == 3);       // middle 7 s: in the intro
    CHECK(r.sections[1].key == 7);       // middle 19 s: in the verse
    CHECK_FALSE(r.sections[2].key);      // middle 42 s: in the chorus, which has none
}

TEST_CASE("fixes: a section list on bars becomes start times at Beat 1s")
{
    const std::vector<double> barStarts{0.4, 2.4, 4.4, 6.4};
    const std::vector<int> starts{0, 1, 3};
    const std::vector<std::string> labels{"intro", "verse", "chorus"};
    const auto fixes = sectionFixesOnBars(starts, labels, barStarts);
    REQUIRE(fixes.size() == 3);
    CHECK(fixes[0].start == 0.0);  // the first section starts with the song
    CHECK(fixes[1].start == doctest::Approx(2.4));
    CHECK(fixes[2].start == doctest::Approx(6.4));
    CHECK(fixes[2].label == "chorus");
}
