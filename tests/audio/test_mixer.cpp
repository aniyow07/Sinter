// Mixer: the render-ahead worker fills one ring per slot, the audio thread (played here by the
// test) reads them in step, applies faders and mutes, and limits the sum.

#include "audio/mixer.h"
#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <thread>
#include <vector>

using namespace sinter;

namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

// A part whose beats are every 0.5 s from 0 (120 BPM, Beat 1 = beat 0), at 48 kHz.
PartSource part(std::vector<float> mono)
{
    PartSource p;
    p.channels = {std::move(mono)};
    p.sampleRate = kRate;
    std::vector<double> beats;
    for (int i = 0; i < 40; ++i) beats.push_back(0.5 * i);
    p.warp = dsp::BeatWarp(beats, 0);
    return p;
}

std::vector<float> sine(double hz, double amplitude, double seconds)
{
    std::vector<float> x(static_cast<size_t>(seconds * kRate));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
    return x;
}

// Plays `seconds` as the audio thread would (faster than real time, waiting for the worker).
// `beforeBlock(framesSoFar)` runs on this thread before each block.
std::vector<float> play(Mixer& mixer, double seconds, const std::function<void(size_t)>& beforeBlock = {})
{
    std::vector<float> left;
    std::vector<float> l(kBlock), r(kBlock);
    while (left.size() < static_cast<size_t>(seconds * kRate)) {
        if (beforeBlock) beforeBlock(left.size());
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        float* out[] = {l.data(), r.data()};
        const double before = mixer.masterBeat();
        {
            [[maybe_unused]] const rt::ScopedRealtime realtime;  // debug builds: any allocation in render() stops the test
            mixer.render(out, 2, kBlock);
        }
        if (mixer.masterBeat() != before) left.insert(left.end(), l.begin(), l.end());  // a block was read
        std::this_thread::sleep_for(std::chrono::microseconds(4000));  // ~1.3x real time (debug is slow)
    }
    return left;
}

}  // namespace

TEST_CASE("mixer: count-in bar, then Beat 1 on master beat 0, no underruns")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    Mixer::Setup setup;
    setup.slots[1] = part(std::vector<float>(static_cast<size_t>(kRate * 10), 0.0f));  // silent; only clicks
    setup.masterBpm = 120.0;
    mixer.start(std::move(setup));
    const auto left = play(mixer, 3.2);
    const auto status = mixer.status();
    mixer.stop();
    CHECK(status.underruns == 0);
    CHECK(status.playing);

    // Clicks every 0.5 s from frame 0 (master beat -4); Beat 1 (loud) at beats -4 and 0.
    // The limiter delays everything by 104 frames (2.2 ms), inside the 10 ms windows.
    auto peak = [&](double seconds) {
        float m = 0.0f;
        const auto at = static_cast<size_t>(seconds * kRate);
        for (size_t i = at; i < at + 480 && i < left.size(); ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    for (int k = 1; k < 7; ++k) {  // click 0 is under the 10 ms fade-in
        const bool beatOne = k % 4 == 0;
        INFO("click " << k);
        CHECK(peak(k * 0.5) > (beatOne ? 0.5f : 0.1f));
        CHECK(peak(k * 0.5) < (beatOne ? 0.9f : 0.3f));
        CHECK(peak(k * 0.5 - 0.02) < 0.05f);  // silence just before each click
    }
}

TEST_CASE("mixer: every slot loud at once is limited to -1 dBTP")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    for (auto& slot : setup.slots) slot = part(sine(220.0, 0.9, 10.0));  // each nearly full scale
    mixer.start(std::move(setup));
    const auto left = play(mixer, 4.0);  // 2 s count-in, then the slots
    const auto status = mixer.status();
    mixer.stop();
    float peak = 0.0f;
    for (const float v : left) peak = std::max(peak, std::abs(v));
    MESSAGE(Mixer::kSlots << " slots at -0.9 dBFS each: output peak " << 20.0 * std::log10(peak) << " dBFS, limiter gain "
                                                          << status.limiterGain);
    CHECK(peak <= 0.8913f);
    CHECK(peak > 0.85f);
    CHECK(status.limiterGain < 0.5f);
    CHECK(status.underruns == 0);
}

TEST_CASE("mixer: a mute fades out in 10 ms without a click, a fader change too")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 10.0));
    mixer.start(std::move(setup));
    // Block boundaries, after the 2 s count-in (the part starts at master beat 0).
    constexpr size_t kMuteAt = 563 * kBlock, kGainAt = 657 * kBlock;
    const auto left = play(mixer, 4.0, [&](size_t frames) {
        if (frames == kMuteAt) mixer.setMute(0, true);
        if (frames == kGainAt) {
            mixer.setMute(0, false);
            mixer.setGain(0, 0.5f);
        }
    });
    mixer.stop();
    // A 100 Hz sine at 0.25 moves at most 0.0033 per sample: a jump would be a click.
    float jump = 0.0f;
    for (size_t i = 1; i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.005f);
    auto level = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(kMuteAt - 4800, kMuteAt) > 0.2f);
    CHECK(level(kMuteAt + 1000, kGainAt) < 0.005f);   // -46 dB 21 ms after the mute (low-cut ringing)
    CHECK(level(kMuteAt + 4800, kGainAt) < 0.0005f);  // silent from 100 ms
    CHECK(level(kGainAt + 4800, kGainAt + 14400) == doctest::Approx(0.125f).epsilon(0.05));  // half gain
}

