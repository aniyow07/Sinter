"""Parity test: the exported ONNX htdemucs + our host code vs the official demucs.

    uv run --project tools tools/export/parity_htdemucs.py [--song PATH] [--seconds N]

Run export_htdemucs.py first. Two checks:
  1. Network only: ONNX vs PyTorch on identical inputs (random noise and a real chunk).
  2. Whole song: demucs_host.separate() with the ONNX network vs demucs
     apply_model(shifts=0, split=True, overlap=0.25), per stem, in dB.
Writes the ONNX-path stems to data/parity/<song>/ (to listen to) and a report to
data/reports/parity_htdemucs.md.
"""

from __future__ import annotations

import argparse
import sys
import time
from pathlib import Path

import numpy as np
import onnxruntime as ort
import soundfile as sf
import soxr
import torch

sys.path.insert(0, str(Path(__file__).parent))
import demucs_host as host  # noqa: E402
from demucs.apply import apply_model  # noqa: E402
from htdemucs_core import HTDemucsCore, config_from_model, load_htdemucs  # noqa: E402

REPO = Path(__file__).resolve().parents[2]

# Pass marks. float32 math in two different engines differs by ~1e-6 relative;
# anything near these limits would already be far below hearing.
NETWORK_MAX_DB = -60.0      # network outputs, difference relative to the output level
SONG_MAX_DB = -60.0         # whole-song stem difference vs official, relative to the stem


def load_song(path: Path, rate: int, seconds: float | None) -> np.ndarray:
    try:
        audio, sr = sf.read(str(path), dtype="float32", always_2d=True)
    except Exception:  # older libsndfile without MP3: fall back to librosa
        import librosa
        audio, sr = librosa.load(str(path), sr=None, mono=False)
        audio = np.atleast_2d(audio).T
    if seconds:
        audio = audio[: int(seconds * sr)]
    if sr != rate:
        audio = soxr.resample(audio, sr, rate)
    if audio.shape[1] == 1:
        audio = np.repeat(audio, 2, axis=1)
    return np.ascontiguousarray(audio[:, :2].T, dtype=np.float32)  # (2, length)


