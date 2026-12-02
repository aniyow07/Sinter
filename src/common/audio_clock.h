#pragma once

// AudioClock: the audio thread publishes "frame N of this playback started at time T"; any
// thread reads it to work out what is being heard right now, between callbacks.
//
// One writer (the audio thread), any number of readers. A sequence lock made of atomics only:
// the writer never waits and never allocates; a reader retries the rare read that overlapped a
// write. Times are steady_clock nanoseconds (QueryPerformanceCounter on Windows, no system call).

#include <atomic>
#include <chrono>
#include <cstdint>

namespace sinter {

class AudioClock {
public:
    struct Reading {
        std::int64_t frames = 0;  // frames handed to the device before the latest block
        std::int64_t nanos = 0;   // when that block was handed over (steady_clock)
        bool valid = false;       // false until the first publish()
    };

    static std::int64_t nowNanos() noexcept
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // Audio thread only.
    void publish(std::int64_t frames, std::int64_t nanos) noexcept
    {
        const std::uint64_t seq = seq_.load(std::memory_order_relaxed);
        seq_.store(seq + 1, std::memory_order_relaxed);  // odd: writing
        std::atomic_thread_fence(std::memory_order_release);
        frames_.store(frames, std::memory_order_relaxed);
        nanos_.store(nanos, std::memory_order_relaxed);
        seq_.store(seq + 2, std::memory_order_release);  // even: done
    }

    // Any thread.
    Reading read() const noexcept
    {
        for (;;) {
            const std::uint64_t before = seq_.load(std::memory_order_acquire);
            if (before & 1u) continue;  // a write is in progress (it takes nanoseconds)
            Reading r;
            r.frames = frames_.load(std::memory_order_relaxed);
            r.nanos = nanos_.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) == before) {
                r.valid = before != 0;
                return r;
            }
        }
    }

private:
    std::atomic<std::uint64_t> seq_{0};
    std::atomic<std::int64_t> frames_{0};
    std::atomic<std::int64_t> nanos_{0};
};

}  // namespace sinter
