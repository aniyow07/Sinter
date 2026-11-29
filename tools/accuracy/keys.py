"""Key names: parse "F# major" / "Bb minor" into (pitch class, mode) and back."""

from __future__ import annotations

PITCH_CLASS = {
    "c": 0, "b#": 0, "c#": 1, "db": 1, "d": 2, "d#": 3, "eb": 3, "e": 4, "fb": 4, "e#": 5, "f": 5,
    "f#": 6, "gb": 6, "g": 7, "g#": 8, "ab": 8, "a": 9, "a#": 10, "bb": 10, "b": 11, "cb": 11,
}
NAMES = ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"]


def parse_key(text: str) -> tuple[int, str]:
    parts = text.replace("♯", "#").replace("♭", "b").split()
    if len(parts) != 2:
        raise ValueError(f"key '{text}' must look like 'A minor' or 'F# major'")
    tonic, mode = parts[0].lower(), parts[1].lower()
    if mode in ("maj",):
        mode = "major"
    if mode in ("min", "m"):
        mode = "minor"
    if tonic not in PITCH_CLASS or mode not in ("major", "minor"):
        raise ValueError(f"key '{text}' must look like 'A minor' or 'F# major'")
    return PITCH_CLASS[tonic], mode


def key_name(pc: int, mode: str) -> str:
    return f"{NAMES[pc % 12]} {mode}"
