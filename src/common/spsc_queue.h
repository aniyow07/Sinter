#pragma once

// SpscQueue: fixed-capacity, lock-free, single-producer / single-consumer queue.
//
// The way two threads talk in Sinter (engine rule): exactly one thread calls
// tryPush, exactly one other thread calls tryPop. Neither call allocates, locks
// or blocks, so both are safe on the audio thread.
//
//     SpscQueue<Command, 256> commands;      // UI -> audio
//     commands.tryPush(cmd);                 // UI thread; false if full
//     Command c; while (commands.tryPop(c))  // audio thread; false if empty
//
// Capacity must be a power of two. All storage lives inside the object, so
// create queues before the audio starts (never on the audio thread).

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace sinter {

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // padding from alignas is intentional (cache-line separation)
#endif

template <typename T, std::size_t Capacity>
class SpscQueue {
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(std::is_default_constructible_v<T>, "T must be default constructible");
    static_assert(std::is_nothrow_move_assignable_v<T>, "T must be nothrow move assignable");

public:
    SpscQueue() = default;
    SpscQueue(const SpscQueue&) = delete;
    SpscQueue& operator=(const SpscQueue&) = delete;

    static constexpr std::size_t capacity() noexcept { return Capacity; }

    // Producer thread only. Returns false (and leaves `value` untouched) if full.
    template <typename U>
    bool tryPush(U&& value) noexcept(std::is_nothrow_assignable_v<T&, U&&>)
    {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail - cachedHead_ == Capacity) {
            cachedHead_ = head_.load(std::memory_order_acquire);
            if (tail - cachedHead_ == Capacity) return false;
        }
        slots_[tail & kMask] = std::forward<U>(value);
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    // Consumer thread only. Returns false (and leaves `out` untouched) if empty.
    bool tryPop(T& out) noexcept
    {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        if (head == cachedTail_) {
            cachedTail_ = tail_.load(std::memory_order_acquire);
            if (head == cachedTail_) return false;
        }
        out = std::move(slots_[head & kMask]);
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    // Approximate when called while the other thread is active.
    std::size_t sizeApprox() const noexcept
    {
        return tail_.load(std::memory_order_acquire) - head_.load(std::memory_order_acquire);
    }

    bool emptyApprox() const noexcept { return sizeApprox() == 0; }

private:
    static constexpr std::size_t kMask = Capacity - 1;
    static constexpr std::size_t kCacheLine = 64;

    // Producer and consumer fields sit on separate cache lines so the two
    // threads do not slow each other down (false sharing).
    alignas(kCacheLine) std::atomic<std::size_t> tail_{0}; // written by producer
    std::size_t cachedHead_ = 0;                           // producer's copy of head_
    alignas(kCacheLine) std::atomic<std::size_t> head_{0}; // written by consumer
    std::size_t cachedTail_ = 0;                           // consumer's copy of tail_
    alignas(kCacheLine) std::array<T, Capacity> slots_{};
};

#ifdef _MSC_VER
#pragma warning(pop)
#endif

} // namespace sinter
