#pragma once

// Realtime guard: catches heap use on the audio thread in debug builds.
//
// Engine rule: nothing in the audio callback allocates, locks, logs, reads files
// or calls the OS. Wrap every audio callback body in a ScopedRealtime:
//
//     void audioCallback(...) {
//         sinter::rt::ScopedRealtime realtime;
//         ...
//     }
//
// In debug builds (SINTER_REALTIME_GUARD=1) the global operator new/delete are
// replaced: any call while a ScopedRealtime is alive on the current thread is a
// violation. The default handler prints the call stack, then breaks into the
// debugger (or shows a message box and aborts without one).
// In release builds everything here compiles to nothing.
//
// Later: the same flag can guard lock and file wrappers via rt::checkNotRealtime().

namespace sinter::rt {

#if defined(SINTER_REALTIME_GUARD) && SINTER_REALTIME_GUARD
inline constexpr bool kGuardEnabled = true;
#else
inline constexpr bool kGuardEnabled = false;
#endif

// Called with a short description (e.g. "operator new") when the guard trips.
// The realtime flag is already cleared for this thread when the handler runs,
// so the handler itself may allocate. If it returns, execution continues.
using ViolationHandler = void (*)(const char* what);

#if defined(SINTER_REALTIME_GUARD) && SINTER_REALTIME_GUARD

// Marks the current thread as realtime for the lifetime of this object. Nests safely.
class ScopedRealtime {
public:
    ScopedRealtime() noexcept;
    ~ScopedRealtime() noexcept;
    ScopedRealtime(const ScopedRealtime&) = delete;
    ScopedRealtime& operator=(const ScopedRealtime&) = delete;

private:
    bool previous_;
};

bool isRealtimeThread() noexcept;

// Reports a violation if the current thread is inside a ScopedRealtime.
void checkNotRealtime(const char* what) noexcept;

// Replaces the handler; returns the previous one. nullptr restores the default.
// Intended for tests. Not thread-safe against concurrent violations.
ViolationHandler setViolationHandler(ViolationHandler handler) noexcept;

#else

class ScopedRealtime {
public:
    ScopedRealtime() noexcept = default;
    ScopedRealtime(const ScopedRealtime&) = delete;
    ScopedRealtime& operator=(const ScopedRealtime&) = delete;
};

inline bool isRealtimeThread() noexcept { return false; }
inline void checkNotRealtime(const char*) noexcept {}
inline ViolationHandler setViolationHandler(ViolationHandler) noexcept { return nullptr; }

#endif

} // namespace sinter::rt
