"""Export SongFormer (section boundaries and labels) and its two encoders, MuQ and MusicFM, to ONNX.

    uv run --project tools tools/export/export_songformer.py

Writes to models/ (nothing here is committed; re-run this script to recreate them):

    songformer_muq_mel.onnx, songformer_muq_front.onnx, songformer_muq_encoder.onnx
    songformer_musicfm_mel.onnx, songformer_musicfm_front.onnx, songformer_musicfm_encoder.onnx
    songformer_head.onnx
    songformer.json      settings and label names the host code needs

See songformer_core.py for what each piece does, songformer_host.py for how they are chained.
Then run parity_songformer.py.
"""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

import onnx
import torch

sys.path.insert(0, str(Path(__file__).parent))
import songformer_core as core  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
OPSET = 17
WINDOW_SECONDS = 420   # infer.py: win_size = hop_size = 420
PIECE_SECONDS = 30
FRONT_CHUNK = 4000     # mel frames per front-end run (40 s, so a 30 s piece is one run); a multiple of 4.
                       # Measured on the RTX 5050: 1000 and 2000 fragment the shared GPU pool more, 6000 needs more.


def export(module: torch.nn.Module, example: tuple, path: Path, inputs: list[str], outputs: list[str],
           axes: dict[str, dict[int, str]]) -> None:
    print(f"exporting {path.name}: {[tuple(x.shape) for x in example]}")
    start = time.perf_counter()
    with torch.no_grad():
        torch.onnx.export(module.eval(), example, str(path), input_names=inputs, output_names=outputs,
                          dynamic_axes=axes, opset_version=OPSET, dynamo=False)
    onnx.checker.check_model(str(path))
    print(f"  {time.perf_counter() - start:.1f} s, {path.stat().st_size / 1e6:.0f} MB, onnx checker ok")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=REPO / "models")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    torch.manual_seed(0)
    wave = 0.1 * torch.randn(1, core.SAMPLE_RATE * 20)  # any length works: every time axis is dynamic

    encoders = {}
    for name, loader in (("muq", core.load_muq), ("musicfm", core.load_musicfm)):
        model = loader()
        mel_net, front_net, encoder_net = core.LogMel(model), core.Front(model), core.Encoder(model, fused=True)
        with torch.no_grad():
            mel = mel_net(wave)
            hidden = front_net(mel)
        stem = f"songformer_{name}"
        export(mel_net, (wave,), args.out / f"{stem}_mel.onnx", ["wave"], ["mel"],
               {"wave": {1: "samples"}, "mel": {2: "frames"}})
        export(front_net, (mel,), args.out / f"{stem}_front.onnx", ["mel"], ["hidden"],
               {"mel": {2: "frames"}, "hidden": {1: "steps"}})
        export(encoder_net, (hidden,), args.out / f"{stem}_encoder.onnx", ["hidden"], ["embedding"],
               {"hidden": {1: "steps"}, "embedding": {1: "steps"}})
        encoders[name] = {"mel": f"{stem}_mel.onnx", "front": f"{stem}_front.onnx", "encoder": f"{stem}_encoder.onnx"}
        del model, mel_net, front_net, encoder_net

    model, hp = core.load_head()
    dataset_id, label_ids, labels = core.allowed_labels()
    head = core.Head(model, dataset_id, label_ids)
    embeddings = torch.randn(1, 600, int(hp.input_dim_raw))
    export(head, (embeddings,), args.out / "songformer_head.onnx", ["embeddings"], ["boundary", "function"],
           {"embeddings": {1: "steps"}, "boundary": {1: "frames"}, "function": {1: "frames"}})

    meta = {
        "model": "SongFormer + MuQ-large-msd-iter + MusicFM (msd)",
        "opset": OPSET,
        "attention": "com.microsoft.MultiHeadAttention (ONNX Runtime contrib op) in the encoders",
        "sample_rate": core.SAMPLE_RATE,
        "hop": core.HOP,
        "subsample": core.SUBSAMPLE,
        "front_context": core.FRONT_CONTEXT,
        "front_chunk": FRONT_CHUNK,
        "window_seconds": WINDOW_SECONDS,
        "piece_seconds": PIECE_SECONDS,
        "frame_rate": float(hp.frame_rates),
        "local_maxima_filter_size": int(hp.local_maxima_filter_size),
        "peak_window_seconds": 12,
        "dataset": core.DATASET_LABEL,
        "labels": labels,
        "encoders": encoders,
        "embedding_order": ["musicfm_30s", "muq_30s", "musicfm_420s", "muq_420s"],
        "head": "songformer_head.onnx",
        "exported_with": {"torch": torch.__version__, "onnx": onnx.__version__},
    }
    (args.out / "songformer.json").write_text(json.dumps(meta, indent=2))
    print(f"wrote {args.out / 'songformer.json'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
