"""The full stem pipeline the app will run, through the exported ONNX networks.

    uv run --project tools tools/export/separate_song.py "data/songs/<song>.mp3" [--vocal-model kim] [--seconds N] [--gpu] [--check]

  1. Mel-Band RoFormer (Kim) -> vocals; instrumental = mix - vocals
  2. htdemucs_ft (4 networks) on the instrumental -> drums, bass, other (+ leftover voice)
  3. vocals += leftover voice, so bass and drums keep no ghost vocals

Everything runs through the host code (roformer_host.py, demucs_host.py) and ONNX,
exactly as the C++ app will do it. ONNX runs on the CPU, or with --gpu on CUDA
(needs the onnxruntime-gpu package; TF32 off). Writes
data/parity/<song>/pipeline_<vocal model>_<cpu|gpu>/{vocals,drums,bass,other}.wav.

--check also runs the same pipeline in PyTorch (audio-separator's RoFormer demix +
demucs apply_model, shifts=0) and reports the difference per stem. Run export_roformer.py
and export_htdemucs.py --model htdemucs_ft first.
"""

from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

import numpy as np
import onnxruntime as ort
import soundfile as sf
import torch

sys.path.insert(0, str(Path(__file__).parent))
import demucs_host  # noqa: E402
import roformer_host  # noqa: E402
from demucs.apply import BagOfModels, apply_model  # noqa: E402
from export_roformer import DEFAULT as DEFAULT_VOCALS, MODELS as VOCAL_MODELS, load as load_roformer  # noqa: E402
from htdemucs_core import config_from_model, load_htdemucs_bag, network_names  # noqa: E402
from parity_htdemucs import db, load_song  # noqa: E402
from parity_roformer import reference_separate  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
DEMUCS = "htdemucs_ft"


class Session:
    """An ONNX network opened on first use; close() frees it before the next one loads
    (RoFormer and the four htdemucs_ft networks don't all fit in GPU memory together)."""

    def __init__(self, name: str, gpu: bool):
        self.path = REPO / "models" / f"{name}.onnx"
        if not self.path.exists():
            raise SystemExit(f"missing {self.path}; run the export scripts first")
        self.providers = ([("CUDAExecutionProvider", {"use_tf32": 0})] if gpu else []) + ["CPUExecutionProvider"]
        self.session = None

    def run(self, outputs, inputs):
        if self.session is None:
            options = ort.SessionOptions()
            # The memory-pattern planner makes RoFormer's GPU arena grow past 8 GB on the
            # second chunk (then ~60 s/chunk, spilling into system RAM); without it ~2 s/chunk.
            options.enable_mem_pattern = False
            self.session = ort.InferenceSession(str(self.path), options, providers=self.providers)
            used = self.session.get_providers()[0]
            if "CUDAExecutionProvider" in [p if isinstance(p, str) else p[0] for p in self.providers]:
                assert used == "CUDAExecutionProvider", f"asked for the GPU but got {used}"
        return self.session.run(outputs, inputs)

    def close(self):
        self.session = None


def combine(mix: np.ndarray, vocals: np.ndarray, instrumental_stems: np.ndarray, sources) -> dict[str, np.ndarray]:
    """Step 3: RoFormer vocals + the voice htdemucs_ft still found in the instrumental."""
    stems = dict(zip(sources, instrumental_stems))
    stems["vocals"] = vocals + stems["vocals"]
    return stems


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("song", type=Path)
    parser.add_argument("--seconds", type=float, default=None, help="only the first N seconds")
    parser.add_argument("--vocal-model", choices=VOCAL_MODELS, default=DEFAULT_VOCALS)
    parser.add_argument("--gpu", action="store_true", help="run ONNX on the GPU (CUDA)")
    parser.add_argument("--check", action="store_true", help="also run PyTorch and compare")
    args = parser.parse_args()

    roformer_model, rcfg, vspec = load_roformer(args.vocal_model)
    models, weights = load_htdemucs_bag(DEMUCS)
    dcfg = config_from_model(models[0])
    assert rcfg.sample_rate == dcfg.sample_rate
    mix = load_song(args.song, rcfg.sample_rate, args.seconds).astype(np.float64)
    print(f"{args.song.name}: {mix.shape[1] / rcfg.sample_rate:.0f} s")

    if args.gpu:
        ort.preload_dlls()  # use the CUDA / cuDNN DLLs that came with PyTorch
    rs = Session(vspec.name, args.gpu)
    ds = [Session(n, args.gpu) for n in network_names(DEMUCS, weights, dcfg.sources)]
    t0 = time.perf_counter()
    vocals = roformer_host.separate(mix, lambda x: rs.run(["mask"], {"features": x})[0], rcfg,
                                    progress=lambda i, n: print(f"\r  1/2 roformer chunk {i}/{n}", end="", flush=True))
    print()
    rs.close()

    def network(s):
        def run(m, g):
            return tuple(s.run(["freq_out", "time_out"], {"mix": m, "mag": g}))
        run.close = s.close
        return run
    nets = [network(s) for s in ds]
    inst = demucs_host.separate_bag((mix - vocals).astype(np.float32), nets, weights, dcfg,
                                    progress=lambda k, i, n: print(f"\r  2/2 {DEMUCS} network {k}/4 chunk {i}/{n}",
                                                                   end="", flush=True))
    print()
    ours = combine(mix, vocals, inst, dcfg.sources)
    device = "gpu" if args.gpu else "cpu"
    print(f"  onnx pipeline: {time.perf_counter() - t0:.0f} s on the {device.upper()}")

    out_dir = REPO / "data" / "parity" / args.song.stem / f"pipeline_{vspec.name}_{device}"
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, stem in ours.items():
        sf.write(str(out_dir / f"{name}.wav"), stem.T.astype(np.float32), rcfg.sample_rate, subtype="FLOAT")
    residual = db(sum(ours.values()) - mix, mix)
    print(f"  wrote {out_dir}; stems sum back to the mix within {residual:.1f} dB")

    if args.check:
        print("  reference: the same pipeline in PyTorch on the CPU")
        torch.backends.mha.set_fastpath_enabled(False)
        t0 = time.perf_counter()
        ref_vocals = reference_separate(roformer_model, mix, rcfg)
        with torch.no_grad():
            ref_inst = apply_model(BagOfModels(models, weights), torch.from_numpy((mix - ref_vocals)[None]).float(),
                                   shifts=0, split=True, overlap=dcfg.overlap, device="cpu")[0].numpy()
        ref = combine(mix, ref_vocals, ref_inst.astype(np.float64), dcfg.sources)
        print(f"  torch pipeline: {time.perf_counter() - t0:.0f} s")
        for name in ref:
            print(f"  {name}: {db(ours[name] - ref[name], ref[name]):.1f} dB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
