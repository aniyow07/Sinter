"""Run the detectors: htdemucs separation, Beat This! beats, chroma-template key, SongFormer sections.

Heavy imports (torch, demucs, beat_this) happen inside the classes so the scoring code and
its tests load without them.
"""

from __future__ import annotations

import hashlib
import json
from dataclasses import asdict, dataclass, field
from pathlib import Path

import numpy as np
import soundfile as sf
import soxr

from keys import key_name

STEMS = ("drums", "bass", "other", "vocals")
CACHE_VERSION = 1


def file_hash(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()[:20]


def load_audio(path: Path, sr: int) -> np.ndarray:
    """Decode to float32 stereo (samples, 2) at the given rate."""
    data, file_sr = sf.read(str(path), dtype="float32", always_2d=True)
    if data.shape[1] == 1:
        data = np.repeat(data, 2, axis=1)
    elif data.shape[1] > 2:
        data = data[:, :2]
    if file_sr != sr:
        data = soxr.resample(data, file_sr, sr, quality="HQ")
    return np.ascontiguousarray(data, dtype=np.float32)


# ---------------------------------------------------------------- separation

class Separator:
    """htdemucs 4-stem split, cached as 16-bit FLAC per song."""

    def __init__(self, device: str):
        import torch
        from demucs.pretrained import get_model

        self.torch = torch
        self.device = device
        self.model = get_model("htdemucs")
        self.model.to(device).eval()
        self.sr = self.model.samplerate

    def stems(self, mix: np.ndarray, cache_dir: Path) -> dict[str, np.ndarray]:
        paths = {s: cache_dir / f"{s}.flac" for s in STEMS}
        if all(p.exists() for p in paths.values()):
            return {s: sf.read(str(p), dtype="float32", always_2d=True)[0] for s, p in paths.items()}

        from demucs.apply import apply_model

        torch = self.torch
        wav = torch.from_numpy(mix.T.copy())
        ref = wav.mean(0)
        mean, std = ref.mean(), ref.std() + 1e-8
        wav = (wav - mean) / std
        with torch.no_grad():
            out = apply_model(self.model, wav[None], device=self.device, shifts=1, split=True,
                              overlap=0.25, progress=False)[0]
        out = (out * std + mean).cpu().numpy()

        cache_dir.mkdir(parents=True, exist_ok=True)
        result = {}
        for name, audio in zip(self.model.sources, out):
            audio = np.clip(audio.T, -1.0, 1.0).astype(np.float32)
            sf.write(str(cache_dir / f"{name}.flac"), audio, self.sr, subtype="PCM_16")
            result[name] = audio
        return {s: result[s] for s in STEMS}


# ---------------------------------------------------------------- beats

class BeatTracker:
    """Beat This! (final0 checkpoint), no DBN post-processing."""

    def __init__(self, device: str, checkpoint: str = "final0"):
        from beat_this.inference import Audio2Beats

        self.checkpoint = checkpoint
        self.model = Audio2Beats(checkpoint_path=checkpoint, device=device, dbn=False)

    def __call__(self, audio: np.ndarray, sr: int) -> tuple[list[float], list[float]]:
        mono = audio.mean(axis=1) if audio.ndim == 2 else audio
        beats, downbeats = self.model(mono.astype(np.float32), sr)
        return [float(x) for x in beats], [float(x) for x in downbeats]


# ---------------------------------------------------------------- key

# Krumhansl-Kessler key profiles, index 0 = tonic.
KK_MAJOR = np.array([6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88])
KK_MINOR = np.array([6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17])
KEY_SR = 22050
LOW_CONFIDENCE = 0.05   # correlation margin between best and second-best key


@dataclass
class KeyEstimate:
    key: str
    confidence: float
    tuning_cents: float


def estimate_key(audio: np.ndarray, sr: int) -> KeyEstimate:
    """Chroma templates on harmonic stems (bass + other): the method DESIGN.md plans to port to C++."""
    import librosa

    mono = audio.mean(axis=1) if audio.ndim == 2 else audio
    if sr != KEY_SR:
        mono = soxr.resample(mono, sr, KEY_SR)
    tuning = float(librosa.estimate_tuning(y=mono, sr=KEY_SR))
    chroma = librosa.feature.chroma_cqt(y=mono, sr=KEY_SR, tuning=tuning)
    profile = chroma.mean(axis=1)

    scores = []
    for mode, template in (("major", KK_MAJOR), ("minor", KK_MINOR)):
        for pc in range(12):
            scores.append((float(np.corrcoef(profile, np.roll(template, pc))[0, 1]), pc, mode))
    scores.sort(reverse=True)
    best, second = scores[0], scores[1]
    return KeyEstimate(key_name(best[1], best[2]), best[0] - second[0], tuning * 100.0)


# ---------------------------------------------------------------- analysis cache

@dataclass
class Analysis:
    version: int = CACHE_VERSION
    duration: float = 0.0
    beats: dict[str, list[float]] = field(default_factory=dict)       # source -> beat times
    downbeats: dict[str, list[float]] = field(default_factory=dict)
    key: dict | None = None
    sections: list[list] | None = None                                 # [start, end, label]
    sections_error: str | None = None

    def save(self, path: Path) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(asdict(self), indent=1))

    @staticmethod
    def load(path: Path) -> "Analysis | None":
        if not path.exists():
            return None
        data = json.loads(path.read_text())
        if data.get("version") != CACHE_VERSION:
            return None
        return Analysis(**data)
