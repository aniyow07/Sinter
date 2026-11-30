"""Check the drone key host code + ONNX network against drone itself (librosa CQT + PyTorch),
and write golden data for the C++ tests.

    uv run --project tools tools/export/parity_drone.py [--seconds N] [songs...]

Needs drone cloned in tools/vendor/drone (https://github.com/lvndry/drone, MIT); copies its
ONNX file to models/drone_v2.onnx. For each song (default: every mp3 in data/songs/):
  - tuning: drone_host vs librosa.estimate_tuning
  - CQT: drone_host vs librosa.cqt as drone calls it (dB difference)
  - network: ONNX vs PyTorch on the same input (export parity)
  - key: drone_host + ONNX vs drone (librosa + PyTorch): same key? probabilities?
Writes data/golden/key/<song>/{mono22k,cqt,probs,tuning}.f32 (Sinter's semitone tuning) and data/reports/parity_drone.md.
"""

from __future__ import annotations

import argparse
import shutil
import sys
import time
from pathlib import Path

import numpy as np
import onnxruntime as ort
import soxr
import torch

REPO = Path(__file__).resolve().parents[2]
DRONE = REPO / "tools" / "vendor" / "drone"
sys.path.insert(0, str(Path(__file__).parent))
sys.path.insert(0, str(DRONE))
import drone_host as host  # noqa: E402
from parity_htdemucs import load_song  # noqa: E402


def db(diff: np.ndarray, ref: np.ndarray) -> float:
    return 10 * np.log10(np.sum(diff.astype(np.float64) ** 2) / np.sum(ref.astype(np.float64) ** 2) + 1e-30)


def save(folder: Path, name: str, array) -> None:
    np.ascontiguousarray(array, dtype="<f4").tofile(folder / f"{name}.f32")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("songs", nargs="*", type=Path)
    parser.add_argument("--seconds", type=float, default=None)
    args = parser.parse_args()
    songs = args.songs or sorted((REPO / "data" / "songs").glob("*.mp3"))

    import librosa
    from drone import load_model
    from drone.features import cqt as drone_cqt
    from drone.features import window

    onnx_path = REPO / "models" / "drone_v2.onnx"
    onnx_path.parent.mkdir(exist_ok=True)
    shutil.copyfile(DRONE / "weights" / "drone-v2.onnx", onnx_path)
    session = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    in_name, out_name = session.get_inputs()[0].name, session.get_outputs()[0].name
    onnx_net = lambda x: session.run([out_name], {in_name: x})[0]  # noqa: E731
    model = load_model(DRONE / "weights" / "drone-v2.pt").eval()

    def torch_net(x: np.ndarray) -> np.ndarray:
        with torch.inference_mode():
            return model(torch.from_numpy(x)).numpy()

    lines = ["# drone key parity (host code + ONNX vs drone: librosa + PyTorch)", ""]
    ok = True
    for song in songs:
        stereo = load_song(song, 44100, args.seconds)  # (2, n)
        mono = soxr.resample(stereo.mean(axis=0), 44100, host.SR).astype(np.float32)

        # Reference: drone exactly (librosa.cqt estimates the quarter-tone tuning itself).
        ref_tuning = float(librosa.estimate_tuning(y=mono, sr=host.SR, bins_per_octave=24))
        ref_spect = window(drone_cqt(mono))
        ref_logits = torch_net(ref_spect[None])
        ref_probs = host.softmax(ref_logits[0])

        # Host code tuned like drone (quarter tone): must give drone's key.
        peaks = host.peak_frequencies(mono)
        quarter = host.pitch_tuning(peaks, 24)
        spect = host.cqt(mono, host.cqt_kernel(quarter))[host.PAD_BINS: host.PAD_BINS + host.N_CORE]
        probs = host.softmax(onnx_net(spect[None])[0])
        # What Sinter uses: tuned to the semitone.
        start = time.perf_counter()
        app_probs, cents = host.analyze(mono, onnx_net)
        seconds = time.perf_counter() - start

        export_db = db(onnx_net(ref_spect[None]) - ref_logits, ref_logits)
        frames = min(spect.shape[1], ref_spect.shape[1])
        spect_db = db(spect[:, :frames] - ref_spect[:, :frames], ref_spect[:, :frames])
        same = int(probs.argmax()) == int(ref_probs.argmax())
        ok &= same and export_db < -60
        text = (f"{song.name}: tuning {quarter:+.2f} vs librosa {ref_tuning:+.2f} (quarter-tone bins), "
                f"{cents:+.0f} cents from A440; CQT {spect_db:.1f} dB ({spect.shape[1]} vs {ref_spect.shape[1]} frames); "
                f"ONNX vs PyTorch {export_db:.1f} dB; key {host.key_name(int(probs.argmax()))} {probs.max():.2f} "
                f"vs drone {host.key_name(int(ref_probs.argmax()))} {ref_probs.max():.2f}, "
                f"max prob diff {np.abs(probs - ref_probs).max():.3f}; {'SAME' if same else 'DIFFERENT'}; "
                f"Sinter (semitone tuning): {host.key_name(int(app_probs.argmax()))} {app_probs.max():.2f}, {seconds:.1f} s")
        print(text, flush=True)
        lines.append(f"- {text}")

        folder = REPO / "data" / "golden" / "key" / song.stem
        folder.mkdir(parents=True, exist_ok=True)
        save(folder, "mono22k", mono)
        save(folder, "probs", app_probs)
        save(folder, "tuning", [cents])
        save(folder, "cqt", host.cqt(mono, host.cqt_kernel(cents / 50.0))[host.PAD_BINS: host.PAD_BINS + host.N_CORE])

    lines += ["", "PASS" if ok else "FAIL"]
    report = REPO / "data" / "reports" / "parity_drone.md"
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("PASS" if ok else "FAIL", f"-> {report}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
