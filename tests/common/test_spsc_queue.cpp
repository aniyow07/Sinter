#include "common/spsc_queue.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <thread>

using sinter::SpscQueue;

TEST_CASE("SpscQueue starts empty")
{
    SpscQueue<int, 4> q;
    int out = -1;
    CHECK(q.emptyApprox());
    CHECK_FALSE(q.tryPop(out));
    CHECK(out == -1); // untouched on failure
}

TEST_CASE("SpscQueue keeps FIFO order")
{
    SpscQueue<int, 8> q;
    for (int i = 0; i < 5; ++i) REQUIRE(q.tryPush(i));
    CHECK(q.sizeApprox() == 5);
    for (int i = 0; i < 5; ++i) {
        int out = -1;
        REQUIRE(q.tryPop(out));
        CHECK(out == i);
    }
    CHECK(q.emptyApprox());
}

TEST_CASE("SpscQueue rejects pushes when full and accepts again after a pop")
{
    SpscQueue<int, 4> q;
    for (int i = 0; i < 4; ++i) REQUIRE(q.tryPush(i));
    CHECK_FALSE(q.tryPush(99));
    CHECK(q.sizeApprox() == 4);

    int out = -1;
    REQUIRE(q.tryPop(out));
    CHECK(out == 0);
    CHECK(q.tryPush(4));

    for (int expected = 1; expected <= 4; ++expected) {
        REQUIRE(q.tryPop(out));
        CHECK(out == expected);
    }
    CHECK_FALSE(q.tryPop(out));
}

TEST_CASE("SpscQueue wraps around many times")
{
    SpscQueue<int, 4> q;
    for (int i = 0; i < 1000; ++i) {
        REQUIRE(q.tryPush(i));
        REQUIRE(q.tryPush(i + 1));
        int a = -1, b = -1;
        REQUIRE(q.tryPop(a));
        REQUIRE(q.tryPop(b));
        CHECK(a == i);
        CHECK(b == i + 1);
    }
}

TEST_CASE("SpscQueue passes 10 million items between two threads in order")
{
    constexpr std::uint64_t kCount = 10'000'000;
    static SpscQueue<std::uint64_t, 1024> q; // static: 8 KB of slots stays off the stack

    std::thread producer([] {
        for (std::uint64_t i = 0; i < kCount;) {
            if (q.tryPush(i)) ++i;
            else std::this_thread::yield();
        }
    });

    std::uint64_t expected = 0;
    std::uint64_t mismatches = 0;
    while (expected < kCount) {
        std::uint64_t value = 0;
        if (q.tryPop(value)) {
            if (value != expected) ++mismatches;
            ++expected;
        } else {
            std::this_thread::yield();
        }
    }
    producer.join();

    CHECK(mismatches == 0);
    CHECK(expected == kCount);
    CHECK(q.emptyApprox());
}
