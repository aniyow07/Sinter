"""Run SongFormer once on many songs. Called by sections.py; not meant to be run by hand.

    python songformer_runner.py --out <dir> <abs song path> ...

sections.py sets cwd to tools/vendor/SongFormer/src/SongFormer (infer.py loads ckpts/ and configs/
relative to it) and PYTHONPATH to that folder + ../third_party + ./infer. Writes <stem>.json per
song into --out. Always exits 0 after inference: infer.py logs per-song failures instead of
raising, and sections.py treats a missing JSON as a failure for that song.
"""

import argparse
import queue
from argparse import Namespace

import numpy as np
import scipy

scipy.inf = np.inf  # msaf still uses scipy.inf, removed in SciPy 1.12; patch before anything imports it

import infer  # noqa: E402  (tools/vendor/SongFormer/src/SongFormer/infer/infer.py, via PYTHONPATH)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("songs", nargs="+")
    a = ap.parse_args()

    args = Namespace(
        output_dir=a.out,
        win_size=420,
        hop_size=420,
        num_classes=128,
        model="SongFormer",
        checkpoint="SongFormer.safetensors",
        config_path="SongFormer.yaml",
        no_rule_post_processing=False,  # keep infer.py's rule post-processing on
    )

    # infer.inference() reads paths from the input queue until it gets a falsy item, and puts one
    # None on the output queue per song. Running it in this process (like infer.py --debug does)
    # loads MuQ, MusicFM and SongFormer only once for all songs.
    q_in, q_out = queue.Queue(), queue.Queue()
    for song in a.songs:
        q_in.put(song)
    q_in.put(None)
    infer.inference(0, q_in, q_out, args)  # rank 0 -> cuda:0
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
