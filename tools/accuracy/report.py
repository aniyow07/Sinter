"""Write the Step 0 report: a Markdown summary plus a CSV with one row per song."""

from __future__ import annotations

import csv
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

from scoring import BROKEN, BUTTON, OK, Beat1Result, KeyResult, SectionResult, TempoResult, worst

BEAT_SOURCES = ("mix", "drums")


@dataclass
class SongResult:
    file: str
    genre: str
    ref_bpm: float
    ref_key: str
    tempo: dict[str, TempoResult] = field(default_factory=dict)     # per beat source
    beat1: dict[str, Beat1Result] = field(default_factory=dict)
    key: KeyResult | None = None
    key_confidence: float | None = None
    tuning_cents: float | None = None
    sections: SectionResult | None = None
    sections_note: str = ""

    @property
    def has_beat1(self) -> bool:
        return self.beat1["mix"].category != "not_given"

    def beat_outcome(self, source: str) -> str:
        # without a beat1 in the answer key only the tempo counts ("not_given" scores as OK)
        return worst(self.tempo[source].outcome, self.beat1[source].outcome)


def _pct(n: int, total: int) -> str:
    return f"{n}/{total} ({100 * n / total:.0f}%)" if total else "0/0"


def _table(headers: list[str], rows: list[list]) -> list[str]:
    out = ["| " + " | ".join(headers) + " |", "|" + "---|" * len(headers)]
    out += ["| " + " | ".join(str(c) for c in r) + " |" for r in rows]
    return out


