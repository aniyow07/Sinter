# analysis

Musical analysis of a song, run once at import (see `docs/DESIGN.md`, Analysis pipeline).
Background threads only.

| File | What it is |
| --- | --- |
| `beat_tracker.h/.cpp` | Beat This! host code (C++ port of `tools/export/beat_this_host.py`): log-mel spectrogram, 1500-frame chunks, beats from the bar decoder (or peak picking with Beat 1 snapped to beats, for the parity tests), `beatQuality` for the "check this song" warning. Takes the network as a function, so it is testable without a model. |
| `beat_decoder.h/.cpp` | Bar decoder (C++ port of `tools/export/beat_decoder.py`, exact match on the golden songs): bar-pointer Viterbi with 3 or 4 beats per bar, beatless gaps filled, short bars kept, sub-frame timing. |
| `beat_model.h/.cpp` | `BeatModel`: the Beat This! ONNX network (`models/beat_this_final0.onnx`) behind that function. |
| `features.h/.cpp` | Stem features for the map and suggestions: power in 8 frequency bands every 0.5 s (`measureFeatures`), summed over any time range into energy (dB) and band balance (`summarize`), so section fixes never make them stale. No model. |
| `fit_score.h/.cpp` | Fit score of a part against the master song and the mix: tempo (stretch), key (shift and circle of fifths, left out for drums), energy (intensity within its song), frequency clash. Hand-set weights. No model. |
| `key_detector.h/.cpp` | drone host code (C++ port of `tools/export/drone_host.py`): tuning from STFT peaks, constant-Q transform tuned to the semitone, softmax over 24 keys. |
| `key_model.h/.cpp` | `KeyModel`: the drone ONNX network (`models/drone_v2.onnx`, CPU). |
| `section_finder.h/.cpp` | SongFormer host code (C++ port of `tools/export/songformer_host.py`): 420 s windows, 30 s pieces, front end in chunks, peak picking, infer.py's rules; `snapToBars` moves each boundary to the nearest Beat 1. Takes the networks as functions. |
| `section_model.h/.cpp` | `SectionModel`: SongFormer's 7 ONNX networks (`models/songformer_*.onnx`) on one shared GPU memory pool (about 4.3 GB while open; open it per song). |

Golden data for the tests: `uv run --project tools tools/export/parity_beat_this.py` (writes `data/golden/beats/`) and `uv run --project tools tools/export/parity_drone.py` (writes `data/golden/key/`, copies `models/drone_v2.onnx`) and `uv run --project tools --with "onnxruntime-gpu==1.23.2" tools/export/parity_songformer.py --skip-networks` (writes `data/golden/sections/`).

Sections from the app's own decode can differ slightly from the Python golden data on a real MP3: JUCE keeps the MP3 encoder delay (1105 samples) that librosa drops, and its resampler is not soxr. On four test songs the boundaries match within one frame (0.12 s), but a few borderline labels flip (verse / pre-chorus, chorus / inst) and one song gains a boundary. The networks themselves match Python within 4e-6 on the same input.
