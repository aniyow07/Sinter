# analysis

Musical analysis of a song, run once at import (see `docs/DESIGN.md`, Analysis pipeline).
Background threads only.

| File | What it is |
| --- | --- |
| `beat_tracker.h/.cpp` | Beat This! host code (C++ port of `tools/export/beat_this_host.py`): log-mel spectrogram, 1500-frame chunks, peak picking, Beat 1 snapped to beats. Takes the network as a function, so it is testable without a model. |
| `beat_model.h/.cpp` | `BeatModel`: the Beat This! ONNX network (`models/beat_this_final0.onnx`) behind that function. |

Golden data for the tests: `uv run --project tools tools/export/parity_beat_this.py` (writes `data/golden/beats/`).