TEST_CASE("mixer: a swap lands on the next bar line with a 10 ms crossfade and no click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 12.0));
    mixer.start(std::move(setup));
    CHECK_FALSE(mixer.swap(Mixer::kSlots, std::nullopt));  // no such slot

    // Asked for at about 2.6 s (master beat 1.2): lands on the next bar line, beat 4 =
    // output frame (4 + 4) * 24000, plus the limiter's 104 frames.
    constexpr size_t kAskAt = 488 * kBlock;
    double pendingBeat = 0.0;
    bool swapped = false;
    const auto left = play(mixer, 5.0, [&](size_t frames) {
        if (frames == kAskAt) swapped = mixer.swap(0, part(sine(100.0, 0.5, 12.0)));
        if (frames == kAskAt + 20 * kBlock) pendingBeat = mixer.pendingSwapBeat(0);
    });
    const double after = mixer.pendingSwapBeat(0);
    mixer.stop();
    CHECK(swapped);
    CHECK(pendingBeat == 4.0);
    CHECK(std::isnan(after));  // done

    constexpr size_t kBar = 8 * 24000 + 104, kFade = 480;
    auto level = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(kBar - kFade - 4800, kBar - kFade) == doctest::Approx(0.25f).epsilon(0.05));  // old part to the fade
    CHECK(level(kBar, kBar + 4800) == doctest::Approx(0.5f).epsilon(0.05));                  // new part from the bar
    float jump = 0.0f;
    for (size_t i = 1; i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.01f);  // a 100 Hz sine at 0.5 moves at most 0.0066 per sample
}

TEST_CASE("mixer: loudness matching scales each part, and switches to raw without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 10.0));
    setup.slots[0]->matchGain = 0.5f;
    mixer.start(std::move(setup));
    constexpr size_t kRawAt = 600 * kBlock;  // 3.2 s, the part started at 2 s
    const auto left = play(mixer, 4.5, [&](size_t frames) {
        if (frames == kRawAt) mixer.setMatched(false);
    });
    mixer.setMatched(true);
    mixer.stop();
    float jump = 0.0f;
    for (size_t i = 1; i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.005f);
    auto level = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(kRawAt - 19200, kRawAt) == doctest::Approx(0.125f).epsilon(0.05));          // matched: -6 dB
    CHECK(level(kRawAt + 14400, kRawAt + 28800) == doctest::Approx(0.25f).epsilon(0.05));   // raw (heard ~0.1 s later)
}

namespace {

// A 100 Hz sine (a whole number of cycles per beat) whose amplitude is amplitudes[k] in
// song seconds [4k, 4k + 4) (two bars each at 120 BPM).
PartSource sections(const std::vector<double>& amplitudes)
{
    std::vector<float> x(static_cast<size_t>(4.0 * kRate * static_cast<double>(amplitudes.size())));
    for (size_t i = 0; i < x.size(); ++i) {
        const double a = amplitudes[i / static_cast<size_t>(4.0 * kRate)];
        x[i] = static_cast<float>(a * std::sin(2.0 * std::numbers::pi * 100.0 * static_cast<double>(i) / kRate));
    }
    return part(std::move(x));
}

float level(const std::vector<float>& x, size_t from, size_t to)
{
    float m = 0.0f;
    for (size_t i = from; i < to && i < x.size(); ++i) m = std::max(m, std::abs(x[i]));
    return m;
}

float largestJump(const std::vector<float>& x)
{
    float jump = 0.0f;
    for (size_t i = 1; i < x.size(); ++i) jump = std::max(jump, std::abs(x[i] - x[i - 1]));
    return jump;
}

}  // namespace

TEST_CASE("mixer: a section plays over and over, looping back on its last bar line without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = sections({0.1, 0.2, 0.4, 0.1});  // the section: song 8-12 s (part beats 16-24)
    setup.slots[0]->loop = PartSource::SectionLoop{16.0, 24.0};
    mixer.start(std::move(setup));
    const auto left = play(mixer, 8.5);  // count-in bar, then the section twice
    mixer.stop();
    // Master beat m is output frame (m + 4) * 24000 + 104 (limiter). The section is beats 0-8
    // and 8-16; without the loop, beats 8-16 would be song 12-16 s (0.1).
    constexpr size_t kBeat = 24000, kLimiter = 104;
    auto at = [&](double beat) { return static_cast<size_t>((beat + 4.0) * kBeat) + kLimiter; };
    CHECK(level(left, at(-3.5), at(-0.5)) == doctest::Approx(0.2f).epsilon(0.05));  // count-in: the bar before
    CHECK(level(left, at(0.5), at(7.5)) == doctest::Approx(0.4f).epsilon(0.05));
    CHECK(level(left, at(8.5), at(12.5)) == doctest::Approx(0.4f).epsilon(0.05));  // looped
    CHECK(largestJump(left) < 0.01f);  // a 100 Hz sine at 0.4 moves at most 0.0053 per sample
}

