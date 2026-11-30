# dsp

Signal-processing building blocks. Unless a file says otherwise they run on the audio
thread and must be realtime safe: no allocation, locks, logging, file access or OS calls.

| File | What it is |
| --- | --- |
| `beat_warp.h/.cpp` | `dsp::BeatWarp`: master beat position -> song time, following the song's own beats (tempo map), with half/double time. `dsp::cleanBeats`: fixes skipped and extra beats and smooths the tempo before locking. |
| `key_shift.h` | Key lock: semitones to fit a part to the master key (relative major/minor, smaller direction) plus the tuning difference. |
| `linear_ramp.h` | `dsp::LinearRamp`: click-free gain changes (engine rule: ramp every gain change over 5-10 ms). |
| `stretcher.h/.cpp` | `dsp::Stretcher`: time-stretch and pitch-shift (Signalsmith Stretch, MIT). Render-ahead worker only, never the callback. |

Planned (design doc): drum slicer, EQ, limiter.
