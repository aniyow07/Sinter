# audio

The sound device and all code that runs on the audio thread. JUCE is used here
only, and never appears in this module's public headers.

| File | What it is |
| --- | --- |
| `realtime_source.h` | `RealtimeSource`: interface for anything that makes sound on the audio thread (`prepare` + `render`). |
| `audio_output.h/.cpp` | `AudioOutput`: opens the default device (shared-mode WASAPI) and runs the callback, which mixes every added source. |
| `audio_file.h/.cpp` | `decodeAudioFile` (WAV/FLAC/MP3/Ogg/AIFF into RAM) and `resample`. Background threads only. |
| `audio_writer.h/.cpp` | `AudioWriter`: writes a stereo WAV or FLAC file block by block (recorder, exporter). Background threads only. |
| `exporter.h/.cpp` | `Exporter`: saves N bars of a mix to a file, faster than real time, on a low-priority thread with a private `Mixer` (`startOffline()`). No file is left when cancelled or failed. |
| `player.h/.cpp` | `Player`: loads a song in the background and plays it; songs travel to and from the audio thread through `SpscQueue`. |
| `tone_generator.h/.cpp` | `ToneGenerator`: 440 Hz test tone. |
| `part_renderer.h/.cpp` | `PartRenderer`: one stem on the master beat grid, stretched to the master tempo and shifted to the master key (Signalsmith Stretch, latency compensated). Can play from any part beat (an offset), so a section can start anywhere on the grid; several renderers can share one source. Render-ahead worker only. |
| `mixer.h/.cpp` | `Mixer`: eight slots, rings and ramps made up front (a stem from any song each; empty slots cost almost nothing) locked to the master tempo and key, plus a metronome. The render worker ("Pro Audio" priority) fills one `AudioRing` per slot about 100 ms ahead; the callback reads them in step, applies ramped faders and mutes, then low-cut and true-peak limiter. Swaps land on the next bar, section changes on the next phrase line (4 or 8 bars); a slot can loop one section (a spare renderer per slot takes over at its end); `remove()` fades a slot out at once; `holdChanges()` makes changes wait, then land together on one bar line. Publishes its clock (`beatClock()`) and each slot's level (`takeSlotLevels()`) for the beat lights and meters. |
| `beat_clock.h/.cpp` | `BeatClock`: a snapshot of the mixer's clock (`Mixer::beatClock()`); `heardBeat()` gives the beat being heard at any moment, minus the limiter, device and calibration latency. For the beat lights. |
| `recorder.h/.cpp` | `Recorder`: records what the mixer plays (the limited mix, metronome left out, optionally each slot that made a sound) to WAV or FLAC. The callback only copies blocks into lock-free rings; a writer thread streams them to disk. Owned by `Mixer`. |

To add a new sound source: implement `RealtimeSource`, then `AudioOutput::addSource()` it before `open()`.

Every audio callback starts with `rt::ScopedRealtime` (see `common/`). Controls
reach the callback through atomics or `SpscQueue`, and every gain change is
ramped over 5-10 ms.
