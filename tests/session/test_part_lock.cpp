// How a part follows the master: tempo factor and key, also when the key follows another song.

#include "session/part_lock.h"

#include <doctest/doctest.h>

using namespace sinter;

namespace {

library::SongEntry song(double bpm, int key)
{
    library::SongEntry s;
    library::BeatRecord beats;
    for (int i = 0; i < 64; ++i) beats.beats.push_back(i * 60.0 / bpm);
    s.beats = beats;
    library::KeyRecord k;
    k.key = key;
    s.key = k;
    return s;
}

constexpr int kC = 0, kD = 4, kE = 8;  // majors: tonic * 2

}  // namespace

TEST_CASE("part lock: half or double time, whichever stretches least")
{
    const auto master = song(140.0, kC);
    CHECK(session::lockPlan(master, song(72.0, kC)).perMaster == doctest::Approx(0.5));
    CHECK(session::lockPlan(master, song(135.0, kC)).perMaster == doctest::Approx(1.0));
    CHECK(session::lockPlan(song(70.0, kC), song(138.0, kC)).perMaster == doctest::Approx(2.0));
}

TEST_CASE("part lock: the key follows the master, another song, and moves by semitones")
{
    const auto master = song(120.0, kC), part = song(120.0, kD), other = song(120.0, kE);
    CHECK(session::lockPlan(master, part).keyShift == -2);
    CHECK(session::lockPlan(master, part, &other).keyShift == 2);
    CHECK(session::lockPlan(master, part, nullptr, 3).keyShift == 1);
    CHECK(session::lockPlan(master, part, &other, -1).transpose == doctest::Approx(1.0));
    library::SongEntry unknown = song(120.0, kE);
    unknown.key.reset();
    CHECK(session::lockPlan(master, part, &unknown).keyShift == -2);  // no key: the master's
}