TEST_CASE("mixer: a section change lands on the next phrase line without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setPhraseBars(2);  // a phrase line every 8 beats, to keep the test short
    Mixer::Setup setup;
    setup.slots[0] = sections({0.1, 0.1, 0.1, 0.1, 0.1, 0.4});  // the chorus: song 20-24 s (part beats 40-48)
    mixer.start(std::move(setup));
    CHECK_FALSE(mixer.setSection(Mixer::kSlots, std::nullopt));  // no such slot

    constexpr size_t kAskAt = 488 * kBlock;  // about master beat 1.2
    double pendingBeat = 0.0;
    bool asked = false;
    const auto left = play(mixer, 9.0, [&](size_t frames) {
        if (frames == kAskAt) asked = mixer.setSection(0, PartSource::SectionLoop{40.0, 48.0});
        if (frames == kAskAt + 20 * kBlock) pendingBeat = mixer.pendingSectionBeat(0);
    });
    const double after = mixer.pendingSectionBeat(0);
    mixer.stop();
    CHECK(asked);
    CHECK(pendingBeat == 8.0);  // the next phrase line
    CHECK(std::isnan(after));
    constexpr size_t kBeat = 24000, kLimiter = 104, kFade = 480;
    auto at = [&](double beat) { return static_cast<size_t>((beat + 4.0) * kBeat) + kLimiter; };
    CHECK(level(left, at(4.0), at(8.0) - kFade) == doctest::Approx(0.1f).epsilon(0.05));  // the song until then
    CHECK(level(left, at(8.0), at(14.0)) == doctest::Approx(0.4f).epsilon(0.05));         // then the chorus
    CHECK(largestJump(left) < 0.01f);
}

TEST_CASE("mixer: eight slots play together, in step")
{
    static_assert(Mixer::kSlots == 8);
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    // The same 100 Hz sine at 0.1 in every slot: in step they add up to 0.8 (under the limiter).
    for (auto& slot : setup.slots) slot = part(sine(100.0, 0.1, 10.0));
    mixer.start(std::move(setup));
    const auto left = play(mixer, 4.0);
    const auto status = mixer.status();
    mixer.stop();
    constexpr size_t kBeat = 24000, kLimiter = 104;
    auto at = [&](double beat) { return static_cast<size_t>((beat + 4.0) * kBeat) + kLimiter; };
    CHECK(level(left, at(0.5), at(3.5)) == doctest::Approx(0.8f).epsilon(0.02));
    CHECK(largestJump(left) < 0.012f);  // a 100 Hz sine at 0.8 moves at most 0.0105 per sample
    CHECK(status.underruns == 0);
}

TEST_CASE("mixer: a slot added and one removed mid-play, without clicks or allocations")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = sections({0.2, 0.2, 0.2, 0.2});  // 100 Hz, in step with the part added below
    mixer.start(std::move(setup));
    CHECK_FALSE(mixer.remove(Mixer::kSlots));  // no such slot

    // Slot 7 is added at about master beat 1.2 (it lands on beat 4); slot 0 is removed at about
    // beat 6.2 (heard ~0.1 s later, faded over 10 ms). render() runs under the realtime guard.
    constexpr size_t kAddAt = 488 * kBlock, kRemoveAt = 957 * kBlock;
    bool added = false, removed = false;
    const auto left = play(mixer, 7.0, [&](size_t frames) {
        if (frames == kAddAt) added = mixer.swap(7, sections({0.1, 0.1, 0.1, 0.1}));
        if (frames == kRemoveAt) removed = mixer.remove(0);
    });
    const double pending = mixer.pendingSwapBeat(0);
    mixer.stop();
    CHECK(added);
    CHECK(removed);
    CHECK(std::isnan(pending));  // a removal is not a swap waiting for a bar
    constexpr size_t kBeat = 24000, kLimiter = 104;
    auto at = [&](double beat) { return static_cast<size_t>((beat + 4.0) * kBeat) + kLimiter; };
    CHECK(level(left, at(0.5), at(3.5)) == doctest::Approx(0.2f).epsilon(0.05));  // slot 0 alone
    CHECK(level(left, at(4.5), at(6.0)) == doctest::Approx(0.3f).epsilon(0.05));  // both
    const size_t gone = kRemoveAt + static_cast<size_t>(0.15 * kRate);           // the worker's lead + fade
    CHECK(level(left, gone, left.size()) == doctest::Approx(0.1f).epsilon(0.05)); // slot 7 alone
    CHECK(largestJump(left) < 0.01f);  // a 100 Hz sine at 0.3 moves at most 0.004 per sample
}

