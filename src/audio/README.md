# audio

The sound device and all code that runs on the audio thread. JUCE is used here
only, and never appears in this module's public headers.

| File | What it is |
| --- | --- |
| `audio_output.h/.cpp` | `AudioOutput`: opens the default device (shared-mode WASAPI) and runs the audio callback. Currently plays a test tone. |

Every audio callback starts with `rt::ScopedRealtime` (see `common/`). Controls
reach the callback through atomics or `SpscQueue`, and every gain change is
ramped over 5-10 ms.