def db(diff: np.ndarray, ref: np.ndarray) -> float:
    return float(20 * np.log10(np.sqrt(np.mean(diff ** 2)) / (np.sqrt(np.mean(ref ** 2)) + 1e-12) + 1e-20))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", default="htdemucs")
    parser.add_argument("--song", type=Path, default=None, help="default: first file in data/songs")
    parser.add_argument("--seconds", type=float, default=None, help="only the first N seconds")
    args = parser.parse_args()

    onnx_path = REPO / "models" / f"{args.model}.onnx"
    if not onnx_path.exists():
        print(f"missing {onnx_path}; run tools/export/export_htdemucs.py first")
        return 2
    song = args.song or sorted((REPO / "data" / "songs").glob("*.*"))[0]

    torch.backends.mha.set_fastpath_enabled(False)
    model = load_htdemucs(args.model)
    cfg = config_from_model(model)
    core = HTDemucsCore(model).eval()
    # The reference runs on the CPU: GPU kernels round differently, and this model is
    # sensitive enough that official-on-GPU vs official-on-CPU already differs by
    # -25..-45 dB (reported below for information).
    device = "cpu"
    gpu = torch.cuda.is_available()

    options = ort.SessionOptions()
    options.intra_op_num_threads = 0
    session = ort.InferenceSession(str(onnx_path), options, providers=["CPUExecutionProvider"])

    def onnx_network(mix, mag):
        f, t = session.run(["freq_out", "time_out"], {"mix": mix, "mag": mag})
        return f, t

    def torch_network(mix, mag):
        with torch.no_grad():
            f, t = core(torch.from_numpy(mix), torch.from_numpy(mag))
        return f.numpy(), t.numpy()

    lines = [f"# htdemucs ONNX parity", "", f"- ONNX file: `{onnx_path.name}`, onnxruntime {ort.__version__} (CPU)",
             f"- torch {torch.__version__}, reference: official demucs on the CPU", f"- song: `{song.name}`", ""]
    ok = True

    # 1. Network only --------------------------------------------------------
    print("1/2 network only")
    mixture = load_song(song, cfg.sample_rate, args.seconds)
    start_sample = min(mixture.shape[1] // 3, max(0, mixture.shape[1] - cfg.segment_samples))
    real_chunk, _, _ = host.chunk_input(mixture, start_sample, cfg)
    noise_chunk = (0.1 * np.random.default_rng(0).standard_normal((2, cfg.segment_samples))).astype(np.float32)
    lines += ["## 1. Network only (ONNX vs PyTorch, same inputs)", "",
              "| input | difference (freq branch) | difference (time branch) | result |", "| --- | --- | --- | --- |"]
    for name, chunk in [("random noise", noise_chunk), ("song chunk", real_chunk)]:
        mix, mag = host.network_inputs(chunk, cfg)
        t0 = time.perf_counter()
        fo, to = onnx_network(mix, mag)
        onnx_ms = (time.perf_counter() - t0) * 1000
        fr, tr = torch_network(mix, mag)
        dfreq, dtime = db(fo - fr, fr), db(to - tr, tr)
        passed = max(dfreq, dtime) < NETWORK_MAX_DB
        ok &= passed
        lines.append(f"| {name} | {dfreq:.1f} dB | {dtime:.1f} dB | {'PASS' if passed else 'FAIL'} |")
        print(f"  {name}: freq {dfreq:.1f} dB, time {dtime:.1f} dB, onnx {onnx_ms:.0f} ms/chunk")
    lines += ["", f"Pass mark: below {NETWORK_MAX_DB:g} dB.", ""]

    # 2. Whole song -----------------------------------------------------------
    seconds = mixture.shape[1] / cfg.sample_rate
    print(f"2/2 whole song ({seconds:.0f} s): official demucs on {device}")
    t0 = time.perf_counter()
    with torch.no_grad():
        ref = apply_model(model, torch.from_numpy(mixture[None]), shifts=0, split=True,
                          overlap=cfg.overlap, device=device)[0].cpu().numpy().astype(np.float64)
    ref_s = time.perf_counter() - t0

    print("  ours: host code + ONNX on CPU")
    t0 = time.perf_counter()
    ours = host.separate(mixture, onnx_network, cfg,
                         progress=lambda i, n: print(f"\r  chunk {i}/{n}", end="", flush=True))
    ours_s = time.perf_counter() - t0
    print()

    lines += ["## 2. Whole song (our pipeline + ONNX vs demucs apply_model, shifts=0)", "",
              f"Official: {ref_s:.1f} s on {device}. Ours: {ours_s:.1f} s on CPU "
              f"(speed is not the point here; the C++ app runs on the GPU).", "",
              "| stem | difference vs official | result |", "| --- | --- | --- |"]
    out_dir = REPO / "data" / "parity" / song.stem
    out_dir.mkdir(parents=True, exist_ok=True)
    for i, name in enumerate(cfg.sources):
        d = db(ours[i] - ref[i], ref[i])
        passed = d < SONG_MAX_DB
        ok &= passed
        lines.append(f"| {name} | {d:.1f} dB | {'PASS' if passed else 'FAIL'} |")
        print(f"  {name}: {d:.1f} dB")
        sf.write(str(out_dir / f"{name}.wav"), ours[i].T.astype(np.float32), cfg.sample_rate, subtype="FLOAT")
    residual = db(ours.sum(axis=0) - mixture, mixture)
    lines += ["", f"Pass mark: below {SONG_MAX_DB:g} dB. For scale, -60 dB is 1/1000 of the stem's level.", ""]

    if gpu:
        print("  info: official demucs on the GPU, for comparison")
        with torch.no_grad():
            ref_gpu = apply_model(model, torch.from_numpy(mixture[None]), shifts=0, split=True,
                                  overlap=cfg.overlap, device="cuda")[0].cpu().numpy().astype(np.float64)
        model.cpu()
        lines += ["For information (not a pass/fail): the official demucs on the GPU vs on the CPU, "
                  "showing how much GPU rounding alone moves each stem:", "",
                  "| stem | official GPU vs official CPU |", "| --- | --- |"]
        lines += [f"| {name} | {db(ref_gpu[i] - ref[i], ref[i]):.1f} dB |" for i, name in enumerate(cfg.sources)]
        lines.append("")

    lines += [
              f"Sum of our 4 stems vs the original mix: {residual:.1f} dB (how much the split loses or adds; "
              f"a property of the model, not of the export).", "",
              f"Stems to listen to: `data/parity/{song.stem}/`", "",
              f"**Overall: {'PASS' if ok else 'FAIL'}**"]

    report = REPO / "data" / "reports" / "parity_htdemucs.md"
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"overall: {'PASS' if ok else 'FAIL'}; report: {report}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