TEST_CASE("mixer: the beat clock follows playback, and each slot's level is published")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[2] = part(sine(220.0, 0.5, 10.0));
    setup.slots[5] = part(sine(330.0, 0.1, 10.0));
    mixer.start(std::move(setup));
    mixer.setMute(5, true);  // a muted slot reads as silent

    const BeatClock before = mixer.beatClock();
    CHECK(before.playing);
    CHECK_FALSE(before.clockValid);  // nothing played yet
    CHECK(before.bpm() == doctest::Approx(120.0));
    CHECK(before.beatsPerBar == 4);

    play(mixer, 3.0);  // count-in (2 s), then 1 s of the slots
    const BeatClock clock = mixer.beatClock();
    const auto levels = mixer.takeSlotLevels();
    REQUIRE(clock.clockValid);
    CHECK(clock.latencyFrames > 0);  // the limiter's look-ahead
    // At the last callback: one block before what the mixer has played, minus the limiter.
    const double expected = mixer.masterBeat() - (kBlock + clock.latencyFrames) * clock.beatsPerFrame;
    CHECK(clock.heardBeat(clock.nanos, 0.0) == doctest::Approx(expected).epsilon(1e-9));
    mixer.stop();

    CHECK(levels[2] == doctest::Approx(0.5).epsilon(0.02));
    CHECK(levels[5] < 1e-4f);
    CHECK(levels[0] == 0.0f);
    CHECK(mixer.takeSlotLevels()[2] == 0.0f);  // reading resets them
}

TEST_CASE("mixer: a held effect plays on the mix, and the mix is back on release")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(220.0, 0.5, 10.0));
    mixer.start(std::move(setup));
    // 2 s count-in, then the part. Tape stop held from 3.0 s to 4.0 s of playback (1 beat = 0.5 s).
    const auto left = play(mixer, 5.0, [&](size_t frame) {
        const double t = static_cast<double>(frame) / kRate;
        mixer.setHoldEffects(t >= 3.0 && t < 4.0 ? dsp::HoldEffects::bit(dsp::HoldEffects::Kind::TapeStop) : 0u);
    });
    const auto status = mixer.status();
    mixer.stop();
    auto rmsOf = [&](double from, double to) {
        double sum = 0.0;
        const auto a = static_cast<size_t>(from * kRate), b = static_cast<size_t>(to * kRate);
        for (size_t i = a; i < b; ++i) sum += static_cast<double>(left[i]) * left[i];
        return std::sqrt(sum / static_cast<double>(b - a));
    };
    CHECK(rmsOf(2.6, 2.9) > 0.3);    // playing
    CHECK(rmsOf(3.6, 3.95) < 0.01);  // stopped (half a beat after the stop ended)
    CHECK(rmsOf(4.2, 4.9) > 0.3);    // back
    CHECK(status.underruns == 0);
}

TEST_CASE("mixer: changes made during a hold wait, then land together on the next bar line")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setPhraseBars(8);  // a section change landing at beat 12 can only come from the hold
    Mixer::Setup setup;
    setup.slots[0] = sections({0.1, 0.1, 0.1, 0.1, 0.1});
    setup.slots[1] = sections({0.05, 0.05, 0.05, 0.05, 0.2});  // section at part beats 32-40: 0.2
    setup.slots[2] = sections({0.05, 0.05, 0.05, 0.05, 0.05});
    mixer.start(std::move(setup));

    // Held from about beat 1.2 to 9: the bar lines at beats 4 and 8 pass with nothing landing.
    constexpr size_t kBeat = 24000, kLimiter = 104;
    constexpr size_t kHoldAt = 488 * kBlock, kReleaseAt = 13 * kBeat / kBlock * kBlock;
    std::array<double, 4> beats{};
    int heldBefore = -1, heldDuring = -1, heldAfter = -1;
    bool noneScheduled = false;
    const auto left = play(mixer, 9.5, [&](size_t frames) {
        if (frames == kHoldAt) {
            heldBefore = mixer.heldChanges();
            mixer.holdChanges(true);
            mixer.swap(0, part(sine(100.0, 0.25, 12.0)));   // replaced by the next pick
            mixer.swap(0, part(sine(100.0, 0.15, 12.0)));
            mixer.setSection(1, PartSource::SectionLoop{32.0, 40.0});
            mixer.remove(2);
            mixer.swap(3, sections({0.05, 0.05, 0.05, 0.05, 0.1}));
            mixer.setSection(3, PartSource::SectionLoop{32.0, 40.0});  // a section of the part just picked
        }
        if (frames == kReleaseAt - 2 * kBlock) {
            heldDuring = mixer.heldChanges();
            noneScheduled = std::isnan(mixer.pendingSwapBeat(0)) && std::isnan(mixer.pendingSectionBeat(1));
        }
        if (frames == kReleaseAt) mixer.holdChanges(false);
        if (frames == kReleaseAt + 20 * kBlock) {
            beats = {mixer.pendingSwapBeat(0), mixer.pendingSectionBeat(1), mixer.pendingSwapBeat(2), mixer.pendingSwapBeat(3)};
            heldAfter = mixer.heldChanges();
        }
    });
    const auto status = mixer.status();
    mixer.stop();
    CHECK(heldBefore == 0);
    CHECK(heldDuring == 4);
    CHECK(noneScheduled);
    CHECK(heldAfter == 0);
    for (const double beat : beats) CHECK(beat == 12.0);

    auto at = [&](double beat) { return static_cast<size_t>((beat + 4.0) * kBeat) + kLimiter; };
    CHECK(level(left, at(0.5), at(12.0) - 480) == doctest::Approx(0.2f).epsilon(0.05));  // 0.1 + 0.05 + 0.05, all through
    CHECK(level(left, at(4.5), at(7.5)) == doctest::Approx(0.2f).epsilon(0.05));
    CHECK(level(left, at(12.0), at(14.5)) == doctest::Approx(0.45f).epsilon(0.05));      // 0.15 + 0.2 + 0 + 0.1
    CHECK(largestJump(left) < 0.01f);
    CHECK(status.underruns == 0);
}

