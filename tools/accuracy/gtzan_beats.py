"""Beat and Beat 1 accuracy on GTZAN (1,000 30-s clips, 10 genres): old peak picking vs the bar decoder.

Data (not committed, data/ is gitignored):
    data/gtzan/genres/<genre>/<genre>.000NN.wav     audio (marsyas/gtzan on Hugging Face)
    data/gtzan/annotations/*/beats/gtzan_<genre>_000NN.beats   "time<TAB>beat in bar" (TempoBeatDownbeat)

Both methods get the same Beat This! probabilities (models/beat_this_final0.onnx, CPU), so only the
step from probabilities to beats differs. Scores, per clip then averaged per genre:
    any-level F  beat F, also counting beats at double or half speed
    beat F       F-measure, a beat counts when within 70 ms of an annotated one (the MIREX window)
    Beat 1 F     the same for Beat 1s
    continuity   share of annotated beats inside the longest run of consecutive correct beats
                 (all decoded beats in the run within 70 ms, no extra or missing ones)
    shaky        share of clips the library would mark "check"

    uv run --project tools tools/accuracy/gtzan_beats.py [--limit N]
Report: data/reports/gtzan_beats.md, per clip: data/reports/gtzan_beats.csv.
Network output is cached in data/gtzan/logits/ (later runs take seconds per clip less).
"""

from __future__ import annotations

import argparse
import sys
import time
from collections import defaultdict
from pathlib import Path

import numpy as np
import onnxruntime as ort
import soundfile as sf
import soxr

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools" / "export"))
import beat_decoder as dec  # noqa: E402
import beat_this_host as host  # noqa: E402

WINDOW = 0.07


def f_measure(est: np.ndarray, ref: np.ndarray) -> float:
    if len(ref) == 0 and len(est) == 0:
        return 1.0
    if len(ref) == 0 or len(est) == 0:
        return 0.0
    used = np.zeros(len(est), dtype=bool)
    hits = 0
    for r in ref:  # one estimate per reference, nearest unused within the window
        d = np.abs(est - r)
        d[used] = np.inf
        i = int(np.argmin(d))
        if d[i] <= WINDOW:
            used[i] = True
            hits += 1
    p, r = hits / len(est), hits / len(ref)
    return 0.0 if hits == 0 else 2 * p * r / (p + r)


def any_level_f(est: np.ndarray, ref: np.ndarray) -> float:
    """Beat F, also accepting the beats at double or half speed (either phase): the tempo is then
    off by 2x, which the dev panel's x2 / /2 buttons fix by hand."""
    tries = [est, est[::2], est[1::2]]
    if len(est) >= 2:
        tries.append(np.sort(np.concatenate([est, (est[1:] + est[:-1]) / 2])))
    return max(f_measure(t, ref) for t in tries)


def continuity(est: np.ndarray, ref: np.ndarray) -> float:
    """Longest run of annotated beats each matched by exactly one decoded beat, with no decoded
    beat in between, as a share of all annotated beats."""
    if len(ref) == 0 or len(est) == 0:
        return 0.0
    best = run = 0
    j = 0
    for i, r in enumerate(ref):
        k = int(np.argmin(np.abs(est - r)))
        ok = abs(est[k] - r) <= WINDOW
        if ok and i > 0 and run > 0:
            ok = k == j + 1  # the next decoded beat, nothing extra or missing between
        run = run + 1 if ok else 0
        if ok:
            j = k
        best = max(best, run)
    return best / len(ref)


