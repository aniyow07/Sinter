"""Golden data for the C++ htdemucs_6s GPU parity test (tests/separation/test_six_stems.cpp).

    uv run --project tools tools/export/golden_htdemucs_6s.py [--song PATH]

Takes one network-length chunk of a song's instrumental (the song minus the vocals of the
4-stem pipeline in data/parity/<song>/pipeline_onnx_gpu/, or the plain song if those are
missing), runs the PyTorch htdemucs_6s on the CPU (the reference) and writes the chunk, the
network outputs and the chunk's stems as raw float32 to data/golden/separation/six_*.f32.
The C++ test runs the exported ONNX network on the GPU and compares.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
import torch

sys.path.insert(0, str(Path(__file__).parent))
import demucs_host as host  # noqa: E402
from htdemucs_core import HTDemucsCore, config_from_model, load_htdemucs_bag  # noqa: E402
from parity_htdemucs import load_song  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "data" / "golden" / "separation"
SONGS = REPO / "data" / "songs"


def save(name: str, array: np.ndarray) -> None:
    array = np.ascontiguousarray(array, dtype="<f4")
    array.tofile(OUT / f"{name}.f32")
    print(f"{name:20s} {str(array.shape):28s} {array.nbytes / 1e6:7.1f} MB")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--song", type=Path, help="default: the first mp3 in data/songs")
    parser.add_argument("--start", type=float, default=60.0, help="chunk start in seconds")
    args = parser.parse_args()
    if args.song is None:
        args.song = next(iter(sorted(SONGS.glob("*.mp3"))), None)
        if args.song is None:
            parser.error("no mp3 in data/songs: pass --song")

    models, _ = load_htdemucs_bag("htdemucs_6s")
    cfg = config_from_model(models[0])
    mix = load_song(args.song, cfg.sample_rate, None)
    vocals_file = REPO / "data" / "parity" / args.song.stem / "pipeline_onnx_gpu" / "vocals.wav"
    if vocals_file.exists():
        vocals = sf.read(str(vocals_file), dtype="float32", always_2d=True)[0].T
        n = min(mix.shape[1], vocals.shape[1])
        mix = mix[:, :n] - vocals[:, :n]
        print(f"instrumental: {args.song.name} minus {vocals_file.relative_to(REPO)}")
    else:
        print(f"no pipeline vocals for {args.song.name}: using the song itself")
    start = int(args.start * cfg.sample_rate)
    chunk = np.ascontiguousarray(mix[:, start:start + cfg.segment_samples], dtype=np.float32)
    assert chunk.shape[1] == cfg.segment_samples, "song too short for --start"

    torch.backends.mha.set_fastpath_enabled(False)
    core = HTDemucsCore(models[0]).eval()

    def network(m, g):
        with torch.no_grad():
            f, t = core(torch.from_numpy(m), torch.from_numpy(g))
        return f.numpy(), t.numpy()

    OUT.mkdir(parents=True, exist_ok=True)
    mix_in, mag = host.network_inputs(chunk, cfg)
    freq_out, time_out = network(mix_in, mag)
    save("six_chunk", chunk)
    save("six_mag", mag)
    save("six_freq_out", freq_out)
    save("six_time_out", time_out)
    save("six_stems", host.separate_chunk(chunk, network, cfg))
    return 0


if __name__ == "__main__":
    sys.exit(main())
