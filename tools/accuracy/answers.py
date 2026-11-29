"""Load and validate the hand-written answer key (data/answers.toml)."""

from __future__ import annotations

import tomllib
from dataclasses import dataclass, field
from pathlib import Path

from keys import parse_key

SECTION_LABELS = {
    "intro", "verse", "prechorus", "chorus", "bridge", "drop", "breakdown", "solo", "inst", "outro",
}


@dataclass
class Section:
    at: float
    label: str


@dataclass
class KeyChange:
    at: float
    key: str


@dataclass
class Song:
    file: str
    bpm: float
    meter: int
    beat1: list[float]
    key: str
    genre: str = ""
    tempo_steady: bool = True
    key_changes: list[KeyChange] = field(default_factory=list)
    sections: list[Section] = field(default_factory=list)
    notes: str = ""


class AnswerKeyError(ValueError):
    pass


def _require(entry: dict, name: str, kind: type | tuple[type, ...], where: str):
    if name not in entry:
        raise AnswerKeyError(f"{where}: missing required field '{name}'")
    value = entry[name]
    if not isinstance(value, kind) or isinstance(value, bool) and kind is not bool:
        raise AnswerKeyError(f"{where}: '{name}' has the wrong type ({type(value).__name__})")
    return value


def load_answers(path: Path) -> list[Song]:
    with open(path, "rb") as f:
        data = tomllib.load(f)
    entries = data.get("song", [])
    if not entries:
        raise AnswerKeyError(f"{path}: no [[song]] entries found")

    songs: list[Song] = []
    seen: set[str] = set()
    for i, e in enumerate(entries, start=1):
        where = f"{path.name} song #{i} ({e.get('file', '?')})"
        file = _require(e, "file", str, where)
        if file in seen:
            raise AnswerKeyError(f"{where}: duplicate entry for this file")
        seen.add(file)

        bpm = float(_require(e, "bpm", (int, float), where))
        meter = _require(e, "meter", int, where)
        if not 20 <= bpm <= 300:
            raise AnswerKeyError(f"{where}: bpm {bpm} is outside 20-300")
        if not 1 <= meter <= 16:
            raise AnswerKeyError(f"{where}: meter {meter} is outside 1-16")

        beat1 = e.get("beat1", [])   # optional: missing or [] means Beat 1 is not checked for this song
        if isinstance(beat1, (int, float)) and not isinstance(beat1, bool):
            beat1 = [beat1]
        if not isinstance(beat1, list) or any(isinstance(t, bool) or not isinstance(t, (int, float)) for t in beat1):
            raise AnswerKeyError(f"{where}: 'beat1' must be a list of times in seconds, e.g. [12.48]")
        beat1 = [float(t) for t in beat1]

        key = _require(e, "key", str, where)
        try:
            parse_key(key)
        except ValueError as err:
            raise AnswerKeyError(f"{where}: {err}") from None

        key_changes = []
        for kc in e.get("key_changes", []):
            try:
                parse_key(kc["key"])
                key_changes.append(KeyChange(float(kc["at"]), kc["key"]))
            except (KeyError, TypeError, ValueError) as err:
                raise AnswerKeyError(f"{where}: bad key_changes entry {kc!r} ({err})") from None

        sections = []
        for s in e.get("sections", []):
            try:
                label = str(s["label"]).lower().replace("-", "").replace(" ", "")
                at = float(s["at"])
            except (KeyError, TypeError, ValueError):
                raise AnswerKeyError(f"{where}: bad sections entry {s!r}") from None
            if label not in SECTION_LABELS:
                raise AnswerKeyError(
                    f"{where}: unknown section label '{s['label']}' (use one of {', '.join(sorted(SECTION_LABELS))})"
                )
            sections.append(Section(at, label))
        sections.sort(key=lambda s: s.at)

        songs.append(
            Song(
                file=file,
                bpm=bpm,
                meter=meter,
                beat1=sorted(beat1),
                key=key,
                genre=str(e.get("genre", "")),
                tempo_steady=bool(e.get("tempo_steady", True)),
                key_changes=key_changes,
                sections=sections,
                notes=str(e.get("notes", "")),
            )
        )
    return songs