TEST_CASE("mixer: changes released with a landing beat wait for it, not for the next bar line")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setPhraseBars(8);
    Mixer::Setup setup;
    setup.slots[0] = sections({0.1, 0.1, 0.1, 0.1, 0.1});
    setup.slots[1] = sections({0.05, 0.05, 0.05, 0.05, 0.2});  // section at part beats 32-40: 0.2
    setup.slots[2] = sections({0.05, 0.05, 0.05, 0.05, 0.05});
    mixer.start(std::move(setup));

    // Held from about beat 1.2; released at beat 6 to land at 12, so the bar line at 8 must pass.
    constexpr size_t kBeat = 24000, kLimiter = 104;
    constexpr size_t kHoldAt = 488 * kBlock, kReleaseAt = 10 * kBeat / kBlock * kBlock;
    std::array<double, 3> beats{};
    const auto left = play(mixer, 9.5, [&](size_t frames) {
        if (frames == kHoldAt) {
            mixer.holdChanges(true);
            mixer.swap(0, part(sine(100.0, 0.15, 12.0)));
            mixer.setSection(1, PartSource::SectionLoop{32.0, 40.0});
            mixer.remove(2);
        }
        if (frames == kReleaseAt) mixer.holdChanges(false, 12.0);
        if (frames == kReleaseAt + 20 * kBlock) beats = {mixer.pendingSwapBeat(0), mixer.pendingSectionBeat(1), mixer.pendingSwapBeat(2)};
    });
    const auto status = mixer.status();
    mixer.stop();
    for (const double beat : beats) CHECK(beat == 12.0);

    auto at = [&](double beat) { return static_cast<size_t>((beat + 4.0) * kBeat) + kLimiter; };
    CHECK(level(left, at(8.5), at(12.0) - 480) == doctest::Approx(0.2f).epsilon(0.05));  // as before, past bar line 8
    CHECK(level(left, at(12.0), at(14.5)) == doctest::Approx(0.35f).epsilon(0.05));      // 0.15 + 0.2 + 0
    CHECK(largestJump(left) < 0.01f);
    CHECK(status.underruns == 0);
}

TEST_CASE("mixer: a section picked during a hold replaces one waiting for its phrase line")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setPhraseBars(4);
    Mixer::Setup setup;
    setup.slots[0] = sections({0.1, 0.1, 0.1, 0.1, 0.2, 0.4});
    mixer.start(std::move(setup));
    double before = 0.0, after = 0.0;
    constexpr size_t kAskAt = 488 * kBlock;  // about master beat 1.2
    play(mixer, 4.0, [&](size_t frames) {
        if (frames == kAskAt) mixer.setSection(0, PartSource::SectionLoop{32.0, 40.0});
        if (frames == kAskAt + 20 * kBlock) {
            before = mixer.pendingSectionBeat(0);
            mixer.holdChanges(true);
            mixer.setSection(0, PartSource::SectionLoop{40.0, 48.0});
        }
        if (frames == kAskAt + 40 * kBlock) mixer.holdChanges(false);
        if (frames == kAskAt + 60 * kBlock) after = mixer.pendingSectionBeat(0);
    });
    mixer.stop();
    CHECK(before == 16.0);  // the phrase line
    CHECK(after == 4.0);    // the next bar
}

TEST_CASE("mixer: a whole song starts again on the bar line after its end, without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(220.0, 0.2, 3.9));  // 7.8 beats: starts again at beat 8, 4 s in
    setup.masterBpm = 120.0;
    mixer.start(std::move(setup));
    const auto left = play(mixer, 11.0);  // 2 s of count-in, then 9 s: two ends
    CHECK(mixer.beatsLeft(0, 17.0) == doctest::Approx(7.0));  // of 8, whichever round
    CHECK(mixer.sectionProgress(0, 22.0) == doctest::Approx(0.75));
    CHECK(mixer.beatsLeft(1, 17.0) == -1.0);
    mixer.stop();
    auto level = [&](double seconds) {
        double sum = 0.0;
        const auto at = static_cast<size_t>((2.0 + seconds) * kRate);
        for (size_t i = at; i < at + 9600; ++i) sum += static_cast<double>(left[i]) * left[i];
        return std::sqrt(sum / 9600.0);
    };
    const double normal = level(1.0);
    CHECK(normal > 0.05);
    CHECK(level(5.0) == doctest::Approx(normal).epsilon(0.1));
    CHECK(level(8.5) == doctest::Approx(normal).epsilon(0.1));
    CHECK(level(4.2) == doctest::Approx(normal).epsilon(0.1));
}

