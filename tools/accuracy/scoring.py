"""Scoring of detected beats, Beat 1, tempo, key and sections against the answer key.

Every result is sorted into one of three outcomes, because that is what the test decides:
  ok      - correct, no fix needed
  button  - wrong, but one of the manual-fix buttons fixes it (x2 / /2, shift Beat 1)
  broken  - wrong in a way no button fixes
Pure functions only (numpy + mir_eval), so they can be unit tested without models.
"""

from __future__ import annotations

from dataclasses import dataclass

import mir_eval
import numpy as np

from keys import key_name, parse_key

TEMPO_TOL = 0.02        # +-2% counts as the right tempo
BEAT_TOL = 0.07         # +-70 ms, the usual beat-tracking window
BOUNDARY_TOL = 0.5      # +-0.5 s for section boundaries
LABEL_HOP = 0.1         # frame size for section label accuracy

OK, BUTTON, BROKEN = "ok", "button", "broken"
_RANK = {OK: 0, BUTTON: 1, BROKEN: 2}


def worst(*outcomes: str) -> str:
    return max(outcomes, key=_RANK.__getitem__)


# ---------------------------------------------------------------- tempo

@dataclass
class TempoResult:
    bpm: float | None
    category: str       # correct, double, half, wrong, no_beats
    outcome: str


def tempo_from_beats(beats: np.ndarray) -> float | None:
    if len(beats) < 3:
        return None
    return 60.0 / float(np.median(np.diff(beats)))


def score_tempo(ref_bpm: float, beats: np.ndarray) -> TempoResult:
    bpm = tempo_from_beats(beats)
    if bpm is None:
        return TempoResult(None, "no_beats", BROKEN)
    ratio = bpm / ref_bpm
    if abs(ratio - 1) <= TEMPO_TOL:
        return TempoResult(bpm, "correct", OK)
    if abs(ratio / 2 - 1) <= TEMPO_TOL:
        return TempoResult(bpm, "double", BUTTON)
    if abs(ratio * 2 - 1) <= TEMPO_TOL:
        return TempoResult(bpm, "half", BUTTON)
    return TempoResult(bpm, "wrong", BROKEN)


# ---------------------------------------------------------------- Beat 1

@dataclass
class Beat1Result:
    category: str       # correct, shift, inconsistent, off_grid, no_beats, not_given
    shift: int | None   # beats to move Beat 1 by (+ later, - earlier) for "shift"
    detail: str
    outcome: str


def _check_one(t: float, beats: np.ndarray, downbeats: np.ndarray) -> tuple[str, int | None, float]:
    if len(downbeats):
        d = float(np.min(np.abs(downbeats - t)))
        if d <= BEAT_TOL:
            return "correct", 0, d
    i = int(np.argmin(np.abs(beats - t)))
    d = abs(float(beats[i]) - t)
    if d > BEAT_TOL:
        return "off_grid", None, d
    if not len(downbeats):
        return "off_grid", None, d
    # position of downbeats on the beat list
    db_idx = np.array([int(np.argmin(np.abs(beats - x))) for x in downbeats])
    before = db_idx[db_idx <= i]
    if len(before):
        k = i - int(before.max())
    else:
        nxt = int(db_idx.min())
        bar = int(np.median(np.diff(db_idx))) if len(db_idx) > 1 else 4
        k = (i - nxt) % max(bar, 1)
    return "shift", k, d


def score_beat1(ref_times: list[float], beats: np.ndarray, downbeats: np.ndarray, meter: int) -> Beat1Result:
    if not ref_times:
        return Beat1Result("not_given", None, "not in answer key", OK)
    if len(beats) < 2:
        return Beat1Result("no_beats", None, "no beats detected", BROKEN)
    checks = [_check_one(t, beats, downbeats) for t in ref_times]
    cats = [c for c, _, _ in checks]
    def signed(k: int) -> int:
        return k - meter if k > meter // 2 else k

    parts = [f"{t:.2f}s:{c}" + (f"{signed(k):+d}" if c == "shift" else "") for t, (c, k, _) in zip(ref_times, checks)]
    detail = " ".join(parts)

    if "off_grid" in cats:
        return Beat1Result("off_grid", None, detail, BROKEN)
    shifts = {k for c, k, _ in checks}
    if len(shifts) > 1:
        # Beat 1 is right in one place and wrong in another: the tracker's bars drift.
        return Beat1Result("inconsistent", None, detail, BROKEN)
    k = shifts.pop()
    if k == 0:
        return Beat1Result("correct", 0, detail, OK)
    if k >= meter:
        # the detected bars are not the length of the real bars
        return Beat1Result("inconsistent", k, detail, BROKEN)
    # report the shorter direction: -1 means the detected Beat 1 is one beat late
    return Beat1Result("shift", signed(k), detail, BUTTON)


