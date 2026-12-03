// The waveform on a pad.

#include "library/pad_wave.h"

#include <doctest/doctest.h>

using namespace sinter;
using namespace sinter::library;

namespace {

StemRecord stem(std::vector<float> powers)  // one value every 0.5 s, all in one band
{
    StemRecord s;
    analysis::FeatureFrames f;
    for (const float p : powers) {
        f.power.push_back(p);
        f.power.resize(f.power.size() + analysis::kFeatureBands - 1, 0.0f);
    }
    s.features = std::move(f);
    return s;
}

}  // namespace

TEST_CASE("pad wave: follows the loudness, against the loudest moment of the whole stem")
{
    const auto s = stem({0.0f, 0.0f, 0.25f, 0.25f, 1.0f, 1.0f, 0.0f, 0.0f});
    CHECK(padWave(s, {0.0, 4.0}, 4) == std::vector<float>{0.0f, 0.5f, 1.0f, 0.0f});
    CHECK(padWave(s, {1.0, 2.0}, 2) == std::vector<float>{0.5f, 0.5f});  // a section keeps its size
    CHECK(padWave(s, {1.0, 2.0}, 8).size() == 8);  // finer than the frames
    CHECK(padWave(s, {10.0, 12.0}, 2) == std::vector<float>{0.0f, 0.0f});  // after the end
}

TEST_CASE("pad wave: nothing for a stem that is not measured, silent, or an empty range")
{
    CHECK(padWave(StemRecord{}, {0.0, 4.0}, 4).empty());
    CHECK(padWave(stem({0.0f, 0.0f}), {0.0, 1.0}, 4).empty());
    CHECK(padWave(stem({1.0f}), {1.0, 1.0}, 4).empty());
}

TEST_CASE("pad wave: a song is shown from its first Beat 1, a section from its start")
{
    SongEntry song;
    song.durationSeconds = 100.0;
    CHECK(playedRange(song, -1).start == 0.0);
    BeatRecord beats;
    beats.beats = {0.5, 1.0, 1.5};
    beats.downbeats = {1};
    song.beats = beats;
    song.sections.resize(1);
    song.sections[0].start = 20.0;
    song.sections[0].end = 30.0;
    CHECK(playedRange(song, -1).start == 1.0);
    CHECK(playedRange(song, -1).end == 100.0);
    CHECK(playedRange(song, 0).start == 20.0);
    CHECK(playedRange(song, 5).start == 1.0);
}