def shaky(beats: np.ndarray, downs: np.ndarray) -> bool:
    """Same rule as analysis::beatQuality (src/analysis/beat_tracker.cpp)."""
    odd = irr = 0.0
    if len(beats) >= 3:
        g = np.diff(beats)
        odd = float(np.mean(np.abs(g - np.median(g)) > 0.15 * np.median(g)))
    idx = np.searchsorted(beats, downs - 1e-9)
    if len(idx) >= 2:
        bars = np.diff(idx)
        irr = 1.0 - np.bincount(bars).max() / len(bars)
    return odd > 0.05 or irr > 0.05


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--limit", type=int, default=0, help="clips per genre (0: all)")
    args = parser.parse_args()

    root = REPO / "data" / "gtzan"
    notes = next(root.glob("annotations/*/beats"))
    session = ort.InferenceSession(str(REPO / "models" / "beat_this_final0.onnx"), providers=["CPUExecutionProvider"])
    network = lambda x: session.run(["beat", "downbeat"], {"spect": x.astype(np.float32)})  # noqa: E731
    cfg = host.BeatConfig()
    sig = lambda x: 1.0 / (1.0 + np.exp(-x.astype(np.float64)))  # noqa: E731

    scores: dict[str, dict[str, list[float]]] = defaultdict(lambda: defaultdict(list))
    start = time.perf_counter()
    clips = sorted(p for p in (root / "genres").glob("*/*.wav") if not p.name.startswith("._"))  # no macOS ._ files
    counts: dict[str, int] = defaultdict(int)
    columns = [f"{m} {k}" for m in ("old", "new") for k in ("beat F", "any-level F", "Beat 1 F", "continuity", "shaky")]
    rows = ["clip," + ",".join(columns)]
    for n, clip in enumerate(clips):
        genre, number = clip.stem.split(".")
        if args.limit and counts[genre] >= args.limit:
            continue
        note = notes / f"gtzan_{genre}_{number}.beats"
        if not note.exists():
            continue
        ref = np.loadtxt(note, ndmin=2)
        ref_beats = ref[:, 0]
        ref_downs = ref[ref[:, 1] == 1, 0] if ref.shape[1] > 1 else None  # a few files have no bar positions

        mono = None
        if not (root / "logits" / f"{clip.stem}.npz").exists():
            try:
                y, sr = sf.read(clip, dtype="float32", always_2d=True)
            except sf.LibsndfileError as error:  # jazz.00054 is broken in GTZAN
                print(f"skipped {clip.name}: {error}", flush=True)
                continue
            mono = soxr.resample(y.mean(axis=1), sr, cfg.sample_rate) if sr != cfg.sample_rate else y.mean(axis=1)
        counts[genre] += 1
        cache = root / "logits" / f"{clip.stem}.npz"  # network output, so later runs skip the network
        if cache.exists():
            z = np.load(cache)
            bl, dl = z["beat"], z["down"]
        else:
            bl, dl = host.frame_logits(host.log_mel(mono, cfg), network, cfg)
            cache.parent.mkdir(exist_ok=True)
            np.savez(cache, beat=bl, down=dl)
        old_b, old_d = host.beats_from_logits(bl, dl, cfg)
        new_b, new_d = dec.decode_beats(sig(bl), sig(dl))
        for name, b, d in (("old", np.asarray(old_b), np.asarray(old_d)), ("new", new_b, new_d)):
            s = scores[genre]
            s[f"{name} beat F"].append(f_measure(b, ref_beats))
            s[f"{name} any-level F"].append(any_level_f(b, ref_beats))
            s[f"{name} Beat 1 F"].append(f_measure(d, ref_downs) if ref_downs is not None else np.nan)
            s[f"{name} continuity"].append(continuity(b, ref_beats))
            s[f"{name} shaky"].append(float(shaky(b, d)))
        rows.append(f"{clip.stem}," + ",".join(f"{scores[genre][k][-1]:.4f}" for k in columns))
        if sum(counts.values()) % 50 == 0:
            print(f"{sum(counts.values())} clips, {time.perf_counter() - start:.0f} s", flush=True)

    keys = ["beat F", "any-level F", "Beat 1 F", "continuity", "shaky"]
    lines = ["# GTZAN beats: peak picking (old) vs bar decoder (new)", "",
             f"{sum(counts.values())} clips. F: within 70 ms. Any-level: double or half tempo also counts. Continuity: longest correct run / all beats.", "",
             "| Genre | Clips | " + " | ".join(f"{k} old | {k} new" for k in keys) + " |",
             "|---|---|" + "---|---|" * len(keys)]
    total: dict[str, list[float]] = defaultdict(list)
    for genre in sorted(scores):
        s = scores[genre]
        row = [genre, str(counts[genre])]
        for k in keys:
            for m in ("old", "new"):
                row.append(f"{np.nanmean(s[f'{m} {k}']):.3f}")
                total[f"{m} {k}"].extend(s[f"{m} {k}"])
        lines.append("| " + " | ".join(row) + " |")
    row = ["**all**", str(sum(counts.values()))]
    for k in keys:
        for m in ("old", "new"):
            row.append(f"**{np.nanmean(total[f'{m} {k}']):.3f}**")
    lines.append("| " + " | ".join(row) + " |")
    report = REPO / "data" / "reports" / "gtzan_beats.md"
    report.parent.mkdir(parents=True, exist_ok=True)
    (report.parent / "gtzan_beats.csv").write_text("\n".join(rows) + "\n", encoding="utf-8")
    report.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))
    print(f"\n{time.perf_counter() - start:.0f} s, report: {report}")


if __name__ == "__main__":
    main()
