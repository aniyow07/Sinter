# dsp

Signal-processing building blocks that run on the audio thread. Everything here
must be realtime safe: no allocation, locks, logging, file access or OS calls.

| File | What it is |
| --- | --- |
| `linear_ramp.h` | `dsp::LinearRamp`: click-free gain changes (engine rule: ramp every gain change over 5-10 ms). |

Planned (design doc): Signalsmith Stretch wrapper, drum slicer, EQ, limiter.
