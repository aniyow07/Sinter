# dsp

Signal-processing building blocks. Unless a file says otherwise they run on the audio
thread and must be realtime safe: no allocation, locks, logging, file access or OS calls.

| File | What it is |
| --- | --- |
| `beat_warp.h/.cpp` | `dsp::BeatWarp`: master beat position -> song time, following the song's own beats (tempo map), with half/double time. `dsp::cleanBeats`: fixes skipped and extra beats and smooths the tempo before locking. |
| `hold_effects.h/.cpp` | `dsp::HoldEffects`: stutter (1/8 or 1/4 beat), low-pass sweep (20 kHz to 300 Hz over 2 beats) and tape stop (1 beat) on the master bus, only while a key is held; 10 ms crossfades in and out, the live mix keeps running underneath so a release lands in time. Realtime safe after `prepare()`. |
| `key_shift.h` | Key lock: semitones to fit a part to the master key (relative major/minor, smaller direction) plus the tuning difference. |
| `limiter.h/.cpp` | `dsp::Limiter`: look-ahead true-peak limiter for the master bus (-1 dBTP, 8x oversampled peak detection, 2.2 ms delay, 100 ms release). Realtime safe. |
| `linear_ramp.h` | `dsp::LinearRamp`: click-free gain changes (engine rule: ramp every gain change over 5-10 ms). |
| `low_cut.h` | `dsp::LowCut`: 30 Hz 12 dB/octave high-pass for the master bus. Realtime safe. |
| `stretcher.h/.cpp` | `dsp::Stretcher`: time-stretch and pitch-shift (Signalsmith Stretch, MIT). Render-ahead worker only, never the callback. |

Planned (design doc): drum slicer, EQ.
