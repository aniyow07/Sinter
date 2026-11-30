"""Split a song with the official demucs, as its command line does (for listening comparisons).

    uv run --project tools tools/export/demucs_official.py "data/songs/<song>.mp3"

Writes data/parity/<song>/<name>/<stem>.wav (default name: official). Same steps as `demucs -n htdemucs`
(normalise, apply_model with 1 random shift, 25% overlap, GPU if available), but
saves with soundfile: the demucs CLI's own saver needs torchcodec, which we skip.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
import torch

sys.path.insert(0, str(Path(__file__).parent))
from demucs.apply import apply_model  # noqa: E402
from demucs.pretrained import get_model  # noqa: E402
from parity_htdemucs import load_song  # noqa: E402

REPO = Path(__file__).resolve().parents[2]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("song", type=Path)
    parser.add_argument("--model", default="htdemucs")
    parser.add_argument("--shifts", type=int, default=1, help="random time shifts averaged (CLI default 1)")
    parser.add_argument("--cpu", action="store_true", help="run on the CPU (exact float32)")
    parser.add_argument("--name", default="official", help="output folder name")
    args = parser.parse_args()

    model = get_model(args.model)  # a bag: htdemucs has 1 network, htdemucs_ft has 4 (one per stem)
    model.eval()
    sample_rate, sources = model.samplerate, list(model.sources)
    device = "cuda" if torch.cuda.is_available() and not args.cpu else "cpu"

    wav = torch.from_numpy(load_song(args.song, sample_rate, None))
    ref = wav.mean(0)
    wav = (wav - ref.mean()) / ref.std()
    with torch.no_grad():
        stems = apply_model(model, wav[None], shifts=args.shifts, split=True, overlap=0.25, device=device)[0]
    stems = stems * ref.std() + ref.mean()

    out_dir = REPO / "data" / "parity" / args.song.stem / args.name
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, stem in zip(sources, stems.cpu().numpy()):
        sf.write(str(out_dir / f"{name}.wav"), stem.T.astype(np.float32), sample_rate, subtype="FLOAT")
    print(f"wrote {out_dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
