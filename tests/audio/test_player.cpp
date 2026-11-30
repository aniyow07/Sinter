// Player tests without a sound card: the test calls render() itself, standing in
// for the audio thread, and update() standing in for the UI frame loop.

#include "audio/player.h"
#include "common/realtime_guard.h"
#include "support/wav_writer.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <thread>

using namespace sinter;

namespace {

constexpr int kRate = 48000;
constexpr int kBlock = 480; // 10 ms

struct Output {
    std::vector<float> left = std::vector<float>(kBlock), right = std::vector<float>(kBlock);
    float* channels[2] = {left.data(), right.data()};
};

// render() must never allocate: run it under the realtime guard and count violations.
int gRealtimeViolations = 0;
void countViolation(const char*) { ++gRealtimeViolations; }

// Renders `blocks` blocks; returns every left-channel sample.
std::vector<float> renderBlocks(Player& player, int blocks)
{
    std::vector<float> all;
    Output out;
    for (int b = 0; b < blocks; ++b) {
        std::fill(out.left.begin(), out.left.end(), 0.0f);
        std::fill(out.right.begin(), out.right.end(), 0.0f);
        {
            const auto previous = rt::setViolationHandler(&countViolation);
            {
                rt::ScopedRealtime realtime;
                player.render(out.channels, 2, kBlock);
            }
            rt::setViolationHandler(previous);
        }
        all.insert(all.end(), out.left.begin(), out.left.end());
        player.update();
    }
    return all;
}

void waitForLoad(Player& player)
{
    for (int i = 0; i < 500 && player.isLoading(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        player.update();
    }
    player.update(); // sends the loaded song to the "audio thread"
}

float biggestJump(const std::vector<float>& s)
{
    float worst = 0.0f;
    for (size_t i = 1; i < s.size(); ++i) worst = std::max(worst, std::fabs(s[i] - s[i - 1]));
    return worst;
}

float peak(const std::vector<float>& s, size_t from, size_t to)
{
    float p = 0.0f;
    for (size_t i = from; i < std::min(to, s.size()); ++i) p = std::max(p, std::fabs(s[i]));
    return p;
}

} // namespace

TEST_CASE("Player loads a song, plays it, pauses and stops without clicks")
{
    // A constant 0.5 "DC" song makes clicks easy to see: any jump > one ramp step is a click.
    test::TempFile file("player_dc.wav");
    test::writeWav16(file.path(), kRate, {std::vector<float>(kRate * 2, 0.5f)});

    Player player;
    player.prepare(kRate, kBlock);
    player.load(file.utf8());
    waitForLoad(player);

    auto status = player.status();
    REQUIRE_MESSAGE(status.state == Player::State::Ready, status.error);
    CHECK(status.fileName == "sinter_test_player_dc.wav");
    CHECK(status.durationSeconds == doctest::Approx(2.0));
    CHECK_FALSE(status.playing);

    CHECK(peak(renderBlocks(player, 3), 0, 3 * kBlock) == 0.0f); // silent until play

    player.play();
    auto playing = renderBlocks(player, 20); // 200 ms
    CHECK(player.status().playing);
    CHECK(peak(playing, 10 * kBlock, 20 * kBlock) == doctest::Approx(0.5f).epsilon(0.001));
    CHECK(biggestJump(playing) <= 0.5f / 480.0f + 1e-4f); // fade in, no click
    CHECK(player.status().positionSeconds == doctest::Approx(0.2).epsilon(0.01));

    player.pause();
    auto paused = renderBlocks(player, 5);
    CHECK(biggestJump(paused) <= 0.5f / 480.0f + 1e-4f); // fade out, no click
    CHECK(peak(paused, 2 * kBlock, 5 * kBlock) == 0.0f);
    const double pausedAt = player.status().positionSeconds;
    renderBlocks(player, 5);
    CHECK(player.status().positionSeconds == pausedAt); // position holds while paused

    player.stop();
    renderBlocks(player, 2);
    CHECK(player.status().positionSeconds == 0.0);

    CHECK(gRealtimeViolations == 0); // render() never touched the heap
}

TEST_CASE("Player swaps to a new song while playing, with a fade and no click")
{
    test::TempFile first("player_first.wav"), second("player_second.wav");
    test::writeWav16(first.path(), kRate, {std::vector<float>(kRate * 2, 0.5f)});
    test::writeWav16(second.path(), kRate, {std::vector<float>(kRate * 2, -0.5f)});

    Player player;
    player.prepare(kRate, kBlock);
    player.load(first.utf8());
    waitForLoad(player);
    player.play();
    renderBlocks(player, 10);

    player.load(second.utf8());
    waitForLoad(player);
    auto swap = renderBlocks(player, 10);

    CHECK(player.status().fileName == "sinter_test_player_second.wav");
    CHECK(player.status().playing); // keeps playing with the new song
    CHECK(swap.back() == doctest::Approx(-0.5f).epsilon(0.001));
    CHECK(biggestJump(swap) <= 0.5f / 480.0f + 1e-4f);
    CHECK(gRealtimeViolations == 0); // the old song was handed back, not freed in render()
}

TEST_CASE("Player converts a 44.1 kHz file to the device rate")
{
    test::TempFile file("player_441.wav");
    test::writeWav16(file.path(), 44100, {test::sine(440, 44100, 44100)});

    Player player;
    player.prepare(kRate, kBlock);
    player.load(file.utf8());
    waitForLoad(player);
    CHECK(player.status().durationSeconds == doctest::Approx(1.0).epsilon(0.001));
}

TEST_CASE("Player reports a bad file and keeps no song")
{
    Player player;
    player.prepare(kRate, kBlock);
    player.load("C:/definitely/not/here.mp3");
    waitForLoad(player);
    CHECK(player.status().state == Player::State::Failed);
    CHECK_FALSE(player.status().error.empty());
}

TEST_CASE("Player seeks while playing (fade, no click) and while paused")
{
    test::TempFile file("player_seek.wav");
    test::writeWav16(file.path(), kRate, {std::vector<float>(kRate * 4, 0.5f)});

    Player player;
    player.prepare(kRate, kBlock);
    player.load(file.utf8());
    waitForLoad(player);
    player.play();
    renderBlocks(player, 10); // 0.1 s in

    player.seek(2.0);
    auto jump = renderBlocks(player, 10);
    CHECK(biggestJump(jump) <= 0.5f / 480.0f + 1e-4f); // faded out and back in
    CHECK(player.status().playing);
    // Fade-out (~10 ms) + jump + 10 blocks of playback: just under 2.1 s.
    CHECK(player.status().positionSeconds == doctest::Approx(2.09).epsilon(0.01));

    player.pause();
    renderBlocks(player, 3);
    player.seek(1.0);
    renderBlocks(player, 2);
    CHECK(player.status().positionSeconds == doctest::Approx(1.0));
    CHECK_FALSE(player.status().playing);

    player.seek(99.0); // past the end: clamps to the end
    renderBlocks(player, 2);
    CHECK(player.status().positionSeconds == doctest::Approx(4.0));
    CHECK(gRealtimeViolations == 0);
}

TEST_CASE("addClicks puts a click at each beat, louder on Beat 1")
{
    sinter::AudioData audio;
    audio.sampleRate = 8000.0;
    audio.channels.assign(2, std::vector<float>(16000, 0.0f));
    const std::vector<sinter::Player::Click> clicks = {{0.5, false}, {1.5, true}, {1.999, false}};  // last one cut off
    sinter::addClicks(audio, clicks);

    auto peak = [&](size_t from, size_t to) {
        float m = 0.0f;
        for (size_t i = from; i < to; ++i) m = std::max(m, std::abs(audio.channels[0][i]));
        return m;
    };
    CHECK(peak(0, 4000) == 0.0f);
    CHECK(peak(4000, 4240) > 0.05f);
    CHECK(peak(4960, 12000) == 0.0f);
    CHECK(peak(12000, 12240) > peak(4000, 4240));
    CHECK(audio.channels[1] == audio.channels[0]);
}

TEST_CASE("addKeyTone adds a quiet chord through the whole song")
{
    sinter::AudioData audio;
    audio.sampleRate = 8000.0;
    audio.channels.assign(2, std::vector<float>(8000, 0.0f));
    sinter::addKeyTone(audio, 19, 0.0);  // A minor: A3 220 Hz, C4, E4
    float peak = 0.0f;
    double cross = 0.0;  // correlation with A3 shows the root is there
    for (size_t i = 0; i < 8000; ++i) {
        peak = std::max(peak, std::abs(audio.channels[0][i]));
        cross += audio.channels[0][i] * std::sin(6.283185307179586 * 220.0 * static_cast<double>(i) / 8000.0);
    }
    CHECK(peak > 0.05f);
    CHECK(peak < 0.25f);
    CHECK(audio.channels[0][0] == 0.0f);  // faded in
    CHECK(cross / 8000.0 > 0.02);
    CHECK(audio.channels[1] == audio.channels[0]);
}
