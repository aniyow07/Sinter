"""Sinter Step 0 accuracy test.

Runs beat, Beat 1, tempo, key and section detection on your songs and scores them against
your hand-written answer key.

    uv run --project tools tools/accuracy/run.py
    uv run --project tools tools/accuracy/run.py --songs data/songs --answers data/answers.toml

Stems and detector output are cached in data/step0-cache/<file hash>/, so re-runs only re-score.
"""

from __future__ import annotations

import argparse
import sys
import time
from datetime import datetime
from pathlib import Path

import numpy as np

from answers import AnswerKeyError, load_answers
from detect import Analysis, BeatTracker, Separator, estimate_key, file_hash, load_audio
from report import SongResult, write_report
from scoring import score_beat1, score_key, score_sections, score_tempo

ROOT = Path(__file__).resolve().parents[2]
AUDIO_EXT = {".mp3", ".wav", ".flac"}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--songs", type=Path, default=ROOT / "data" / "songs")
    ap.add_argument("--answers", type=Path, default=ROOT / "data" / "answers.toml")
    ap.add_argument("--cache", type=Path, default=ROOT / "data" / "step0-cache")
    ap.add_argument("--out", type=Path, default=ROOT / "data" / "reports")
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--no-sections", action="store_true", help="skip SongFormer")
    ap.add_argument("--reanalyze", action="store_true", help="ignore cached detector output (stems stay cached)")
    args = ap.parse_args()

    try:
        songs = load_answers(args.answers)
    except FileNotFoundError:
        print(f"Answer key not found: {args.answers}\nCopy tools/accuracy/answers.example.toml there and fill it in.")
        return 2
    except AnswerKeyError as e:
        print(f"Answer key problem: {e}")
        return 2

    problems: list[str] = []
    on_disk = {p.name for p in args.songs.glob("*") if p.suffix.lower() in AUDIO_EXT} if args.songs.exists() else set()
    for name in sorted(on_disk - {s.file for s in songs}):
        problems.append(f"{name}: in the songs folder but not in the answer key")
    todo = []
    for s in songs:
        path = args.songs / s.file
        if not path.exists():
            problems.append(f"{s.file}: in the answer key but the file is missing")
        else:
            todo.append((s, path))
    if not todo:
        print("No songs to test.")
        for p in problems:
            print(" -", p)
        return 2

    sections_unavailable: str | None = "turned off with --no-sections" if args.no_sections else None
    t_start = time.time()

    # Pass 1: separation, beats and key per song (cached per file hash).
    separator = tracker = None
    analyses: dict[Path, tuple[Path, Analysis]] = {}
    for i, (song, path) in enumerate(todo, start=1):
        print(f"[{i}/{len(todo)}] {song.file}", flush=True)
        cache_dir = args.cache / file_hash(path)
        analysis = None if args.reanalyze else Analysis.load(cache_dir / "analysis.json")
        try:
            if analysis is None:
                separator = separator or Separator(args.device)
                tracker = tracker or BeatTracker(args.device)
                mix = load_audio(path, separator.sr)
                stems = separator.stems(mix, cache_dir)
                analysis = Analysis(duration=len(mix) / separator.sr)
                for src, audio in (("mix", mix), ("drums", stems["drums"])):
                    b, d = tracker(audio, separator.sr)
                    analysis.beats[src], analysis.downbeats[src] = b, d
                k = estimate_key(stems["bass"] + stems["other"], separator.sr)
                analysis.key = {"key": k.key, "confidence": k.confidence, "tuning_cents": k.tuning_cents}
                analysis.save(cache_dir / "analysis.json")
        except Exception as e:  # keep going; one bad file shouldn't stop the run
            problems.append(f"{song.file}: failed ({type(e).__name__}: {e})")
            print(f"   failed: {e}")
            continue
        analyses[path] = (cache_dir, analysis)

    # Pass 2: SongFormer, once for every song that has sections in the answer key and none cached.
    need = [p for s, p in todo if s.sections and p in analyses and analyses[p][1].sections is None]
    if need and sections_unavailable is None:
        del separator, tracker
        _free_gpu()
        print(f"Sections: running SongFormer on {len(need)} songs (loading takes about 2 minutes)", flush=True)
        from sections import SectionsUnavailable, detect_sections
        try:
            found = detect_sections(need)
            for p in need:
                cache_dir, analysis = analyses[p]
                if p in found:
                    analysis.sections = [list(seg) for seg in found[p]]
                    analysis.save(cache_dir / "analysis.json")
                else:
                    problems.append(f"{p.name}: SongFormer produced no output")
        except SectionsUnavailable as e:
            sections_unavailable = f"SongFormer not available: {e}"

    # Scoring.
    results: list[SongResult] = []
    for song, path in todo:
        if path not in analyses:
            continue
        analysis = analyses[path][1]
        r = SongResult(song.file, song.genre, song.bpm, song.key)
        for src in ("mix", "drums"):
            beats = np.array(analysis.beats[src])
            downbeats = np.array(analysis.downbeats[src])
            r.tempo[src] = score_tempo(song.bpm, beats)
            r.beat1[src] = score_beat1(song.beat1, beats, downbeats, song.meter)
        r.key = score_key(song.key, analysis.key["key"])
        r.key_confidence = analysis.key["confidence"]
        r.tuning_cents = analysis.key["tuning_cents"]
        if song.sections and analysis.sections:
            r.sections = score_sections([(s.at, s.label) for s in song.sections],
                                        [tuple(x) for x in analysis.sections], analysis.duration)
        elif song.sections:
            r.sections_note = sections_unavailable or "no sections detected"
        results.append(r)

    if not results:
        print("Every song failed; no report written.")
        for p in problems:
            print(" -", p)
        return 1
    if sections_unavailable and any(s.sections for s, _ in todo):
        problems.append(f"Sections not scored: {sections_unavailable}")

    if not any(s.sections for s, _ in todo):
        sections_setting = "not run (no songs with sections in the answer key)"
    elif sections_unavailable:
        sections_setting = f"not run ({sections_unavailable})"
    else:
        sections_setting = "SongFormer"   # this run, or cached from an earlier one

    stamp = datetime.now().strftime("%Y-%m-%d_%H%M")
    settings = {
        "songs": str(args.songs), "answer key": str(args.answers), "device": args.device,
        "separation": "htdemucs (4 stems)", "beats": "Beat This! final0, no DBN, on mix and drums stem",
        "key": "Krumhansl-Kessler chroma templates on bass + other", "sections": sections_setting,
        "run time": f"{time.time() - t_start:.0f} s",
    }
    md, csv_path = write_report(results, problems, args.out, stamp, settings)
    print(f"\nReport: {md}\nCSV:    {csv_path}")
    return 0


def _free_gpu() -> None:
    try:
        import gc

        import torch

        gc.collect()
        if torch.cuda.is_available():
            torch.cuda.empty_cache()
    except ImportError:
        pass


if __name__ == "__main__":
    sys.exit(main())