TEST_CASE("mixer: a whole song put in after its own length joins in the middle of a round")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(std::vector<float>(static_cast<size_t>(kRate * 20), 0.0f));
    setup.masterBpm = 120.0;
    mixer.start(std::move(setup));
    bool asked = false;
    const auto left = play(mixer, 9.0, [&](size_t frames) {
        if (asked || frames < static_cast<size_t>(6.5 * kRate)) return;
        mixer.swap(1, part(sine(220.0, 0.2, 4.0)));
        asked = true;
    });
    mixer.stop();
    double peak = 0.0;
    for (size_t i = static_cast<size_t>(8.6 * kRate); i < left.size(); ++i) peak = std::max<double>(peak, std::abs(left[i]));
    CHECK(peak > 0.05);  // without the round it would be silent: past its end
}

TEST_CASE("mixer: two slots take turns by bars, changing on the bar line without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 12.0));
    setup.slots[1] = part(sine(100.0, 0.10, 12.0));
    mixer.setTurn(0, {1, 0, 2});
    mixer.setTurn(1, {1, 1, 2});
    mixer.start(std::move(setup));
    const auto left = play(mixer, 8.0);  // a 2 s count-in, then bars of 2 s
    mixer.stop();
    const auto peak = [&](double from, double to) {
        float m = 0.0f;
        for (auto i = static_cast<size_t>(from * kRate); i < static_cast<size_t>(to * kRate); ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(peak(2.1, 3.9) == doctest::Approx(0.25).epsilon(0.02));
    CHECK(peak(4.1, 5.9) == doctest::Approx(0.10).epsilon(0.02));
    CHECK(peak(6.1, 7.9) == doctest::Approx(0.25).epsilon(0.02));
    float jump = 0.0f;
    for (size_t i = static_cast<size_t>(2.1 * kRate); i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.005f);
}

TEST_CASE("mixer: a thinned slot loses its lows and keeps its highs; off, nothing changes")
{
    const auto level = [](double hz, bool thin) {
        Mixer mixer;
        mixer.prepare(kRate, kBlock);
        mixer.setClicks(false);
        mixer.setThin(0, thin);
        Mixer::Setup setup;
        setup.slots[0] = part(sine(hz, 0.25, 10.0));
        mixer.start(std::move(setup));
        const auto left = play(mixer, 3.5);
        mixer.stop();
        float m = 0.0f;
        for (auto i = static_cast<size_t>(2.5 * kRate); i < left.size(); ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(100.0, false) == doctest::Approx(0.25).epsilon(0.02));
    CHECK(level(100.0, true) < 0.04f);
    CHECK(level(3000.0, true) == doctest::Approx(0.25).epsilon(0.06));
}

TEST_CASE("mixer: kills take a band out of the mix, and all back is the mix again")
{
    const auto level = [](double hz, std::uint32_t kills) {
        Mixer mixer;
        mixer.prepare(kRate, kBlock);
        mixer.setClicks(false);
        mixer.setKills(kills);
        Mixer::Setup setup;
        setup.slots[0] = part(sine(hz, 0.25, 10.0));
        mixer.start(std::move(setup));
        const auto left = play(mixer, 3.5);
        mixer.stop();
        float m = 0.0f;
        for (auto i = static_cast<size_t>(2.5 * kRate); i < left.size(); ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(level(80.0, dsp::KillEq::kLow) < 0.02f);
    CHECK(level(80.0, dsp::KillEq::kMid | dsp::KillEq::kHigh) == doctest::Approx(0.25).epsilon(0.06));
    CHECK(level(800.0, dsp::KillEq::kMid) < 0.02f);
    CHECK(level(800.0, dsp::KillEq::kLow | dsp::KillEq::kHigh) == doctest::Approx(0.25).epsilon(0.06));
    CHECK(level(9000.0, dsp::KillEq::kHigh) < 0.02f);
    CHECK(level(800.0, dsp::KillEq::kLow | dsp::KillEq::kMid | dsp::KillEq::kHigh) < 0.001f);
}

TEST_CASE("mixer: a kill pressed and released live does not click, and the mix comes back")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 10.0));
    mixer.start(std::move(setup));
    constexpr size_t kOn = 563 * kBlock, kOff = 657 * kBlock;
    const auto left = play(mixer, 4.5, [&](size_t frames) {
        if (frames == kOn) mixer.setKills(dsp::KillEq::kLow);
        if (frames == kOff) mixer.setKills(0);
    });
    mixer.stop();
    float jump = 0.0f, peak = 0.0f;
    for (size_t i = static_cast<size_t>(2.1 * kRate); i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    for (size_t i = kOff + 9600; i < left.size(); ++i) peak = std::max(peak, std::abs(left[i]));
    CHECK(jump < 0.012f);
    CHECK(peak == doctest::Approx(0.25).epsilon(0.02));
}

TEST_CASE("mixer: ducking dips the other slots on the kick and lets them back")
{
    std::vector<float> kicks(static_cast<size_t>(10 * kRate), 0.0f);
    for (int beat = 0; beat < 20; ++beat)  // a 60 Hz thump of 60 ms every 0.5 s
        for (size_t f = 0; f < 2880; ++f)
            kicks[static_cast<size_t>(beat) * 24000 + f] = static_cast<float>(0.2 * std::sin(2.0 * std::numbers::pi * 60.0 * static_cast<double>(f) / kRate));
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setDucking(true);
    mixer.setDrums(0, true);
    mixer.setGain(0, 0.5f);
    Mixer::Setup setup;
    setup.slots[0] = part(kicks);
    setup.slots[1] = part(sine(2000.0, 0.2, 10.0));
    mixer.start(std::move(setup));
    const auto left = play(mixer, 5.5);
    mixer.stop();
    const auto tone = [&](double from, double to) {  // the 2 kHz part, without the thump
        double s = 0.0, c = 0.0;
        const auto a = static_cast<size_t>(from * kRate), b = static_cast<size_t>(to * kRate);
        for (size_t i = a; i < b; ++i) {
            const double w = 2.0 * std::numbers::pi * 2000.0 * static_cast<double>(i) / kRate;
            s += left[i] * std::sin(w);
            c += left[i] * std::cos(w);
        }
        return 2.0 * std::sqrt(s * s + c * c) / static_cast<double>(b - a);
    };
    CHECK(tone(4.02, 4.06) < 0.12);
    CHECK(tone(4.42, 4.49) > 0.16);
}

TEST_CASE("mixer: a slot fades in while another fades out, over 2 bars, without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 14.0));
    setup.slots[1] = part(sine(100.0, 0.25, 14.0));
    mixer.setMove(0, {dsp::Move::Kind::Out, false, 4.0, 12.0});
    mixer.setMove(1, {dsp::Move::Kind::In, false, 4.0, 12.0});
    mixer.setGain(1, 0.0f);  // heard alone: the one that goes out
    mixer.start(std::move(setup));
    const auto left = play(mixer, 9.5);  // beat 4 at 4 s, beat 12 at 8 s
    mixer.stop();
    const auto peak = [&](double from, double to) {
        float m = 0.0f;
        for (auto i = static_cast<size_t>(from * kRate); i < static_cast<size_t>(to * kRate); ++i) m = std::max(m, std::abs(left[i]));
        return m;
    };
    CHECK(peak(3.0, 3.9) == doctest::Approx(0.25).epsilon(0.02));
    CHECK(peak(5.98, 6.02) == doctest::Approx(0.25 * 0.7071).epsilon(0.03));
    CHECK(peak(8.1, 9.4) < 0.001f);
    float jump = 0.0f;
    for (size_t i = static_cast<size_t>(2.1 * kRate); i < left.size(); ++i) jump = std::max(jump, std::abs(left[i] - left[i - 1]));
    CHECK(jump < 0.005f);
}

TEST_CASE("mixer: swaps land on lines of several bars when asked to")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setSwapBars(4);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 10.0));
    mixer.start(std::move(setup));
    double lands = std::nan("");
    play(mixer, 3.2, [&](size_t frames) {
        if (frames == 563 * kBlock) mixer.swap(0, part(sine(100.0, 0.1, 10.0)));
        if (frames > 570 * kBlock) lands = mixer.pendingSwapBeat(0);
    });
    mixer.stop();
    CHECK(lands == 16.0);
}

