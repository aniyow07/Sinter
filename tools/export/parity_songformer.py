"""Parity test for the SongFormer export: ONNX against the original PyTorch models, then sections.

    uv run --project tools --with "onnxruntime-gpu==1.23.2" tools/export/parity_songformer.py [--seconds 30]

1. Networks, on the first --seconds of the first song in data/songs/: each encoder's layer-10
   embedding from the original model (PyTorch, CPU) against the ONNX chain (mel, chunked front end,
   encoder) on the CPU, and ONNX on the GPU against ONNX on the CPU. The head against SongFormer's
   own infer() logits on the same embeddings.
2. Sections: every song in data/songs/, whole, through songformer_host.py with ONNX on the GPU,
   against the Step 0 PyTorch results (data/reports/songformer-sections.json): the same labels,
   and every boundary within one head frame (0.12 s). Also time per song and peak GPU memory.
   Writes golden data for the C++ tests to data/golden/sections/<song>/ (unless --no-golden).

Report: data/reports/parity-songformer.md.
"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
import threading
import time
from pathlib import Path

import librosa
import numpy as np
import onnxruntime as ort
import torch

sys.path.insert(0, str(Path(__file__).parent))
import songformer_core as core  # noqa: E402
import songformer_host as host  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
MODELS = REPO / "models"
SONGS = REPO / "data" / "songs"
STEP0 = REPO / "data" / "reports" / "songformer-sections.json"
REPORT = REPO / "data" / "reports" / "parity-songformer.md"
GOLDEN = REPO / "data" / "golden" / "sections"
FRAME = 1.0 / 8.333


# TF32 off (parity); cuDNN picks conv kernels by heuristic, without a maximum-size scratch buffer.
CUDA_OPTIONS = {"use_tf32": "0", "cudnn_conv_use_max_workspace": "0", "cudnn_conv_algo_search": "HEURISTIC"}
_shared_pool = False


def share_gpu_pool() -> None:
    """One GPU memory pool for every session (session.use_env_allocators). Each session keeping its
    own pool held 8.3 GB for the 7 networks on an 8 GB card, spilling into system RAM (80 s a song);
    shared, the peak is about 4.3 GB."""
    global _shared_pool
    if not _shared_pool:
        info = ort.OrtMemoryInfo("Cuda", ort.OrtAllocatorType.ORT_ARENA_ALLOCATOR, 0, ort.OrtMemType.DEFAULT)
        ort.create_and_register_allocator_v2("CUDAExecutionProvider", info, CUDA_OPTIONS,
                                             ort.OrtArenaCfg({"arena_extend_strategy": 1}))  # kSameAsRequested
        _shared_pool = True


def session(path: Path, gpu: bool) -> ort.InferenceSession:
    options = ort.SessionOptions()
    options.enable_mem_pattern = False  # as for RoFormer: keeps GPU memory flat across lengths
    options.log_severity_level = 3
    if gpu:
        share_gpu_pool()
        options.add_session_config_entry("session.use_env_allocators", "1")
    providers = ([("CUDAExecutionProvider", CUDA_OPTIONS)] if gpu else []) + ["CPUExecutionProvider"]
    s = ort.InferenceSession(str(path), options, providers=providers)
    if gpu and s.get_providers()[0] != "CUDAExecutionProvider":
        raise RuntimeError(f"{path.name}: CUDA provider not available ({s.get_providers()})")
    return s


def runner(s: ort.InferenceSession):
    names = [i.name for i in s.get_inputs()]
    return lambda *xs: tuple(s.run(None, dict(zip(names, xs))))


def onnx_networks(meta: dict, gpu: bool) -> host.Networks:
    enc = lambda files: host.Encoder(*(runner(session(MODELS / files[k], gpu)) for k in ("mel", "front", "encoder")))
    return host.Networks(enc(meta["encoders"]["muq"]), enc(meta["encoders"]["musicfm"]),
                         runner(session(MODELS / meta["head"], gpu)))


def db(err: np.ndarray, ref: np.ndarray) -> float:
    """Error energy relative to the reference, in dB (as the other parity reports)."""
    return float(20 * np.log10(np.linalg.norm(err) / max(np.linalg.norm(ref), 1e-30) + 1e-30))


class GpuMemory:
    """Peak used GPU memory (MiB) while running, sampled with nvidia-smi."""

    def __enter__(self):
        self.peak, self._stop = 0, threading.Event()
        self._thread = threading.Thread(target=self._poll, daemon=True)
        self._thread.start()
        return self

    def _poll(self):
        while not self._stop.is_set():
            out = subprocess.run(["nvidia-smi", "--query-gpu=memory.used", "--format=csv,noheader,nounits"],
                                 capture_output=True, text=True).stdout.strip().splitlines()
            if out:
                self.peak = max(self.peak, int(out[0]))
            self._stop.wait(0.2)

    def __exit__(self, *exc):
        self._stop.set()
        self._thread.join()


def network_parity(audio: np.ndarray, meta: dict, s: host.Settings, lines: list[str]) -> bool:
    ok = True
    cpu, gpu = onnx_networks(meta, gpu=False), onnx_networks(meta, gpu=True)
    wave = torch.from_numpy(audio)[None]
    lines += ["## Networks", "", f"First {len(audio) / s.sample_rate:.0f} s of the song. Reference: the original "
              "model in PyTorch on the CPU.", "", "| piece | max abs diff | error | limit |", "| --- | --- | --- | --- |"]

    def check(name, err_db, max_abs, limit_db):
        nonlocal ok
        passed = err_db <= limit_db
        ok &= passed
        lines.append(f"| {name} | {max_abs:.2e} | {err_db:.1f} dB | {limit_db} dB {'ok' if passed else 'FAIL'} |")
        print(f"{name}: {err_db:.1f} dB (max abs {max_abs:.2e}) {'ok' if passed else 'FAIL'}")

    embeddings = {}
    for name, loader in (("muq", core.load_muq), ("musicfm", core.load_musicfm)):
        model = loader()
        with torch.no_grad():
            if name == "muq":
                ref = model(wave, output_hidden_states=True)["hidden_states"][core.LAYER][0].numpy()
            else:
                ref = model.get_predictions(wave)[1][core.LAYER][0].numpy()
            ref_mel = getattr(model, "model", model).preprocessing(wave, features=["melspec_2048"])["melspec_2048"].numpy()
        del model
        cpu_enc, gpu_enc = getattr(cpu, name), getattr(gpu, name)
        (mel,) = cpu_enc.mel(audio[None])
        check(f"{name} mel (dB), CPU", db(mel - ref_mel, ref_mel), np.abs(mel - ref_mel).max(), -100)
        # The chunked front end must equal one run over the whole mel.
        small = host.Settings(**{**s.__dict__, "front_chunk": 400})
        one = host.front_chunked(cpu_enc.front, mel, 10 ** 9, s.front_context, s.subsample)
        many = host.front_chunked(cpu_enc.front, mel, small.front_chunk, s.front_context, s.subsample)
        check(f"{name} front, 400-frame chunks vs one run", db(many - one, one), np.abs(many - one).max(), -120)
        out_cpu = host.embed(cpu_enc, audio, small)
        check(f"{name} layer-10 embedding, CPU", db(out_cpu - ref, ref), np.abs(out_cpu - ref).max(), -80)
        out_gpu = host.embed(gpu_enc, audio, s)
        check(f"{name} layer-10 embedding, GPU vs CPU", db(out_gpu - out_cpu, out_cpu), np.abs(out_gpu - out_cpu).max(), -60)
        embeddings[name] = ref

    model, _ = core.load_head()
    dataset_id, label_ids, _ = core.allowed_labels()
    t = min(len(e) for e in embeddings.values())
    # Stand-in for the 4 embeddings (the real order is MusicFM 30 s, MuQ 30 s, MusicFM 420 s, MuQ 420 s).
    x = np.concatenate([embeddings["musicfm"][:t], embeddings["muq"][:t]] * 2, axis=-1)[None].astype(np.float32)
    mask = torch.ones(1, 1, 128, dtype=torch.bool)
    mask[..., label_ids] = False
    import models.SongFormer as songformer_module  # infer() post-processes too; only its logits are needed
    songformer_module.postprocess_functional_structure = lambda logits, config: None
    with torch.no_grad():
        _, ref = model.infer(torch.from_numpy(x), torch.tensor([dataset_id]), mask, with_logits=True)
    ref_b, ref_f = ref["boundary_logits"].numpy(), ref["function_logits"][..., label_ids].numpy()
    for where, nets in (("CPU", cpu), ("GPU", gpu)):
        b, f = nets.head(x)
        check(f"head boundary logits, {where}", db(b - ref_b, ref_b), np.abs(b - ref_b).max(), -80 if where == "CPU" else -60)
        check(f"head label logits, {where}", db(f - ref_f, ref_f), np.abs(f - ref_f).max(), -80 if where == "CPU" else -60)
    lines.append("")
    return ok


def save_golden(name: str, audio: np.ndarray, boundary: np.ndarray, function: np.ndarray,
                sections: list[host.Section]) -> None:
    """Golden data for the C++ tests (tests/analysis/test_section_finder.cpp): the song as the
    networks get it, the head logits, and the sections."""
    folder = GOLDEN / name
    folder.mkdir(parents=True, exist_ok=True)
    for file, array in (("mono24k", audio), ("boundary_logits", boundary), ("label_logits", function)):
        np.ascontiguousarray(array, dtype="<f4").tofile(folder / f"{file}.f32")
    (folder / "sections.txt").write_text("".join(f"{x.start!r} {x.end!r} {x.label}
" for x in sections))


def section_parity(meta: dict, s: host.Settings, lines: list[str], golden: bool) -> bool:
    ok = True
    step0 = json.loads(STEP0.read_text(encoding="utf-8"))
    lines += ["## Sections", "", "Whole songs, ONNX on the GPU, against the Step 0 PyTorch run (GPU). "
              f"A boundary matches if it is within one head frame ({FRAME:.2f} s).", "",
              "| song | length | sections | labels | worst boundary shift | time | peak GPU memory |",
              "| --- | --- | --- | --- | --- | --- | --- |"]
    with GpuMemory() as idle:
        time.sleep(0.5)
    base = idle.peak
    nets = onnx_networks(meta, gpu=True)
    for song in sorted(SONGS.glob("*.mp3")):
        expected = step0.get(song.name)
        audio, _ = librosa.load(str(song), sr=s.sample_rate)  # as infer.py: mono, soxr_hq
        with GpuMemory() as mem:
            start = time.perf_counter()
            boundary, function = host.song_logits(audio.astype(np.float32), nets, s)
            got = host.sections_from_logits(boundary, function, s)
            seconds = time.perf_counter() - start
        if golden:
            save_golden(song.stem, audio, boundary, function, got)
        detail = ""
        if expected is None:
            verdict, shift = "no Step 0 result", float("nan")
        else:
            same_count = len(got) == len(expected)
            labels_ok = same_count and all(g.label == e[2] for g, e in zip(got, expected))
            shift = max(abs(g.start - e[0]) for g, e in zip(got, expected)) if same_count else float("inf")
            passed = labels_ok and shift <= FRAME + 1e-6
            ok &= passed
            verdict = "same" if labels_ok else "DIFFERENT"
            if not passed:
                detail = ("\n  got:      " + ", ".join(f"{g.start:.2f} {g.label}" for g in got) +
                          "\n  expected: " + ", ".join(f"{e[0]:.2f} {e[2]}" for e in expected))
        lines.append(f"| {song.stem} | {len(audio) / s.sample_rate:.0f} s | {len(got)} | {verdict} | {shift:.3f} s | "
                     f"{seconds:.1f} s | {mem.peak} MiB ({mem.peak - base:+d}) |")
        print(f"{song.stem}: {len(got)} sections, labels {verdict}, worst shift {shift:.3f} s, {seconds:.1f} s, "
              f"peak {mem.peak} MiB{detail}")
    lines.append("")
    lines.append(f"GPU memory before this part: {base} MiB (other programs, plus the network check's sessions "
                 "when it ran first; run with --skip-networks for the section part's own peak).")
    lines.append("")
    return ok


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--seconds", type=float, default=30.0)
    parser.add_argument("--skip-networks", action="store_true")
    parser.add_argument("--skip-sections", action="store_true")
    parser.add_argument("--no-golden", action="store_true", help="do not write data/golden/sections/")
    args = parser.parse_args()

    ort.preload_dlls()  # CUDA / cuDNN DLLs that came with PyTorch
    meta = json.loads((MODELS / "songformer.json").read_text())
    s = host.Settings.load(MODELS / "songformer.json")
    lines = ["# SongFormer ONNX parity", "", f"onnxruntime {ort.__version__}, torch {torch.__version__}, "
             f"TF32 off, {time.strftime('%Y-%m-%d %H:%M')}.", ""]
    ok = True
    if not args.skip_networks:
        song = sorted(SONGS.glob("*.mp3"))[0]
        audio, _ = librosa.load(str(song), sr=s.sample_rate, duration=args.seconds)
        lines.append(f"Song for the network check: {song.stem}.")
        lines.append("")
        ok &= network_parity(audio.astype(np.float32), meta, s, lines)
    if not args.skip_sections:
        ok &= section_parity(meta, s, lines, golden=not args.no_golden)
    lines.append(f"**Result: {'PASS' if ok else 'FAIL'}**")
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"{'PASS' if ok else 'FAIL'}; report: {REPORT}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
