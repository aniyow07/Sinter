# audio

The sound device and all code that runs on the audio thread. JUCE is used here
only, and never appears in this module's public headers.

| File | What it is |
| --- | --- |
| `realtime_source.h` | `RealtimeSource`: interface for anything that makes sound on the audio thread (`prepare` + `render`). |
| `audio_output.h/.cpp` | `AudioOutput`: opens the default device (shared-mode WASAPI) and runs the callback, which mixes every added source. |
| `audio_file.h/.cpp` | `decodeAudioFile` (WAV/FLAC/MP3/Ogg/AIFF into RAM) and `resample`. Background threads only. |
| `player.h/.cpp` | `Player`: loads a song in the background and plays it; songs travel to and from the audio thread through `SpscQueue`. |
| `tone_generator.h/.cpp` | `ToneGenerator`: 440 Hz test tone. |
| `part_renderer.h/.cpp` | `PartRenderer`: one stem on the master beat grid, stretched to the master tempo and shifted to the master key (Signalsmith Stretch, latency compensated). Render-ahead worker only. |
| `locked_player.h/.cpp` | `LockedPlayer`: parts from different songs locked together, plus a metronome. A worker renders about 100 ms ahead into an `AudioRing`; the callback only copies. Test bed until the 3-slot mixer. |

To add a new sound source: implement `RealtimeSource`, then `AudioOutput::addSource()` it before `open()`.

Every audio callback starts with `rt::ScopedRealtime` (see `common/`). Controls
reach the callback through atomics or `SpscQueue`, and every gain change is
ramped over 5-10 ms.
