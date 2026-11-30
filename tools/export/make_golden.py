"""Golden data for the C++ host-code tests (tests/separation/test_host_golden.cpp).

    uv run --project tools tools/export/make_golden.py

Runs the Python host code (roformer_host.py, demucs_host.py) on fixed pseudo-random
input and writes every input and output as raw little-endian float32 to
data/golden/separation/<name>.f32 (gitignored, ~150 MB). The C++ tests read the same
inputs, run the C++ port and compare. No network is involved: masks and network
outputs are random too, so this checks only the host code (STFT, layouts, iSTFT).
"""

from __future__ import annotations

import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parent))
import demucs_host  # noqa: E402
import roformer_host  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "data" / "golden" / "separation"


def audio(rng: np.random.Generator, channels: int, length: int) -> np.ndarray:
    """Music-like test signal: a few sines plus noise, peak below 1."""
    t = np.arange(length) / 44100.0
    x = np.stack([0.3 * np.sin(2 * np.pi * f * t + c) for c, f in enumerate((110.0, 440.0 * (1 + 0.01 * channels)))])
    x = x[:channels] + 0.05 * rng.standard_normal((channels, length))
    return x.astype(np.float32)


def save(name: str, array: np.ndarray) -> None:
    array = np.ascontiguousarray(array, dtype="<f4")
    array.tofile(OUT / f"{name}.f32")
    print(f"{name:24s} {str(array.shape):28s} {array.nbytes / 1e6:7.1f} MB")


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    rng = np.random.default_rng(1234)

    rcfg = roformer_host.RoformerConfig()
    chunk = audio(rng, rcfg.channels, rcfg.chunk_samples)
    features, z = roformer_host.features(chunk, rcfg)
    mask = (0.5 + 0.3 * rng.standard_normal(features.shape)).astype(np.float32)
    save("roformer_chunk", chunk)
    save("roformer_features", features)
    save("roformer_mask", mask)
    save("roformer_masked", roformer_host.apply_mask(z, mask, rcfg.chunk_samples, rcfg))

    dcfg = demucs_host.HTDemucsConfig()
    chunk = audio(rng, dcfg.channels, dcfg.segment_samples)
    mix, mag = demucs_host.network_inputs(chunk, dcfg)
    s, c, f, t = len(dcfg.sources), dcfg.channels, dcfg.freq_bins, dcfg.frames
    freq_out = (0.1 * rng.standard_normal((1, s, 2 * c, f, t))).astype(np.float32)
    time_out = (0.1 * rng.standard_normal((1, s, c, dcfg.segment_samples))).astype(np.float32)
    stems = demucs_host.separate_chunk(chunk, lambda _m, _g: (freq_out, time_out), dcfg)
    save("demucs_chunk", chunk)
    save("demucs_mag", mag)
    save("demucs_freq_out", freq_out)
    save("demucs_time_out", time_out)
    save("demucs_stems", stems)
    return 0


if __name__ == "__main__":
    sys.exit(main())
