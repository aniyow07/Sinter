// Optional hardware test: plays a song on the real sound card and compares the
// player's position with a wall clock. Set SINTER_TEST_DEVICE_FILE to a song path
// to run it; skipped otherwise (CI and normal test runs have no sound card).

#include "audio/audio_output.h"
#include "audio/player.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <thread>

using namespace sinter;

TEST_CASE("Player position advances in real time on the sound card (optional)")
{
    const char* path = std::getenv("SINTER_TEST_DEVICE_FILE");
    if (path == nullptr || *path == '\0') return;

    Player player;
    AudioOutput audio;
    audio.addSource(player);
    const std::string error = audio.open();
    REQUIRE_MESSAGE(error.empty(), error);

    const auto info = audio.deviceInfo();
    MESSAGE("device '" << info.name << "' " << info.sampleRate << " Hz, buffer " << info.bufferSize);

    player.load(path);
    while (player.isLoading()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        player.update();
    }
    player.update();
    REQUIRE_MESSAGE(player.status().state == Player::State::Ready, player.status().error);

    player.play();
    std::this_thread::sleep_for(std::chrono::milliseconds(300)); // let playback settle
    player.update();
    const double startPos = player.status().positionSeconds;
    const auto startClock = std::chrono::steady_clock::now();

    std::this_thread::sleep_for(std::chrono::seconds(10));
    player.update();
    const double played = player.status().positionSeconds - startPos;
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startClock).count();

    MESSAGE("position moved " << played << " s in " << elapsed << " s of wall clock (ratio " << played / elapsed << ")");
    audio.close();

    CHECK(played / elapsed == doctest::Approx(1.0).epsilon(0.02));
}
