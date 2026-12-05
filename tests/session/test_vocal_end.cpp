// Scenes after the vocal: the first bar line after the playing vocal's last word, or its loop end.

#include "session/vocal_end.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <functional>
#include <vector>

using namespace sinter;
using session::PlayingVocal;

namespace {

constexpr double kBeat = 60.0 / 118.0;  // seconds, at 118 BPM
constexpr int kBar = 4;
// The section: 12 bars from part beat 16. The master grid is the part's, 84 beats (21 bars) later.
constexpr double kLoopStart = 16.0, kLoopEnd = 64.0, kOffset = 84.0;

dsp::BeatWarp steadyWarp()
{
    std::vector<double> beats;
    for (int i = 0; i < 400; ++i) beats.push_back(i * kBeat);
    return dsp::BeatWarp(beats, 0);
}

// Features of a vocal that sings where `sung(partBeat)` says, `level` loud, `floor` in between
// (bleed and reverb). A frame is loud if any of it is sung.
analysis::FeatureFrames vocal(const std::function<bool(double)>& sung, double level = 1e-2, double floor = 1e-5)
{
    analysis::FeatureFrames f;
    f.version = analysis::kFeatureVersion;
    const int frames = static_cast<int>(200.0 * kBeat / f.hopSeconds);
    f.power.assign(static_cast<size_t>(frames * analysis::kFeatureBands), 0.0f);
    for (int i = 0; i < frames; ++i) {
        bool any = false;
        for (int k = 0; k < 20 && !any; ++k) any = sung((i + k / 20.0) * f.hopSeconds / kBeat);
        const double p = any ? level : floor;
        for (int b = 0; b < analysis::kFeatureBands; ++b) f.power[static_cast<size_t>(i * analysis::kFeatureBands + b)] = static_cast<float>(p);
    }
    return f;
}

PlayingVocal playing(const analysis::FeatureFrames& frames, const dsp::BeatWarp& warp, double partBeat)
{
    return {&frames, &warp, kLoopStart, kLoopEnd, partBeat, 1.0f};
}

double landing(const PlayingVocal& v) { return session::afterVocalBeat(v, v.partBeat + kOffset, kBar); }

bool inLoop(double beat) { return beat >= kLoopStart && beat < kLoopEnd; }
double inBar(double beat) { return std::fmod(beat - kLoopStart, kBar); }  // 0..4
int barOf(double beat) { return static_cast<int>((beat - kLoopStart) / kBar) + 1; }  // 1..12

// Sings all through, with a breath of half a beat in the middle of bars 1, 2, 5, 6 and 9.
bool singsToTheEnd(double beat)
{
    if (!inLoop(beat)) return false;
    const int bar = barOf(beat);
    const bool breathes = bar == 1 || bar == 2 || bar == 5 || bar == 6 || bar == 9;
    return !(breathes && inBar(beat) >= 1.75 && inBar(beat) < 2.25);
}

}  // namespace

TEST_CASE("after the vocal: a vocal that sings to the loop end lands on the loop end")
{
    const auto warp = steadyWarp();
    const auto frames = vocal(singsToTheEnd);
    const double at = kLoopStart + 10.0 / kBeat;  // about 10 s in
    CHECK(landing(playing(frames, warp, at)) == doctest::Approx(kLoopEnd + kOffset));
}

TEST_CASE("after the vocal: a vocal that stops partway through bar 6 lands on the bar 7 line")
{
    const auto warp = steadyWarp();
    const auto frames = vocal([](double beat) { return inLoop(beat) && beat < kLoopStart + 5 * kBar + 2.0; });
    const double bar7 = kLoopStart + 6 * kBar;
    CHECK(landing(playing(frames, warp, kLoopStart + 5.3)) == doctest::Approx(bar7 + kOffset));
    // Clicked once it has stopped: the next bar line.
    CHECK(landing(playing(frames, warp, kLoopStart + 7 * kBar + 1.0)) == doctest::Approx(kLoopStart + 8 * kBar + kOffset));
}

TEST_CASE("after the vocal: breaths never count, inside a bar or across a bar line")
{
    const auto warp = steadyWarp();
    // A full beat of breath in the middle of every bar.
    const auto inside = vocal([](double beat) { return inLoop(beat) && !(inBar(beat) >= 1.5 && inBar(beat) < 2.5); });
    CHECK(landing(playing(inside, warp, kLoopStart + 1.0)) == doctest::Approx(kLoopEnd + kOffset));
    // Half a beat each side of every bar line: the word before or after is still too close.
    const auto across = vocal([](double beat) { return inLoop(beat) && inBar(beat) >= 0.5 && inBar(beat) < 3.5; });
    CHECK(landing(playing(across, warp, kLoopStart + 1.0)) == doctest::Approx(kLoopEnd + kOffset));
}

TEST_CASE("after the vocal: quiet is judged against the vocal's own level")
{
    const auto warp = steadyWarp();
    const auto stops = [](double beat) { return inLoop(beat) && beat < kLoopStart + 5 * kBar + 2.0; };
    const double bar7 = kLoopStart + 6 * kBar + kOffset;
    // A quiet stem with bleed 25 dB under its singing: the same line.
    CHECK(landing(playing(vocal(stops, 1e-5, 3e-8), warp, kLoopStart + 5.3)) == doctest::Approx(bar7));
    // Reverb only 10 dB under the singing is not a gap.
    CHECK(landing(playing(vocal(stops, 1e-2, 1e-3), warp, kLoopStart + 5.3)) == doctest::Approx(kLoopEnd + kOffset));
}

TEST_CASE("after the vocal: no vocal lands on the next bar line")
{
    CHECK(session::sceneLandingBeat({}, -1, 105.3, kBar) == doctest::Approx(108.0));
    CHECK(session::sceneLandingBeat({}, -1, 108.0, kBar) == doctest::Approx(112.0));  // a line now is gone
    const auto warp = steadyWarp();
    const auto silent = vocal([](double) { return false; }, 0.0, 0.0);
    const std::array one{playing(silent, warp, kLoopStart + 5.3)};
    CHECK(session::sceneLandingBeat(one, -1, kLoopStart + 5.3 + kOffset, kBar) == doctest::Approx(kLoopStart + 8 + kOffset));
}

TEST_CASE("after the vocal: a click in the vocal's last bar lands on the next bar line, as today")
{
    const auto warp = steadyWarp();
    const auto frames = vocal(singsToTheEnd);
    const double at = kLoopEnd - 2.5;
    CHECK(landing(playing(frames, warp, at)) == doctest::Approx(kLoopEnd + kOffset));
    CHECK(landing(playing(frames, warp, at)) == doctest::Approx(std::floor((at + kOffset) / kBar + 1.0) * kBar));
}

TEST_CASE("after the vocal: the chosen vocal, else the loudest")
{
    const auto warp = steadyWarp();
    const auto stops = vocal([](double beat) { return inLoop(beat) && beat < kLoopStart + 5 * kBar + 2.0; });  // bar 7
    const auto sings = vocal(singsToTheEnd);                                                                    // loop end
    const double at = kLoopStart + 5.3, master = at + kOffset;
    auto quiet = playing(sings, warp, at);
    quiet.gain = 0.1f;
    const std::array both{playing(stops, warp, at), quiet};
    CHECK(session::sceneLandingBeat(both, -1, master, kBar) == doctest::Approx(kLoopStart + 6 * kBar + kOffset));  // the louder
    CHECK(session::sceneLandingBeat(both, 1, master, kBar) == doctest::Approx(kLoopEnd + kOffset));                // the chosen
}
