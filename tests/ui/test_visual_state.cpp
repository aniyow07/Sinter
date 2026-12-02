// VisualState: the heard beat and slot levels -> what the background shader draws.

#include "ui/visual_state.h"

#include <doctest/doctest.h>

using namespace sinter::ui;

namespace {

VisualInput playingAt(double beat)
{
    VisualInput in;
    in.playing = true;
    in.beat = beat;
    in.beatsPerBar = 4;
    return in;
}

}  // namespace

TEST_CASE("visuals: the beat flash is full on the beat, falls fast and is gone by the next")
{
    CHECK(beatPulse(0.0) == doctest::Approx(1.0));
    CHECK(beatPulse(0.25) < 0.2f);
    CHECK(beatPulse(0.5) < 0.02f);
    CHECK(beatPulse(1.0) == doctest::Approx(0.0));
    float last = 2.0f;
    for (int i = 0; i <= 100; ++i) {  // never brightens within a beat
        const float p = beatPulse(i / 100.0);
        CHECK(p <= last);
        last = p;
    }
}

TEST_CASE("visuals: Beat 1 also pulses the bar, other beats and the count-in do not")
{
    VisualState state;
    state.update(playingAt(8.0), 0.016f, 0.0f);  // bar 3, Beat 1
    CHECK(state.params().beatPulse == doctest::Approx(1.0));
    CHECK(state.params().barPulse == doctest::Approx(1.0));
    state.update(playingAt(9.0), 0.016f, 0.0f);  // beat 2
    CHECK(state.params().beatPulse == doctest::Approx(1.0));
    CHECK(state.params().barPulse == 0.0f);
    state.update(playingAt(-4.0), 0.016f, 0.0f);  // count-in bar
    CHECK(state.params().barPulse == 0.0f);
    state.update(playingAt(10.5), 0.016f, 0.0f);
    CHECK(state.params().beatPhase == doctest::Approx(0.5));

    VisualInput stopped = playingAt(8.0);
    stopped.playing = false;
    state.update(stopped, 0.016f, 0.0f);
    CHECK(state.params().beatPulse == 0.0f);
    CHECK(state.params().playing == 0.0f);
}

TEST_CASE("visuals: levels map -48..0 dBFS to 0..1")
{
    CHECK(levelToUnit(0.0f) == 0.0f);
    CHECK(levelToUnit(1.0f) == doctest::Approx(1.0));
    CHECK(levelToUnit(2.0f) == doctest::Approx(1.0));
    CHECK(levelToUnit(0.0039811f) == doctest::Approx(0.0).epsilon(0.01));  // -48 dB
    CHECK(levelToUnit(0.0630957f) == doctest::Approx(0.5).epsilon(0.01));  // -24 dB
}

TEST_CASE("visuals: one band per used slot, spread evenly; bands jump up and fall slowly")
{
    VisualState state;
    VisualInput in = playingAt(0.5);
    in.used[1] = true;
    in.used[6] = true;
    in.levels[1] = 1.0f;
    in.levels[6] = 0.0630957f;
    in.colours[6] = {0.1f, 0.2f, 0.3f};
    state.update(in, 0.016f, 0.0f);
    const auto& p = state.params();
    CHECK(p.bandCount == 2.0f);
    CHECK(p.bands[1][0] == doctest::Approx(0.25));  // x centres of two bands
    CHECK(p.bands[6][0] == doctest::Approx(0.75));
    CHECK(p.bands[1][3] == 1.0f);
    CHECK(p.bands[0][3] == 0.0f);  // unused slots are off
    CHECK(p.bands[1][2] == doctest::Approx(1.0));
    CHECK(p.bands[6][2] == doctest::Approx(0.5).epsilon(0.01));
    CHECK(p.colours[6][2] == doctest::Approx(0.3));

    in.levels = {};  // silence: falls at kReleasePerSecond
    state.update(in, 0.5f, 0.5f);
    CHECK(state.params().bands[1][2] == doctest::Approx(1.0 - 0.5 * VisualState::kReleasePerSecond));
    state.update(in, 2.0f, 2.5f);
    CHECK(state.params().bands[1][2] == 0.0f);
}
