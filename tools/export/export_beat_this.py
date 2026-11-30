"""Export the Beat This! beat tracker (final0 checkpoint) to ONNX and check it.

    uv run --project tools tools/export/export_beat_this.py

Exports only the network: log-mel spectrogram chunk (1, T, 128) -> beat and downbeat
logits (1, T) each, T up to 1500 frames (30 s at 50 frames/s), dynamic. The spectrogram,
chunking and peak picking are host code (beat_this_host.py; C++ in src/analysis/).
Writes models/beat_this_final0.onnx + .json, then compares ONNX with PyTorch (CPU)
on random input of a full and a short chunk. Beat This! code and weights: MIT.
"""

from __future__ import annotations

import json
import sys
import time
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
import torch
from torch import nn

REPO = Path(__file__).resolve().parents[2]
CHECKPOINT = "final0"
NAME = f"beat_this_{CHECKPOINT}"
OPSET = 17
CHUNK = 1500


class Core(nn.Module):
    def __init__(self, model: nn.Module):
        super().__init__()
        self.m = model

    def forward(self, spect):
        out = self.m(spect)
        return out["beat"], out["downbeat"]


def db(diff: np.ndarray, ref: np.ndarray) -> float:
    return float(10 * np.log10(np.sum(diff.astype(np.float64) ** 2) / np.sum(ref.astype(np.float64) ** 2)))


def main() -> int:
    from beat_this.inference import load_model

    model = load_model(CHECKPOINT, "cpu")
    core = Core(model).eval()
    onnx_path = REPO / "models" / f"{NAME}.onnx"
    onnx_path.parent.mkdir(exist_ok=True)

    example = torch.randn(1, CHUNK, 128)
    start = time.perf_counter()
    with torch.no_grad():
        torch.onnx.export(core, (example,), str(onnx_path), input_names=["spect"],
                          output_names=["beat", "downbeat"], opset_version=OPSET, dynamo=False,
                          dynamic_axes={"spect": {1: "frames"}, "beat": {1: "frames"}, "downbeat": {1: "frames"}})
    print(f"exported in {time.perf_counter() - start:.1f} s: {onnx_path} ({onnx_path.stat().st_size / 1e6:.0f} MB)")
    onnx.checker.check_model(str(onnx_path))

    session = ort.InferenceSession(str(onnx_path), providers=["CPUExecutionProvider"])
    rng = np.random.default_rng(0)
    worst = -1e9
    for frames in (CHUNK, 437):
        x = (2.0 + rng.standard_normal((1, frames, 128))).astype(np.float32)  # log-mel values are ~0..8
        with torch.no_grad():
            ref = [t.numpy() for t in core(torch.from_numpy(x))]
        got = session.run(["beat", "downbeat"], {"spect": x})
        for name, r, g in zip(("beat", "downbeat"), ref, got):
            assert g.shape == r.shape, (g.shape, r.shape)
            d = db(g - r, r)
            worst = max(worst, d)
            print(f"  {frames} frames, {name}: ONNX vs PyTorch {d:.1f} dB")
    passed = worst < -80
    print("PASS" if passed else "FAIL", f"(worst {worst:.1f} dB, limit -80 dB)")

    meta = {
        "model": NAME,
        "onnx": onnx_path.name,
        "opset": OPSET,
        "licence": "MIT (Beat This! code and weights, CPJKU)",
        "sample_rate": 22050,
        "nfft": 1024,
        "hop": 441,
        "fps": 50,
        "mels": 128,
        "f_min": 30,
        "f_max": 11000,
        "mel_scale": "slaney",
        "stft_normalized": "frame_length",
        "power": 1,
        "log_multiplier": 1000,
        "chunk_frames": CHUNK,
        "border_frames": 6,
        "inputs": {"spect": [1, "frames", 128]},
        "outputs": {"beat": [1, "frames"], "downbeat": [1, "frames"]},
        "exported_with": {"torch": torch.__version__, "onnx": onnx.__version__},
    }
    (onnx_path.with_suffix(".json")).write_text(json.dumps(meta, indent=2))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
