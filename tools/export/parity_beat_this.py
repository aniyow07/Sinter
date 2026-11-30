"""Check the Beat This! host code + ONNX network against the real beat_this package, and
write golden data for the C++ tests.

    uv run --project tools tools/export/parity_beat_this.py [--seconds N] [songs...]

For each song (default: every file in data/songs/): beat_this.inference.Audio2Beats
(PyTorch, CPU, dbn=False) vs beat_this_host.track with the ONNX network (CPU). Reports the
spectrogram and logit differences in dB and whether the beat and Beat 1 lists match.
Writes data/golden/beats/<song>/{mono22k,log_mel,beat_logits,downbeat_logits,beats,downbeats}.f32
and a report to data/reports/parity_beat_this.md. Run export_beat_this.py first.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
import onnxruntime as ort
import soxr
import torch

sys.path.insert(0, str(Path(__file__).parent))
import beat_this_host as host  # noqa: E402
from export_beat_this import NAME, db  # noqa: E402
from parity_htdemucs import load_song  # noqa: E402

REPO = Path(__file__).resolve().parents[2]


def save(folder: Path, name: str, array: np.ndarray) -> None:
    np.ascontiguousarray(array, dtype="<f4").tofile(folder / f"{name}.f32")


def compare_times(ours: np.ndarray, ref: np.ndarray) -> str:
    if len(ours) != len(ref):
        return f"{len(ours)} vs {len(ref)} (count differs)"
    if len(ref) == 0:
        return "both empty"
    worst = float(np.max(np.abs(ours - ref)))
    return f"{len(ref)}, max diff {worst * 1000:.1f} ms"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("songs", nargs="*", type=Path)
    parser.add_argument("--seconds", type=float, default=None)
    args = parser.parse_args()
    songs = args.songs or sorted((REPO / "data" / "songs").glob("*.mp3"))

    from beat_this.inference import Audio2Beats

    reference = Audio2Beats(checkpoint_path="final0", device="cpu", dbn=False)
    session = ort.InferenceSession(str(REPO / "models" / f"{NAME}.onnx"), providers=["CPUExecutionProvider"])
    network = lambda x: session.run(["beat", "downbeat"], {"spect": x.astype(np.float32)})  # noqa: E731
    cfg = host.BeatConfig()

    lines = ["# Beat This! parity (host code + ONNX vs beat_this package)", ""]
    ok = True
    for song in songs:
        stereo = load_song(song, 44100, args.seconds).T  # (length, 2)
        with torch.no_grad():
            ref_spect = reference.signal2spect(stereo, 44100).cpu().numpy()
            ref_beat, ref_down = (t.cpu().numpy() for t in reference.spect2frames(torch.from_numpy(ref_spect)))
        ref_beats, ref_downs = reference.frames2beats(torch.from_numpy(ref_beat), torch.from_numpy(ref_down))

        mono = soxr.resample(stereo.mean(axis=1), 44100, cfg.sample_rate)
        spect = host.log_mel(mono, cfg)
        beat, down = host.frame_logits(spect, network, cfg)
        beats, downs = host.beats_from_logits(beat, down, cfg)

        spect_db = db(spect - ref_spect, ref_spect)
        logit_db = db(np.concatenate([beat, down]) - np.concatenate([ref_beat, ref_down]),
                      np.concatenate([ref_beat, ref_down]))
        same = (len(beats) == len(ref_beats) and np.allclose(beats, ref_beats)
                and len(downs) == len(ref_downs) and np.allclose(downs, ref_downs))
        ok &= same
        bpm = 60.0 / np.median(np.diff(beats)) if len(beats) > 1 else 0.0
        text = (f"{song.name}: spectrogram {spect_db:.1f} dB, logits {logit_db:.1f} dB; "
                f"beats {compare_times(beats, ref_beats)}; Beat 1 {compare_times(downs, ref_downs)}; "
                f"~{bpm:.1f} BPM; {'SAME' if same else 'DIFFERENT'}")
        print(text, flush=True)
        lines.append(f"- {text}")

        folder = REPO / "data" / "golden" / "beats" / song.stem
        folder.mkdir(parents=True, exist_ok=True)
        save(folder, "mono22k", mono)
        save(folder, "log_mel", spect)
        save(folder, "beat_logits", beat)
        save(folder, "downbeat_logits", down)
        save(folder, "beats", beats)
        save(folder, "downbeats", downs)

    lines += ["", "PASS" if ok else "FAIL"]
    report = REPO / "data" / "reports" / "parity_beat_this.md"
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("PASS" if ok else "FAIL", f"-> {report}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