TEST_CASE("mixer: echo out: a part swapped on the bar line rings out over a bar, without a click")
{
    for (const bool echo : {true, false}) {
        CAPTURE(echo);
        Mixer mixer;
        mixer.prepare(kRate, kBlock);
        mixer.setClicks(false);
        mixer.setEchoOut(0, echo);
        Mixer::Setup setup;
        setup.slots[0] = part(sine(100.0, 0.25, 12.0));
        mixer.start(std::move(setup));
        constexpr size_t kAskAt = 488 * kBlock;  // lands on beat 4
        const auto left = play(mixer, 9.0, [&](size_t frames) {
            if (frames == kAskAt) mixer.swap(0, part(std::vector<float>(static_cast<size_t>(12.0 * kRate), 0.0f)));  // silence
        });
        const auto status = mixer.status();
        mixer.stop();
        constexpr size_t kBar = 8 * 24000 + 104, kBeat = 24000;
        if (echo) {
            CHECK(level(left, kBar, kBar + kBeat / 2) > 0.1f);                          // the first repeat
            CHECK(level(left, kBar + 3 * kBeat / 2, kBar + 2 * kBeat) < level(left, kBar, kBar + kBeat / 2));  // quieter
        } else {
            CHECK(level(left, kBar + 4800, kBar + kBeat) < 1e-3f);  // after the low cut settles
        }
        CHECK(level(left, kBar + 4 * kBeat + 480, kBar + 6 * kBeat) < 1e-3f);  // gone a bar after the cut
        CHECK(largestJump(left) < 0.01f);
        CHECK(status.underruns == 0);
    }
}

