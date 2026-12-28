# dsp

Signal-processing building blocks. Unless a file says otherwise they run on the audio
thread and must be realtime safe: no allocation, locks, logging, file access or OS calls.

| File | What it is |
| --- | --- |
| `beat_warp.h/.cpp` | `dsp::BeatWarp`: master beat position -> song time, following the song's own beats (tempo map), with half/double time. `dsp::cleanBeats`: fixes skipped and extra beats and smooths the tempo before locking. |
| `hold_effects.h/.cpp` | `dsp::HoldEffects`: runs the hold-to-play effects on the master bus, any of them together; 10 ms fades, and the live mix keeps running underneath so a release lands in time. The list of effects (names, keys, help) is here. |
| `effects/` | One file per effect (`dsp::Effect`), plus what they share: `history.h` (the past), `slice_loop.h` (repeat a slice), `svf.h` (filter, glide). Realtime safe after `prepare()`. |
| `dj_filter.h` | `dsp::DjFilter`: one knob on the mix: low-pass to the left, high-pass to the right, untouched in the middle. Realtime safe. |
| `ducker.h` | `dsp::Ducker`: the dip the other parts make on every kick. Realtime safe. |
| `echo_out.h` | `dsp::EchoOut`: a part cut off on a bar line rings out: its last half beat repeats, quieter and duller, for a bar. Used by the mixer worker for vocal switches. |
| `kill_eq.h` | `dsp::KillEq`: takes the lows, mids or highs out of the mix. Realtime safe. |
| `key_shift.h` | Key lock: semitones to fit a part to the master key (relative major/minor, smaller direction) plus the tuning difference. |
| `limiter.h/.cpp` | `dsp::Limiter`: look-ahead true-peak limiter for the master bus (-1 dBTP, 8x oversampled peak detection, 2.2 ms delay, 100 ms release). Realtime safe. |
| `linear_ramp.h` | `dsp::LinearRamp`: click-free gain changes (engine rule: ramp every gain change over 5-10 ms). |
| `loudness.h/.cpp` | How loud a stem sounds (BS.1770 LUFS) and the gain that matches it to the others. Background threads only. |
| `low_cut.h` | `dsp::LowCut`: 30 Hz 12 dB/octave high-pass for the master bus. Realtime safe. |
| `slot_shaper.h` | `dsp::SlotShaper`: room between parts that play together: thinner lows, taking turns by bars. Realtime safe. |
| `stretcher.h/.cpp` | `dsp::Stretcher`: time-stretch and pitch-shift (Signalsmith Stretch, MIT). Render-ahead worker only, never the callback. |
