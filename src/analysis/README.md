# analysis

Musical analysis of a song, run once at import (see `docs/DESIGN.md`, Analysis pipeline).
Background threads only.

| File | What it is |
| --- | --- |
| `beat_tracker.h/.cpp` | Beat This! host code (C++ port of `tools/export/beat_this_host.py`): log-mel spectrogram, 1500-frame chunks, peak picking, Beat 1 snapped to beats. Takes the network as a function, so it is testable without a model. |
| `beat_model.h/.cpp` | `BeatModel`: the Beat This! ONNX network (`models/beat_this_final0.onnx`) behind that function. |
| `key_detector.h/.cpp` | drone host code (C++ port of `tools/export/drone_host.py`): tuning from STFT peaks, constant-Q transform tuned to the semitone, softmax over 24 keys. |
| `key_model.h/.cpp` | `KeyModel`: the drone ONNX network (`models/drone_v2.onnx`, CPU). |

Golden data for the tests: `uv run --project tools tools/export/parity_beat_this.py` (writes `data/golden/beats/`) and `uv run --project tools tools/export/parity_drone.py` (writes `data/golden/key/`, copies `models/drone_v2.onnx`).
