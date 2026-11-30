// AudioRing: stereo SPSC ring with growing frame positions.

#include "common/audio_ring.h"

#include <doctest/doctest.h>

#include <thread>
#include <vector>

using namespace sinter;

TEST_CASE("audio ring: write what fits, read it back in order, skip ahead")
{
    AudioRing ring(8);
    const float l[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, r[] = {-1, -2, -3, -4, -5, -6, -7, -8, -9, -10};
    CHECK(ring.write(l, r, 10) == 8);  // full at 8
    CHECK(ring.available() == 8);
    float a[4], b[4];
    CHECK(ring.read(a, b, 3) == 3);
    CHECK(a[0] == 1);
    CHECK(b[2] == -3);
    CHECK(ring.write(l + 8, r + 8, 2) == 2);  // wraps around
    ring.skipTo(7);                           // drop frames 3..6
    CHECK(ring.read(a, b, 4) == 3);
    CHECK(a[0] == 8);
    CHECK(a[2] == 10);
    CHECK(ring.readPosition() == 10);
    ring.skipTo(100);  // never past what was written
    CHECK(ring.readPosition() == 10);
    CHECK_THROWS(AudioRing(6));
}

TEST_CASE("audio ring: two threads, nothing lost or reordered")
{
    AudioRing ring(256);
    constexpr int kTotal = 200000;
    std::thread producer([&] {
        std::vector<float> l(37), r(37);
        for (int next = 0; next < kTotal;) {
            const int n = std::min(37, kTotal - next);
            for (int i = 0; i < n; ++i) l[static_cast<size_t>(i)] = r[static_cast<size_t>(i)] = static_cast<float>(next + i);
            next += ring.write(l.data(), r.data(), n);
        }
    });
    std::vector<float> a(53), b(53);
    int expected = 0;
    bool ordered = true;
    while (expected < kTotal) {
        const int n = ring.read(a.data(), b.data(), 53);
        for (int i = 0; i < n; ++i)
            ordered = ordered && a[static_cast<size_t>(i)] == static_cast<float>(expected + i) && b[static_cast<size_t>(i)] == a[static_cast<size_t>(i)];
        expected += n;
    }
    producer.join();
    CHECK(ordered);
}
