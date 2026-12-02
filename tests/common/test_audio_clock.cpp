#include "common/audio_clock.h"

#include <doctest/doctest.h>

#include <atomic>
#include <cstdint>
#include <thread>

using sinter::AudioClock;

TEST_CASE("AudioClock: invalid until the first publish, then reads what was published")
{
    AudioClock clock;
    CHECK_FALSE(clock.read().valid);
    clock.publish(4800, 123456789);
    const auto r = clock.read();
    CHECK(r.valid);
    CHECK(r.frames == 4800);
    CHECK(r.nanos == 123456789);
}

TEST_CASE("AudioClock: a reader never sees half of a write")
{
    AudioClock clock;
    std::atomic<bool> done{false};
    std::thread writer([&] {
        for (std::int64_t i = 1; i <= 2'000'000; ++i) clock.publish(i, 3 * i);
        done.store(true);
    });
    std::int64_t torn = 0, last = 0, backwards = 0;
    while (!done.load()) {
        const auto r = clock.read();
        if (!r.valid) continue;
        if (r.nanos != 3 * r.frames) ++torn;
        if (r.frames < last) ++backwards;
        last = r.frames;
    }
    writer.join();
    CHECK(torn == 0);
    CHECK(backwards == 0);
}

TEST_CASE("AudioClock: nowNanos moves forward")
{
    const auto a = AudioClock::nowNanos();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(AudioClock::nowNanos() - a >= 1'000'000);
}
