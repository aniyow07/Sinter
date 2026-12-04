"""Parity test: an exported ONNX RoFormer + roformer_host.py vs PyTorch.

    uv run --project tools tools/export/parity_roformer.py [--model kim] [--song PATH] [--seconds N]

Run export_roformer.py --model <same> first. Two checks, both on the CPU:
  1. Network only: ONNX vs PyTorch on identical inputs (random noise and a real chunk).
  2. Whole song: roformer_host.separate() with the ONNX network vs the reference,
     a straight copy of audio-separator's RoFormer demix in torch (our trimmed model
     gives bit-identical output to audio-separator's own model class).
Writes the ONNX-path vocals to data/parity/<song>/<model name>_onnx/ and a report to
data/reports/parity_<model name>.md.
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
import roformer_host as host  # noqa: E402
from export_roformer import DEFAULT, MODELS, load  # noqa: E402
from parity_htdemucs import db, load_song  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
NETWORK_MAX_DB = -60.0
SONG_MAX_DB = -60.0


def reference_separate(model, mix: np.ndarray, cfg: host.RoformerConfig) -> np.ndarray:
    """audio-separator 0.49.0 MDXCSeparator.demix (RoFormer branch), torch, float32."""
    peak = float(np.max(np.abs(mix)))
    gain = cfg.input_peak / peak if peak > cfg.input_peak else 1.0
    x = torch.from_numpy(mix * gain).float()
    chunk, length = cfg.chunk_samples, x.shape[-1]
    window = torch.from_numpy(host.hamming(chunk)).float()
    result = torch.zeros_like(x)
    counter = torch.zeros_like(x)
    with torch.no_grad():
        for start in host.chunk_starts(length, chunk, cfg.step):
            part = x[:, start: start + chunk]
            n = part.shape[-1]
            y = model(part[None])[0, 0]
            safe = min(n, y.shape[-1], chunk)
            result[..., start: start + safe] += y[..., :safe] * window[:safe]
            counter[..., start: start + safe] += window[:safe]
    return (result / counter.clamp(min=1e-10)).numpy().astype(np.float64) / gain


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", choices=MODELS, default=DEFAULT)
    parser.add_argument("--song", type=Path, default=None, help="default: first file in data/songs")
    parser.add_argument("--seconds", type=float, default=None, help="only the first N seconds")
    args = parser.parse_args()

    spec = MODELS[args.model]
    onnx_path = REPO / "models" / f"{spec.name}.onnx"
    if not onnx_path.exists():
        print(f"missing {onnx_path}; run tools/export/export_roformer.py --model {args.model} first")
        return 2
    song = args.song or sorted((REPO / "data" / "songs").glob("*.*"))[0]

    model, cfg, _ = load(args.model)
    session = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])

    def onnx_network(x):
        return session.run(["mask"], {"features": x})[0]

    def torch_network(x):
        with torch.no_grad():
            return model.core(torch.from_numpy(x)).numpy()

    lines = [f"# {spec.title} ONNX parity", "",
             f"- ONNX file: `{onnx_path.name}`, onnxruntime {ort.__version__} (CPU)",
             f"- torch {torch.__version__}, reference: audio-separator's RoFormer demix on the CPU",
             f"- song: `{song.name}`" + (f" (first {args.seconds:g} s)" if args.seconds else ""), ""]
    ok = True

    print("1/2 network only")
    mixture = load_song(song, cfg.sample_rate, args.seconds)
    start = min(mixture.shape[1] // 3, max(0, mixture.shape[1] - cfg.chunk_samples))
    real = np.pad(mixture[:, start: start + cfg.chunk_samples],
                  ((0, 0), (0, max(0, cfg.chunk_samples - (mixture.shape[1] - start)))))
    noise = (0.1 * np.random.default_rng(0).standard_normal((2, cfg.chunk_samples))).astype(np.float32)
    lines += ["## 1. Network only (ONNX vs PyTorch, same inputs)", "",
              "| input | difference | result |", "| --- | --- | --- |"]
    for name, chunk in [("random noise", noise), ("song chunk", real)]:
        x, _ = host.features(chunk, cfg)
        t0 = time.perf_counter()
        o = onnx_network(x)
        ms = (time.perf_counter() - t0) * 1000
        d = db(o - torch_network(x), torch_network(x))
        passed = d < NETWORK_MAX_DB
        ok &= passed
        lines.append(f"| {name} | {d:.1f} dB | {'PASS' if passed else 'FAIL'} |")
        print(f"  {name}: {d:.1f} dB, onnx {ms:.0f} ms/chunk")
    lines += ["", f"Pass mark: below {NETWORK_MAX_DB:g} dB.", ""]

    seconds = mixture.shape[1] / cfg.sample_rate
    print(f"2/2 whole song ({seconds:.0f} s): reference (torch, CPU)")
    t0 = time.perf_counter()
    ref = reference_separate(model, mixture, cfg)
    ref_s = time.perf_counter() - t0
    print("  ours: host code + ONNX on CPU")
    t0 = time.perf_counter()
    ours = host.separate(mixture, onnx_network, cfg,
                         progress=lambda i, n: print(f"\r  chunk {i}/{n}", end="", flush=True))
    ours_s = time.perf_counter() - t0
    print()
    d = db(ours - ref, ref)
    passed = d < SONG_MAX_DB
    ok &= passed
    print(f"  vocals: {d:.1f} dB")
    lines += ["## 2. Whole song (our host code + ONNX vs reference)", "",
              f"Reference: {ref_s:.1f} s, ours: {ours_s:.1f} s, both on the CPU.", "",
              "| stem | difference | result |", "| --- | --- | --- |",
              f"| vocals | {d:.1f} dB | {'PASS' if passed else 'FAIL'} |", "",
              f"Pass mark: below {SONG_MAX_DB:g} dB.", ""]

    out_dir = REPO / "data" / "parity" / song.stem / f"{spec.name}_onnx"
    out_dir.mkdir(parents=True, exist_ok=True)
    sf.write(str(out_dir / "vocals.wav"), ours.T.astype(np.float32), cfg.sample_rate, subtype="FLOAT")
    sf.write(str(out_dir / "instrumental.wav"), (mixture - ours).T.astype(np.float32), cfg.sample_rate,
             subtype="FLOAT")
    lines += [f"Stems to listen to: `data/parity/{song.stem}/{spec.name}_onnx/`", "",
              f"**Overall: {'PASS' if ok else 'FAIL'}**"]
    report = REPO / "data" / "reports" / f"parity_{spec.name}.md"
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"overall: {'PASS' if ok else 'FAIL'}; report: {report}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
