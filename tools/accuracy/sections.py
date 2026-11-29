"""SongFormer section detection (MuQ weights are CC-BY-NC 4.0: fine because Sinter is free; credit MuQ and SongFormer in the app).

SongFormer lives in tools/vendor/SongFormer (gitignored). Its infer.py needs a specific working
directory and sys.path, and loading its three models takes about two minutes and most of an 8 GB
GPU, so it runs once for all songs in a separate process (songformer_runner.py) after separation
and beat tracking have released the GPU.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

VENDOR = Path(__file__).resolve().parents[1] / "vendor" / "SongFormer"
SRC = VENDOR / "src" / "SongFormer"
RUNNER = Path(__file__).with_name("songformer_runner.py")
LOAD_TIMEOUT = 600       # seconds for loading the models
SONG_TIMEOUT = 300       # extra seconds allowed per song


class SectionsUnavailable(RuntimeError):
    pass


def detect_sections(paths: list[Path]) -> dict[Path, list[tuple[float, float, str]]]:
    """Run SongFormer on every path. Returns (start, end, label) segments per song that worked."""
    if not SRC.exists():
        raise SectionsUnavailable(f"SongFormer not found at {SRC}")
    if not paths:
        return {}
    with tempfile.TemporaryDirectory(prefix="songformer-") as tmp:
        out_dir = Path(tmp)
        env = dict(os.environ)
        env["PYTHONPATH"] = os.pathsep.join([str(SRC), str(SRC.parent / "third_party"), str(SRC / "infer")])
        cmd = [sys.executable, str(RUNNER), "--out", str(out_dir), *[str(p.resolve()) for p in paths]]
        try:
            proc = subprocess.run(cmd, cwd=SRC, env=env, timeout=LOAD_TIMEOUT + SONG_TIMEOUT * len(paths))
        except subprocess.TimeoutExpired:
            raise SectionsUnavailable("SongFormer timed out") from None
        if proc.returncode != 0:
            raise SectionsUnavailable(f"SongFormer runner exited with code {proc.returncode}")

        result: dict[Path, list[tuple[float, float, str]]] = {}
        for p in paths:
            out = out_dir / f"{p.stem}.json"
            if out.exists():   # infer.py logs failures instead of raising, so a missing file means it failed
                segs = json.loads(out.read_text(encoding="utf-8"))
                result[p] = [(float(s["start"]), float(s["end"]), str(s["label"])) for s in segs]
        return result
