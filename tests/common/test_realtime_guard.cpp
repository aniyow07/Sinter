#include "common/realtime_guard.h"

#include <doctest/doctest.h>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace rt = sinter::rt;

namespace {

int gViolations = 0;
void countViolation(const char*) { ++gViolations; }

// Stores pointers so the compiler cannot optimise the allocations away.
void* volatile gSink = nullptr;

// Installs the counting handler for one test and restores the default after.
struct CountingHandler {
    rt::ViolationHandler previous;
    CountingHandler() : previous(rt::setViolationHandler(&countViolation)) { gViolations = 0; }
    ~CountingHandler() { rt::setViolationHandler(previous); }
};

} // namespace

TEST_CASE("realtime guard: allocation outside a realtime scope is fine")
{
    if (!rt::kGuardEnabled) return; // release builds: guard compiled out
    CountingHandler handler;

    auto p = std::make_unique<std::vector<int>>(100);
    gSink = p.get();
    p.reset();

    CHECK(gViolations == 0);
    CHECK_FALSE(rt::isRealtimeThread());
}

TEST_CASE("realtime guard: new and delete inside a realtime scope are reported")
{
    if (!rt::kGuardEnabled) return;
    CountingHandler handler;

    {
        rt::ScopedRealtime realtime;
        int* p = new int(42);
        gSink = p;
        delete p;
    }

    CHECK(gViolations == 2); // one new, one delete
    CHECK_FALSE(rt::isRealtimeThread());
}

TEST_CASE("realtime guard: array and aligned allocations are reported too")
{
    if (!rt::kGuardEnabled) return;
    CountingHandler handler;

    struct alignas(64) Wide { float x[16]; };
    {
        rt::ScopedRealtime realtime;
        float* a = new float[8];
        gSink = a;
        delete[] a;
        Wide* w = new Wide{};
        gSink = w;
        delete w;
    }

    CHECK(gViolations == 4);
}

TEST_CASE("realtime guard: scopes nest and restore the previous state")
{
    if (!rt::kGuardEnabled) return;

    bool insideOuter = false, insideInner = false, afterInner = false;
    CHECK_FALSE(rt::isRealtimeThread());
    {
        rt::ScopedRealtime outer;
        insideOuter = rt::isRealtimeThread();
        {
            rt::ScopedRealtime inner;
            insideInner = rt::isRealtimeThread();
        }
        afterInner = rt::isRealtimeThread();
    }
    // Checks run outside the scope: test macros may allocate.
    CHECK(insideOuter);
    CHECK(insideInner);
    CHECK(afterInner);
    CHECK_FALSE(rt::isRealtimeThread());
}

TEST_CASE("realtime guard: the flag is per thread")
{
    if (!rt::kGuardEnabled) return;

    std::atomic<int> stage{0};
    std::atomic<bool> otherThreadRealtime{true};

    // Created before the realtime scope: starting a thread allocates.
    std::thread other([&] {
        while (stage.load() != 1) std::this_thread::yield();
        otherThreadRealtime = rt::isRealtimeThread();
        stage = 2;
    });

    bool thisThreadRealtime = false;
    {
        rt::ScopedRealtime realtime;
        thisThreadRealtime = rt::isRealtimeThread();
        stage = 1;
        while (stage.load() != 2) std::this_thread::yield();
    }
    other.join();

    CHECK(thisThreadRealtime);
    CHECK_FALSE(otherThreadRealtime.load());
}
