// LockedPlayer: the render-ahead worker fills the ring, the audio thread (played here by the
// test) only copies. Clicks must sit on the master grid after a bar of count-in.

#include "audio/locked_player.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using namespace sinter;

TEST_CASE("locked player: count-in bar, then Beat 1 on master beat 0, no underruns")
{
    constexpr double rate = 48000.0;
    constexpr int block = 256;
    LockedPlayer player;
    player.prepare(rate, block);

    // One silent part (only the clicks are heard), 120 BPM.
    PartSource silent;
    silent.channels = {std::vector<float>(static_cast<size_t>(rate * 10), 0.0f)};
    silent.sampleRate = 44100.0;
    std::vector<double> beats;
    for (int i = 0; i < 20; ++i) beats.push_back(0.5 * i);
    silent.warp = dsp::BeatWarp(beats, 0);
    LockedPlayer::Setup setup;
    setup.parts.push_back(std::move(silent));
    setup.masterBpm = 120.0;
    player.start(std::move(setup));

    // Play as the audio thread would, faster than real time but waiting for the worker.
    std::vector<float> left, right;
    std::vector<float> l(block), r(block);
    while (left.size() < static_cast<size_t>(rate * 3.2)) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        float* out[] = {l.data(), r.data()};
        const double before = player.status().masterBeat;
        player.render(out, 2, block);
        if (player.status().masterBeat != before) {  // a block was read (else not primed yet)
            left.insert(left.end(), l.begin(), l.end());
            right.insert(right.end(), r.begin(), r.end());
        }
        std::this_thread::sleep_for(std::chrono::microseconds(1500));
    }
    const auto status = player.status();
    player.stop();
    CHECK(status.underruns == 0);
    CHECK(status.playing);

    // Clicks start every 0.5 s from frame 0 (master beat -4). Beat 1 (loud) at beats -4 and 0.
    auto peak = [&](double seconds) {
        float m = 0.0f;
        const auto at = static_cast<size_t>(seconds * rate);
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
    CHECK(left == right);
}
