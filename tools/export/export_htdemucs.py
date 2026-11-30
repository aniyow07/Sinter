"""Export the htdemucs network to ONNX.

    uv run --project tools tools/export/export_htdemucs.py

Writes models/htdemucs.onnx (+ external weights file if large) and
models/htdemucs.json (the settings the host code needs). Neither is committed;
re-run this script to recreate them. Then run parity_htdemucs.py.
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

sys.path.insert(0, str(Path(__file__).parent))
from demucs_host import network_inputs  # noqa: E402
from htdemucs_core import HTDemucsCore, config_from_model, load_htdemucs  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OPSET = 17


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--model", default="htdemucs")
    parser.add_argument("--out", type=Path, default=REPO / "models")
    parser.add_argument("--dynamo", action="store_true", help="use the torch.export-based exporter")
    args = parser.parse_args()

    model = load_htdemucs(args.model)
    cfg = config_from_model(model)
    core = HTDemucsCore(model).eval()

    rng = np.random.default_rng(0)
    chunk = (0.1 * rng.standard_normal((cfg.channels, cfg.segment_samples))).astype(np.float32)
    mix, mag = network_inputs(chunk, cfg)
    example = (torch.from_numpy(mix), torch.from_numpy(mag))

    args.out.mkdir(parents=True, exist_ok=True)
    onnx_path = args.out / f"{args.model}.onnx"
    print(f"exporting {args.model}: mix {tuple(mix.shape)}, mag {tuple(mag.shape)} -> {onnx_path}")
    # nn.MultiheadAttention's inference fast path (aten::_native_multi_head_attention)
    # has no ONNX export; the regular path computes the same thing.
    torch.backends.mha.set_fastpath_enabled(False)
    start = time.perf_counter()
    with torch.no_grad():
        torch.onnx.export(
            core,
            example,
            str(onnx_path),
            input_names=["mix", "mag"],
            output_names=["freq_out", "time_out"],
            opset_version=OPSET,
            dynamo=args.dynamo,
        )
    print(f"exported in {time.perf_counter() - start:.1f} s")

    onnx.checker.check_model(str(onnx_path))
    print("onnx checker: ok")

    meta = {
        "model": args.model,
        "onnx": onnx_path.name,
        "opset": OPSET,
        "sample_rate": cfg.sample_rate,
        "channels": cfg.channels,
        "sources": list(cfg.sources),
        "segment_samples": cfg.segment_samples,
        "nfft": cfg.nfft,
        "hop": cfg.hop,
        "freq_bins": cfg.freq_bins,
        "frames": cfg.frames,
        "overlap": cfg.overlap,
        "inputs": {"mix": [1, cfg.channels, cfg.segment_samples],
                   "mag": [1, 2 * cfg.channels, cfg.freq_bins, cfg.frames]},
        "outputs": {"freq_out": [1, len(cfg.sources), 2 * cfg.channels, cfg.freq_bins, cfg.frames],
                    "time_out": [1, len(cfg.sources), cfg.channels, cfg.segment_samples]},
        "exported_with": {"torch": torch.__version__, "onnx": onnx.__version__},
    }
    (args.out / f"{args.model}.json").write_text(json.dumps(meta, indent=2))
    print(f"wrote {args.out / f'{args.model}.json'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