def write_report(results: list[SongResult], problems: list[str], out_dir: Path, stamp: str,
                 settings: dict[str, str]) -> tuple[Path, Path]:
    out_dir.mkdir(parents=True, exist_ok=True)
    md_path = out_dir / f"step0-{stamp}.md"
    csv_path = out_dir / f"step0-{stamp}.csv"
    n = len(results)
    lines = [f"# Sinter Step 0 accuracy report ({stamp})", ""]

    # headline: one line per beat source
    for src in BEAT_SOURCES:
        c = Counter(r.beat_outcome(src) for r in results)
        lines.append(
            f"- **Beats on {src}:** {c[OK]} of {n} songs need no fix, {c[BUTTON]} only need a button, "
            f"{c[BROKEN]} are broken."
        )
    with_b1 = [r for r in results if r.has_beat1]
    if len(with_b1) < n:
        lines.append(f"- **Beat 1:** not checked for {n - len(with_b1)} songs (no beat1 in the answer key).")
    kc = Counter(r.key.category for r in results if r.key)
    lines.append(f"- **Key:** {kc['exact']} of {n} exact. Key has no fix button, so every other result counts as a failure.")
    sec = [r for r in results if r.sections]
    if sec:
        f_mean = sum(r.sections.boundary_f for r in sec) / len(sec)
        a_mean = sum(r.sections.label_accuracy for r in sec) / len(sec)
        lines.append(f"- **Sections ({len(sec)} songs with labels):** boundary F {f_mean:.2f}, label accuracy {a_mean:.0%}.")
    lines.append("")

    # tempo
    lines += ["## Tempo", ""]
    rows = []
    for src in BEAT_SOURCES:
        c = Counter(r.tempo[src].category for r in results)
        rows.append([src, _pct(c["correct"], n), _pct(c["double"] + c["half"], n), _pct(c["wrong"] + c["no_beats"], n)])
    lines += _table(["beats from", "correct (±2%)", "half/double (×2/÷2 button)", "wrong"], rows) + [""]

    # Beat 1
    lines += ["## Beat 1", ""]
    rows = []
    nb = len(with_b1)   # rates only over songs that have a beat1 in the answer key
    for src in BEAT_SOURCES:
        if not nb:
            rows.append([src, "n/a", "n/a", "-", "n/a"])
            continue
        c = Counter(r.beat1[src].category for r in with_b1)
        shifts = Counter(r.beat1[src].shift for r in with_b1 if r.beat1[src].category == "shift")
        shift_txt = ", ".join(f"{k:+d}: {v}" for k, v in sorted(shifts.items())) or "-"
        rows.append([src, _pct(c["correct"], nb), _pct(c["shift"], nb), shift_txt,
                     _pct(c["off_grid"] + c["inconsistent"] + c["no_beats"], nb)])
    lines += _table(["beats from", "correct (±70 ms)", "off by N beats (shift button)", "shift sizes", "broken"], rows)
    lines += ["", "Broken means the reference Beat 1 is not on any detected beat, or the detected bars drift.", ""]

    # key
    lines += ["## Key", ""]
    weighted = [r.key.weighted for r in results if r.key]
    rows = [[cat, _pct(kc[cat], n)] for cat in ("exact", "fifth", "relative", "parallel", "other")]
    lines += _table(["result", "songs"], rows)
    if weighted:
        lines.append("")
        lines.append(f"MIREX weighted score: {sum(weighted) / len(weighted):.3f}")
    low = [r for r in results if r.key and r.key_confidence is not None and r.key_confidence < 0.05]
    low_wrong = [r for r in low if r.key.category != "exact"]
    lines += ["", f"Low-confidence estimates: {len(low)}, and {len(low_wrong)} of them are wrong. "
              "The app would skip key correction for these.", ""]

    # sections
    if sec:
        lines += ["## Sections", ""]
        rows = [[r.file, f"{r.sections.boundary_f:.2f}", f"{r.sections.boundary_precision:.2f}",
                 f"{r.sections.boundary_recall:.2f}", f"{r.sections.label_accuracy:.0%}"] for r in sec]
        lines += _table(["song", "boundary F (±0.5 s)", "precision", "recall", "label accuracy"], rows) + [""]

    # by genre
    by_genre: dict[str, list[SongResult]] = defaultdict(list)
    for r in results:
        by_genre[r.genre or "(none)"].append(r)
    if len(by_genre) > 1:
        lines += ["## By genre", ""]
        rows = []
        for g, rs in sorted(by_genre.items()):
            m = len(rs)
            b1 = [r for r in rs if r.has_beat1]
            rows.append([g, m, _pct(sum(r.tempo["mix"].outcome == OK for r in rs), m),
                         _pct(sum(r.beat1["mix"].outcome == OK for r in b1), len(b1)) if b1 else "n/a",
                         _pct(sum(r.key.category == "exact" for r in rs if r.key), m)])
        lines += _table(["genre", "songs", "tempo ok (mix)", "Beat 1 ok (mix)", "key exact"], rows) + [""]

    # failures
    lines += ["## Failures", ""]
    rows = []
    for r in results:
        for src in BEAT_SOURCES:
            t, b = r.tempo[src], r.beat1[src]
            if t.outcome != OK:
                rows.append([r.file, f"tempo ({src})", f"{r.ref_bpm:g}", f"{t.bpm:.1f}" if t.bpm else "-", t.category])
            if b.outcome != OK:
                rows.append([r.file, f"Beat 1 ({src})", "", b.detail, b.category + (f" {b.shift:+d}" if b.category == "shift" else "")])
        if r.key and r.key.outcome != OK:
            conf = f", conf {r.key_confidence:.3f}" if r.key_confidence is not None else ""
            rows.append([r.file, "key", r.ref_key, r.key.estimated + conf, r.key.category])
    lines += _table(["song", "what", "expected", "detected", "category"], rows) if rows else ["None."]
    lines.append("")

    if problems:
        lines += ["## Skipped", ""] + [f"- {p}" for p in problems] + [""]
    lines += ["## Settings", ""] + [f"- {k}: {v}" for k, v in settings.items()] + [""]
    md_path.write_text("\n".join(lines), encoding="utf-8")

    with open(csv_path, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        header = ["file", "genre", "ref_bpm"]
        for src in BEAT_SOURCES:
            header += [f"{src}_bpm", f"{src}_tempo", f"{src}_beat1", f"{src}_beat1_shift", f"{src}_beat1_detail"]
        header += ["ref_key", "est_key", "key_category", "key_weighted", "key_confidence", "tuning_cents",
                   "section_boundary_f", "section_label_acc", "sections_note"]
        w.writerow(header)
        for r in results:
            row = [r.file, r.genre, r.ref_bpm]
            for src in BEAT_SOURCES:
                t, b = r.tempo[src], r.beat1[src]
                row += [f"{t.bpm:.2f}" if t.bpm else "", t.category, b.category,
                        "" if b.shift is None else b.shift, b.detail]
            row += [r.ref_key, r.key.estimated if r.key else "", r.key.category if r.key else "",
                    r.key.weighted if r.key else "",
                    f"{r.key_confidence:.4f}" if r.key_confidence is not None else "",
                    f"{r.tuning_cents:.1f}" if r.tuning_cents is not None else "",
                    f"{r.sections.boundary_f:.3f}" if r.sections else "",
                    f"{r.sections.label_accuracy:.3f}" if r.sections else "", r.sections_note]
            w.writerow(row)
    return md_path, csv_path