namespace {

double rmsOf(const std::vector<float>& x, size_t from, size_t to)
{
    double sum = 0.0;
    for (size_t i = from; i < to; ++i) sum += static_cast<double>(x[i]) * x[i];
    return std::sqrt(sum / static_cast<double>(to - from));
}

float biggestJump(const std::vector<float>& x)
{
    float jump = 0.0f;
    for (size_t i = 1; i < x.size(); ++i) jump = std::max(jump, std::abs(x[i] - x[i - 1]));
    return jump;
}

}  // namespace

TEST_CASE("mixer: a blended slot crossfades over a beat that ends on the bar line, at an even loudness")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setBlend(0, 1.0);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 12.0));
    mixer.start(std::move(setup));
    constexpr size_t kAskAt = 488 * kBlock;  // master beat 1.2: lands on beat 4
    double pendingBeat = 0.0;
    const auto left = play(mixer, 5.0, [&](size_t frames) {
        if (frames == kAskAt) CHECK(mixer.swap(0, part(sine(150.0, 0.25, 12.0))));
        if (frames == kAskAt + 20 * kBlock) pendingBeat = mixer.pendingSwapBeat(0);
    });
    mixer.stop();
    CHECK(pendingBeat == 4.0);

    constexpr size_t kBar = 8 * 24000 + 104, kBeat = 24000, kWindow = 4800;  // 100 ms: whole cycles of both and of their difference
    const double steady = 0.25 / std::sqrt(2.0);
    CHECK(rmsOf(left, kBar - 2 * kBeat, kBar - kBeat) == doctest::Approx(steady).epsilon(0.02));  // the old part alone
    CHECK(rmsOf(left, kBar, kBar + kBeat) == doctest::Approx(steady).epsilon(0.02));              // the new part alone
    for (size_t at = kBar - kBeat; at + kWindow <= kBar; at += kWindow) {  // through the blend: no dip, no bump
        CAPTURE(at);
        CHECK(rmsOf(left, at, at + kWindow) == doctest::Approx(steady).epsilon(0.06));
    }
    // Halfway, both are heard: the sum of two sines at 1/sqrt(2) each peaks above either alone.
    float peak = 0.0f;
    for (size_t i = kBar - kBeat / 2 - kWindow; i < kBar - kBeat / 2 + kWindow; ++i) peak = std::max(peak, std::abs(left[i]));
    CHECK(peak > 0.3f);
    CHECK(biggestJump(left) < 0.01f);
}

TEST_CASE("mixer: a blended swap asked for just before the bar still lands on it, with a shorter blend")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setBlend(0, 1.0);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 12.0));
    mixer.start(std::move(setup));
    constexpr size_t kAskAt = 690 * kBlock;  // master beat 3.36, about 0.4 beat before the worker reaches the bar
    double pendingBeat = 0.0;
    const auto left = play(mixer, 5.0, [&](size_t frames) {
        if (frames == kAskAt) CHECK(mixer.swap(0, part(sine(100.0, 0.5, 12.0))));
        if (frames == kAskAt + 4 * kBlock) pendingBeat = mixer.pendingSwapBeat(0);
    });
    mixer.stop();
    CHECK(pendingBeat == 4.0);  // not a bar later
    constexpr size_t kBar = 8 * 24000 + 104;
    CHECK(rmsOf(left, kBar, kBar + 24000) == doctest::Approx(0.5 / std::sqrt(2.0)).epsilon(0.02));
    CHECK(biggestJump(left) < 0.01f);
}

TEST_CASE("mixer: a swap asked for during a blend waits for it to end, without a click")
{
    Mixer mixer;
    mixer.prepare(kRate, kBlock);
    mixer.setClicks(false);
    mixer.setBlend(0, 2.0);
    Mixer::Setup setup;
    setup.slots[0] = part(sine(100.0, 0.25, 12.0));
    mixer.start(std::move(setup));
    constexpr size_t kFirst = 488 * kBlock;   // beat 1.2: blends over beats 2 to 4
    constexpr size_t kSecond = 656 * kBlock;  // beat 3.0: in the middle of that blend
    double second = 0.0;
    const auto left = play(mixer, 7.0, [&](size_t frames) {
        if (frames == kFirst) CHECK(mixer.swap(0, part(sine(150.0, 0.25, 12.0))));
        if (frames == kSecond) CHECK(mixer.swap(0, part(sine(100.0, 0.5, 12.0))));
        if (frames == kSecond + 120 * kBlock) second = mixer.pendingSwapBeat(0);
    });
    mixer.stop();
    CHECK(second == 8.0);  // the bar line after the first blend
    constexpr size_t kBar = 8 * 24000 + 104;
    CHECK(rmsOf(left, kBar, kBar + 24000) == doctest::Approx(0.25 / std::sqrt(2.0)).epsilon(0.02));  // the first one played out
    CHECK(rmsOf(left, kBar + 4 * 24000, kBar + 5 * 24000) == doctest::Approx(0.5 / std::sqrt(2.0)).epsilon(0.02));
    CHECK(biggestJump(left) < 0.015f);
}