# ---------------------------------------------------------------- key

@dataclass
class KeyResult:
    estimated: str
    category: str       # exact, fifth, relative, parallel, other
    weighted: float     # MIREX weighted score (1, 0.5, 0.3, 0.2, 0)
    outcome: str        # ok for exact, broken otherwise (there is no key button)


def key_category(ref: str, est: str) -> str:
    rp, rm = parse_key(ref)
    ep, em = parse_key(est)
    if (rp, rm) == (ep, em):
        return "exact"
    if rp == ep:
        return "parallel"
    if rm != em:
        major_pc, minor_pc = (rp, ep) if rm == "major" else (ep, rp)
        if (minor_pc + 3) % 12 == major_pc:
            return "relative"
        return "other"
    if (ep - rp) % 12 in (5, 7):
        return "fifth"
    return "other"


def score_key(ref: str, est: str) -> KeyResult:
    ref_n = key_name(*parse_key(ref))
    est_n = key_name(*parse_key(est))
    cat = key_category(ref_n, est_n)
    weighted = float(mir_eval.key.weighted_score(ref_n, est_n))
    return KeyResult(est_n, cat, weighted, OK if cat == "exact" else BROKEN)


# ---------------------------------------------------------------- sections

# Answer-key labels and SongFormer labels mapped onto one shared set.
LABEL_MAP = {
    "intro": "intro", "verse": "verse", "prechorus": "prechorus", "pre-chorus": "prechorus",
    "chorus": "chorus", "drop": "chorus", "bridge": "bridge", "inst": "inst", "breakdown": "inst",
    "solo": "inst", "outro": "outro", "silence": "silence",
}


def canonical_label(label: str) -> str:
    return LABEL_MAP.get(label.lower().strip(), "other")


@dataclass
class SectionResult:
    boundary_precision: float
    boundary_recall: float
    boundary_f: float
    label_accuracy: float


def _intervals(starts: list[float], duration: float) -> np.ndarray:
    starts = [s for s in starts if s < duration]
    ends = starts[1:] + [duration]
    return np.array([[s, e] for s, e in zip(starts, ends) if e > s])


def score_sections(
    ref: list[tuple[float, str]],
    est: list[tuple[float, float, str]],
    duration: float,
) -> SectionResult:
    """ref: (start, label) from the answer key. est: (start, end, label) from the model."""
    ref = sorted(ref)
    ref_int = _intervals([s for s, _ in ref], duration)
    ref_lab = [canonical_label(lab) for _, lab in ref][: len(ref_int)]
    est = sorted(e for e in est if e[1] > e[0])
    est_int = np.array([[s, min(e, duration)] for s, e, _ in est if s < duration])
    est_lab = [canonical_label(lab) for s, _, lab in est if s < duration]

    if len(est_int) == 0:
        return SectionResult(0.0, 0.0, 0.0, 0.0)
    # make the estimate span the same range as the reference
    est_int[0, 0] = min(est_int[0, 0], ref_int[0, 0])
    est_int[-1, 1] = duration
    p, r, f = mir_eval.segment.detection(ref_int, est_int, window=BOUNDARY_TOL, trim=True)

    times = np.arange(ref_int[0, 0], duration, LABEL_HOP)
    ref_frames = _labels_at(times, ref_int, ref_lab)
    est_frames = _labels_at(times, est_int, est_lab)
    acc = float(np.mean([a == b for a, b in zip(ref_frames, est_frames)])) if len(times) else 0.0
    return SectionResult(float(p), float(r), float(f), acc)


def _labels_at(times: np.ndarray, intervals: np.ndarray, labels: list[str]) -> list[str]:
    idx = np.searchsorted(intervals[:, 0], times, side="right") - 1
    idx = np.clip(idx, 0, len(labels) - 1)
    return [labels[i] for i in idx]
