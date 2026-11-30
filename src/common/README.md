# common

Small building blocks shared by every module. No third-party dependencies.

| File | What it is |
| --- | --- |
| `realtime_guard.h` | `rt::ScopedRealtime`: wrap every audio callback in it. In debug builds any heap allocation or free inside it stops the app with a call stack. |
| `spsc_queue.h` | `SpscQueue<T, N>`: lock-free queue from exactly one thread to exactly one other. The only way threads pass messages. |

Rules for code that runs on the audio thread are in `CLAUDE.md` ("Engine rules").
