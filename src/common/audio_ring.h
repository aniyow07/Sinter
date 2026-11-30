#pragma once

// AudioRing: lock-free single-producer / single-consumer ring of stereo audio frames.
//
// The render-ahead worker writes, the audio thread reads. Neither call allocates, locks or
// blocks. Positions are frame counters that only grow (never wrap), so "everything written
// before frame X" is a plain number either thread can pass around.
//
//     AudioRing ring(1 << 15);                // allocates: create before the audio starts
//     ring.write(left, right, n);             // worker; writes what fits, returns frames written
//     ring.read(outLeft, outRight, n);        // audio thread; returns frames read
//
// Capacity must be a power of two.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace sinter {

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)  // padding from alignas is intentional (cache-line separation)
#endif

class AudioRing {
public:
    explicit AudioRing(std::size_t capacityFrames)
        : capacity_(capacityFrames), mask_(capacityFrames - 1), left_(capacityFrames), right_(capacityFrames)
    {
        if (capacityFrames < 2 || (capacityFrames & mask_) != 0)
            throw std::invalid_argument("AudioRing: capacity must be a power of two");
    }
    AudioRing(const AudioRing&) = delete;
    AudioRing& operator=(const AudioRing&) = delete;

    std::size_t capacity() const noexcept { return capacity_; }
    std::int64_t writePosition() const noexcept { return write_.load(std::memory_order_acquire); }
    std::int64_t readPosition() const noexcept { return read_.load(std::memory_order_acquire); }
    // Frames written and not read yet (exact for the calling side, approximate for the other).
    std::int64_t available() const noexcept { return writePosition() - readPosition(); }

    // Producer only. Writes as many frames as fit; returns that number.
    int write(const float* left, const float* right, int frames) noexcept
    {
        const std::int64_t w = write_.load(std::memory_order_relaxed);
        const std::int64_t space = static_cast<std::int64_t>(capacity_) - (w - read_.load(std::memory_order_acquire));
        const int n = static_cast<int>(std::min<std::int64_t>(frames, space));
        for (int i = 0; i < n; ++i) {
            const auto at = static_cast<std::size_t>(w + i) & mask_;
            left_[at] = left[i];
            right_[at] = right[i];
        }
        write_.store(w + n, std::memory_order_release);
        return n;
    }

    // Consumer only. Reads up to `frames`; returns how many were read.
    int read(float* left, float* right, int frames) noexcept
    {
        const std::int64_t r = read_.load(std::memory_order_relaxed);
        const int n = static_cast<int>(std::min<std::int64_t>(frames, write_.load(std::memory_order_acquire) - r));
        for (int i = 0; i < n; ++i) {
            const auto at = static_cast<std::size_t>(r + i) & mask_;
            left[i] = left_[at];
            right[i] = right_[at];
        }
        read_.store(r + n, std::memory_order_release);
        return n;
    }

    // Consumer only. Drops everything written before `position` (no-op if already past it).
    void skipTo(std::int64_t position) noexcept
    {
        const std::int64_t r = read_.load(std::memory_order_relaxed);
        const std::int64_t to = std::min(position, write_.load(std::memory_order_acquire));
        if (to > r) read_.store(to, std::memory_order_release);
    }

private:
    std::size_t capacity_;
    std::size_t mask_;
    std::vector<float> left_, right_;
    alignas(64) std::atomic<std::int64_t> write_{0};  // written by the producer
    alignas(64) std::atomic<std::int64_t> read_{0};   // written by the consumer
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

}  // namespace sinter
