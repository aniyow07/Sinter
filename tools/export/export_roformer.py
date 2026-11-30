"""Export the BS-RoFormer vocal network (viperx, ep 317) to ONNX.

    uv run --project tools tools/export/export_roformer.py

Reads models/<checkpoint>.ckpt + .yaml (not committed; the audio-separator download),
writes models/bs_roformer_viperx.onnx and models/bs_roformer_viperx.json (the
settings roformer_host.py / the C++ app need). Then run parity_roformer.py.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

import numpy as np
import onnx
import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).parent))
from roformer.bs_roformer import BSRoformer, load_bs_roformer, use_fused_attention  # noqa: E402
from roformer_host import RoformerConfig, features  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OPSET = 17
CHECKPOINT = "model_bs_roformer_ep_317_sdr_12.9755"
NAME = "bs_roformer_viperx"


class RoformerCore(nn.Module):
    """features (1, T, F*S*2) -> mask (1, 1, T, F*S*2). See roformer_host.py."""

    def __init__(self, model: BSRoformer):
        super().__init__()
        self.m = model

    def forward(self, features):
        return self.m.core(features)


def load(models_dir: Path = REPO / "models") -> tuple[BSRoformer, RoformerConfig]:
    model, config = load_bs_roformer(models_dir / f"{CHECKPOINT}.ckpt", models_dir / f"{CHECKPOINT}.yaml")
    cfg = RoformerConfig(
        sample_rate=config["audio"]["sample_rate"],
        channels=model.audio_channels,
        nfft=model.n_fft,
        hop=model.hop,
        frames=config["inference"]["dim_t"],
        overlap=config["inference"]["num_overlap"],
        target=config["training"]["target_instrument"].lower(),
    )
    assert not model.normalized and model.num_stems == 1
    assert cfg.feature_size == model.feature_size
    return model, cfg


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=REPO / "models")
    parser.add_argument("--unfused", action="store_true",
                        help="plain MatMul/Softmax attention (slow on the GPU: builds the full score table)")
    args = parser.parse_args()

    model, cfg = load()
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
