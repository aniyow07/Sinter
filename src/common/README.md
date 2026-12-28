# common

Small building blocks shared by every module. No third-party dependencies.

| File | What it is |
| --- | --- |
| `realtime_guard.h` | `rt::ScopedRealtime`: wrap every audio callback in it. In debug builds any heap allocation or free inside it stops the app with a call stack. |
| `spsc_queue.h` | `SpscQueue<T, N>`: lock-free queue from exactly one thread to exactly one other. The only way threads pass messages. |
| `app_files.h/.cpp` | `findAppFiles`: the models and fonts, next to the program when installed, else in the source tree. |
| `audio_clock.h` | `AudioClock`: the audio thread publishes how many frames it has played and when (a sequence lock of atomics); other threads read it to follow playback between callbacks. |
| `audio_ring.h` | `AudioRing`: lock-free stereo audio ring from one thread to one other (render-ahead worker -> audio thread), positions as growing frame counts. |

Rules for code that runs on the audio thread are in `docs/DESIGN.md` ("Audio engine rules").
