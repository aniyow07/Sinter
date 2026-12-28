# CLAUDE.md

Sinter is a native C++20 desktop music mashup app: import any song, split it into stems on the local GPU, and jam with parts from different songs locked to one tempo and key. `README.md` has the build and model setup, `docs/DESIGN.md` the full design. The repo, CMake project, executable and C++ namespace are all `sinter`.

## Code

- One static library per `src/` folder, each with a README that lists its files. A folder's `CMakeLists.txt` says what it may depend on.
- Commit only source, configs and tests. Never commit models, stems, caches, build output, audio (except the demo clips in `site/public/audio/`), `data/` or secrets.
- Keep `docs/DESIGN.md` and the folder READMEs in sync with the code.

## Engine rules (non-negotiable)

- Nothing in the audio callback allocates, locks, logs, reads files or calls the OS (debug-build allocation guard enforces it).
- Threads talk only through lock-free SPSC queues and atomics.
- Musical events are scheduled by sample position, never wall-clock time.
- Every gain or mute change is ramped over 5-10 ms.
- Every exported model has a parity test against PyTorch before it is used in C++.

## Build (Windows, MSVC, Ninja, x64)

`powershell -File tools/build.ps1 [-Preset release] [-Target sinter_tests]` works from any PowerShell and logs to `data/logs/run.log`. The CMake presets themselves only work in the 64-bit developer shell. Use the release build for timing: debug is about 4x slower.

Tests: `build/<preset>/bin/sinter_tests.exe`. Tests that need models, golden data or songs skip themselves when those are missing.

## Python tools (`tools/`, development only, nothing ships)

Managed with uv (Python 3.12, PyTorch from the cu128 index). Do not use pip or requirements.txt.

Golden data for the C++ tests goes to `data/golden/`. The scripts read MP3s from `data/songs/`:

```
uv run --project tools tools/export/make_golden.py
uv run --project tools tools/export/parity_beat_this.py
uv run --project tools tools/export/beat_decoder.py          # after parity_beat_this.py
uv run --project tools tools/export/parity_drone.py
uv run --project tools tools/export/golden_htdemucs_6s.py
uv run --project tools --with "onnxruntime-gpu==1.23.2" tools/export/parity_songformer.py --skip-networks
```

Recipes for the setup wizard's Demucs converter (`src/convert`), after `export_htdemucs.py`; make them again whenever that export changes:

```
uv run --project tools tools/export/make_demucs_recipe.py --model htdemucs_ft
uv run --project tools tools/export/make_demucs_recipe.py --model htdemucs_6s
```

Parity tests against PyTorch (reports in `data/reports/`) and unit tests:

```
uv run --project tools tools/export/parity_roformer.py --seconds 30
uv run --project tools tools/export/parity_htdemucs.py --model htdemucs_ft --seconds 30
uv run --project tools tools/export/parity_htdemucs.py --model htdemucs_6s --seconds 30
uv run --project tools python -m unittest discover -s tools/export
uv run --project tools python -m unittest discover -s tools/accuracy
```

Accuracy test (songs in `data/songs/`, answer key `data/answers.toml`, see `tools/accuracy/answers.example.toml`): `uv run --project tools tools/accuracy/run.py`.

## Things that are easy to get wrong

- The parity reference runs on the CPU: GPU rounding alone moves htdemucs stems by -25 to -45 dB in PyTorch. Compare GPU results with a looser tolerance.
- The Python tools use `onnxruntime-gpu` 1.23.2 (CUDA 12, cuDNN from PyTorch) through `--with`; the app uses ONNX Runtime 1.32 with CUDA 13.
- RoFormer uses fused attention (`com.microsoft.MultiHeadAttention`) and must run with `SessionOptions.enable_mem_pattern = false`, or its GPU memory balloons from the second chunk.
- SongFormer's 7 networks must share one GPU memory pool (`session.use_env_allocators`), or they fill an 8 GB card and spill to RAM. Make the pool only after a model has opened on the GPU: without working CUDA, making it aborts the program.
- `tools/export/log_run.sh "<tag> <description>" <command...>` also logs a long run to `data/logs/run.log`. Do not edit it while a run uses it.
