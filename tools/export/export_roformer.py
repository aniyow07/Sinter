"""Export a RoFormer vocal network to ONNX.

    uv run --project tools tools/export/export_roformer.py [--model kim]

Models (checkpoint + yaml in models/, not committed):
  kim     Mel-Band RoFormer, Kimberley Jensen (MelBandRoformer.ckpt + .yaml; MIT, from
          huggingface.co/KimberleyJSN/melbandroformer, yaml from her GitHub repo)
Writes models/<name>.onnx and models/<name>.json (the settings roformer_host.py / the
C++ app need). Every RoFormer here has the same network interface, so the host code is shared.
(BS-RoFormer viperx was used until 2026-12; dropped because its weights have no licence.)
Then run parity_roformer.py --model <same>.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import numpy as np
import onnx
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).parent))
from roformer.blocks import use_fused_attention  # noqa: E402
from roformer.mel_band_roformer import load_mel_band_roformer  # noqa: E402
from roformer_host import RoformerConfig, features  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OPSET = 17
OVERLAP = 4  # chunks covering each sample (Kim's yaml says 2; 4 hides chunk seams better)


@dataclass(frozen=True)
class Spec:
    name: str        # models/<name>.onnx / .json
    checkpoint: str  # models/<checkpoint>.ckpt / .yaml
    loader: Callable
    title: str


MODELS = {
    "kim": Spec("mel_band_roformer_kim", "MelBandRoformer", load_mel_band_roformer, "Mel-Band RoFormer (Kim)"),
}
DEFAULT = "kim"


class RoformerCore(nn.Module):
    """features (1, T, F*S*2) -> mask (1, 1, T, F*S*2). See roformer_host.py."""

    def __init__(self, model: nn.Module):
        super().__init__()
        self.m = model

    def forward(self, features):
        return self.m.core(features)


def load(key: str = DEFAULT, models_dir: Path = REPO / "models") -> tuple[nn.Module, RoformerConfig, Spec]:
    spec = MODELS[key]
    model, config = spec.loader(models_dir / f"{spec.checkpoint}.ckpt", models_dir / f"{spec.checkpoint}.yaml")
    inference = config["inference"]
    frames = inference["dim_t"] if "dim_t" in inference else inference["chunk_size"] // model.hop + 1
    cfg = RoformerConfig(
        sample_rate=config["audio"]["sample_rate"] if "audio" in config else config["model"]["sample_rate"],
        channels=model.audio_channels,
        nfft=model.n_fft,
        hop=model.hop,
        frames=frames,
        overlap=OVERLAP,
        target=config["training"]["target_instrument"].lower(),
    )
    assert not model.normalized and model.num_stems == 1
    assert cfg.feature_size == model.feature_size
    return model, cfg, spec


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", choices=MODELS, default=DEFAULT)
    parser.add_argument("--out", type=Path, default=REPO / "models")
    parser.add_argument("--unfused", action="store_true",
                        help="plain MatMul/Softmax attention (slow on the GPU: builds the full score table)")
    args = parser.parse_args()

    model, cfg, spec = load(args.model)
    NAME, CHECKPOINT = spec.name, spec.checkpoint
    use_fused_attention(model, not args.unfused)
    core = RoformerCore(model).eval()
    chunk = (0.1 * np.random.default_rng(0).standard_normal((cfg.channels, cfg.chunk_samples))).astype(np.float32)
    x, _ = features(chunk, cfg)
    assert x.shape == (1, cfg.frames, cfg.feature_size), x.shape

    onnx_path = args.out / (f"{NAME}_unfused.onnx" if args.unfused else f"{NAME}.onnx")
    print(f"exporting {NAME}: features {x.shape} -> {onnx_path}")
    start = time.perf_counter()
    with torch.no_grad():
        torch.onnx.export(core, (torch.from_numpy(x),), str(onnx_path), input_names=["features"],
                          output_names=["mask"], opset_version=OPSET, dynamo=False,
                          custom_opsets={"com.microsoft": 1})
    print(f"exported in {time.perf_counter() - start:.1f} s")
    onnx.checker.check_model(str(onnx_path))
    print("onnx checker: ok")

    meta = {
        "model": NAME,
        "title": spec.title,
        "checkpoint": CHECKPOINT,
        "onnx": onnx_path.name,
        "opset": OPSET,
        "attention": "plain" if args.unfused else "com.microsoft.MultiHeadAttention (ONNX Runtime contrib op)",
        "sample_rate": cfg.sample_rate,
        "channels": cfg.channels,
        "target": cfg.target,
        "nfft": cfg.nfft,
        "hop": cfg.hop,
        "stft_normalized": False,
        "frames": cfg.frames,
        "chunk_samples": cfg.chunk_samples,
        "overlap": cfg.overlap,
        "step": cfg.step,
        "chunk_window": "hamming (symmetric)",
        "input_peak": cfg.input_peak,
        "inputs": {"features": [1, cfg.frames, cfg.feature_size]},
        "outputs": {"mask": [1, 1, cfg.frames, cfg.feature_size]},
        "feature_order": "[freq][channel][re, im]",
        "exported_with": {"torch": torch.__version__, "onnx": onnx.__version__},
    }
    (args.out / f"{NAME}.json").write_text(json.dumps(meta, indent=2))
    print(f"wrote {args.out / f'{NAME}.json'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
