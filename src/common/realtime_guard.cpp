#include "common/realtime_guard.h"

#if defined(SINTER_REALTIME_GUARD) && SINTER_REALTIME_GUARD

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <new>

#pragma comment(lib, "dbghelp.lib")

namespace sinter::rt {

namespace {

thread_local bool tInRealtime = false;

// Writes "what" plus the current call stack to the debugger output and stderr,
// and copies it into `out` for the message box.
void describeViolation(const char* what, char* out, size_t outSize)
{
    int used = std::snprintf(out, outSize,
                             "Realtime guard: %s called on the audio thread.\n\nCall stack:\n", what);

    void* frames[32];
    // Skip this function, the handler and the guard plumbing.
    const USHORT count = CaptureStackBackTrace(3, 32, frames, nullptr);

    HANDLE process = GetCurrentProcess();
    static std::atomic<bool> symbolsReady{false};
    if (!symbolsReady.exchange(true)) {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
        SymInitialize(process, nullptr, TRUE);
    }

    alignas(SYMBOL_INFO) char symbolBuffer[sizeof(SYMBOL_INFO) + 256];
    auto* symbol = reinterpret_cast<SYMBOL_INFO*>(symbolBuffer);

    for (USHORT i = 0; i < count && used > 0 && static_cast<size_t>(used) < outSize; ++i) {
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        const auto address = reinterpret_cast<DWORD64>(frames[i]);
        const char* name = SymFromAddr(process, address, nullptr, symbol) ? symbol->Name : "?";

        IMAGEHLP_LINE64 line = {};
        line.SizeOfStruct = sizeof(line);
        DWORD displacement = 0;
        if (SymGetLineFromAddr64(process, address, &displacement, &line))
            used += std::snprintf(out + used, outSize - used, "  %s  (%s:%lu)\n", name, line.FileName, line.LineNumber);
        else
            used += std::snprintf(out + used, outSize - used, "  %s\n", name);
    }

    OutputDebugStringA(out);
    std::fputs(out, stderr);
}

void defaultHandler(const char* what)
{
    static char text[8192];
    describeViolation(what, text, sizeof(text));
    if (IsDebuggerPresent()) {
        __debugbreak(); // Look at the call stack window: the caller is the culprit.
        return;
    }
    MessageBoxA(nullptr, text, "Sinter: realtime rule broken", MB_OK | MB_ICONERROR | MB_TOPMOST);
    std::abort();
}

std::atomic<ViolationHandler> gHandler{&defaultHandler};

void reportViolation(const char* what) noexcept
{
    // Clear the flag first so the handler (and anything it allocates) is not re-reported.
    tInRealtime = false;
    gHandler.load()(what);
    tInRealtime = true;
}

} // namespace

ScopedRealtime::ScopedRealtime() noexcept : previous_(tInRealtime) { tInRealtime = true; }
ScopedRealtime::~ScopedRealtime() noexcept { tInRealtime = previous_; }

bool isRealtimeThread() noexcept { return tInRealtime; }

void checkNotRealtime(const char* what) noexcept
{
    if (tInRealtime) reportViolation(what);
}

ViolationHandler setViolationHandler(ViolationHandler handler) noexcept
{
    return gHandler.exchange(handler != nullptr ? handler : &defaultHandler);
}

} // namespace sinter::rt

// ---------------------------------------------------------------------------
// Global operator new/delete replacements (debug builds only).
// They behave exactly like the defaults, plus the realtime check.
// ---------------------------------------------------------------------------

namespace {

void* allocate(std::size_t size)
{
    sinter::rt::checkNotRealtime("operator new");
    if (size == 0) size = 1;
    while (true) {
        if (void* p = std::malloc(size)) return p;
        std::new_handler handler = std::get_new_handler();
        if (handler == nullptr) throw std::bad_alloc();
        handler();
    }
}

void* allocateAligned(std::size_t size, std::align_val_t alignment)
{
    sinter::rt::checkNotRealtime("operator new (aligned)");
    if (size == 0) size = 1;
    while (true) {
        if (void* p = _aligned_malloc(size, static_cast<std::size_t>(alignment))) return p;
        std::new_handler handler = std::get_new_handler();
        if (handler == nullptr) throw std::bad_alloc();
        handler();
    }
}

void release(void* p) noexcept
{
    if (p == nullptr) return;
    sinter::rt::checkNotRealtime("operator delete");
    std::free(p);
}

void releaseAligned(void* p) noexcept
{
    if (p == nullptr) return;
    sinter::rt::checkNotRealtime("operator delete (aligned)");
    _aligned_free(p);
}

} // namespace

void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    try { return allocate(size); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    try { return allocate(size); } catch (...) { return nullptr; }
}
void* operator new(std::size_t size, std::align_val_t al) { return allocateAligned(size, al); }
void* operator new[](std::size_t size, std::align_val_t al) { return allocateAligned(size, al); }
void* operator new(std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept
{
    try { return allocateAligned(size, al); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept
{
    try { return allocateAligned(size, al); } catch (...) { return nullptr; }
}

void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete(void* p, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete[](void* p, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { releaseAligned(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { releaseAligned(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { releaseAligned(p); }

#endif // SINTER_REALTIME_GUARD
