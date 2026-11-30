"""Host-side Beat This! code: everything around the exported ONNX network, in plain numpy
to be ported line by line to C++ (src/analysis/), like roformer_host.py:

    track(audio, sr, network)          song -> beat times, Beat 1 times (seconds)
      mono, resample to 22050 Hz       like beat_this.inference.Audio2Frames
      log_mel(x)                       STFT (1024, hop 441, /sqrt(1024)) -> |.| -> slaney mel 128 -> log1p(1000 x)
      split into 1500-frame chunks     6-frame borders, last chunk aligned to the end
      network(chunk)                   ONNX: beat + downbeat logits per frame
      keep each chunk's inside, earlier chunks win overlaps
      pick peaks                       local max within +-3 frames, logit > 0, merge adjacent
      move each Beat 1 to the nearest beat

It mirrors beat_this 1.1.0 (Audio2Beats with dbn=False, the "minimal" postprocessor).
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Callable

import numpy as np

from demucs_host import stft


@dataclass(frozen=True)
class BeatConfig:
    sample_rate: int = 22050
    nfft: int = 1024
    hop: int = 441
    mels: int = 128
    f_min: float = 30.0
    f_max: float = 11000.0
    log_multiplier: float = 1000.0
    chunk: int = 1500
    border: int = 6

    @property
    def fps(self) -> float:
        return self.sample_rate / self.hop  # 50


# ---------------------------------------------------------------- spectrogram

def hz_to_mel(f: np.ndarray) -> np.ndarray:
    """Slaney mel scale (torchaudio mel_scale="slaney")."""
    f = np.asarray(f, dtype=np.float64)
    mel = f / (200.0 / 3)
    log_region = f >= 1000.0
    return np.where(log_region, 15.0 + np.log(np.maximum(f, 1e-10) / 1000.0) / (math.log(6.4) / 27.0), mel)


def mel_to_hz(m: np.ndarray) -> np.ndarray:
    m = np.asarray(m, dtype=np.float64)
    f = m * (200.0 / 3)
    return np.where(m >= 15.0, 1000.0 * np.exp((math.log(6.4) / 27.0) * (m - 15.0)), f)


def mel_filterbank(cfg: BeatConfig) -> np.ndarray:
    """(nfft//2+1, mels) triangular filters, no area normalisation (torchaudio melscale_fbanks, norm=None)."""
    n_freqs = cfg.nfft // 2 + 1
    all_freqs = np.linspace(0, cfg.sample_rate // 2, n_freqs)
    m_pts = np.linspace(hz_to_mel(cfg.f_min), hz_to_mel(cfg.f_max), cfg.mels + 2)
    f_pts = mel_to_hz(m_pts)
    f_diff = f_pts[1:] - f_pts[:-1]
    slopes = f_pts[None, :] - all_freqs[:, None]
    down = -slopes[:, :-2] / f_diff[:-1]
    up = slopes[:, 2:] / f_diff[1:]
    return np.maximum(0.0, np.minimum(down, up))


def log_mel(x: np.ndarray, cfg: BeatConfig, fbank: np.ndarray | None = None) -> np.ndarray:
    """Mono audio at 22050 Hz -> (frames, mels) float32, like beat_this LogMelSpect."""
    fbank = mel_filterbank(cfg) if fbank is None else fbank
    z = stft(np.asarray(x, dtype=np.float64), cfg.nfft, cfg.hop, normalized=True)  # (freqs, frames)
    mel = np.abs(z).T @ fbank
    return np.log1p(cfg.log_multiplier * mel).astype(np.float32)


# ---------------------------------------------------------------- chunks

def chunk_starts(frames: int, cfg: BeatConfig) -> list[int]:
    """beat_this split_piece starts (avoid_short_end=True); may be negative (zero padding)."""
    step = cfg.chunk - 2 * cfg.border
    starts = list(range(-cfg.border, frames - cfg.border, step))
    if frames > step:
        starts[-1] = frames - (cfg.chunk - cfg.border)
    return starts


def chunk_input(spect: np.ndarray, start: int, cfg: BeatConfig) -> np.ndarray:
    """The network input for one chunk: zero padding before the song, and up to `border`
    frames after it; a song shorter than a chunk gives a shorter input."""
    frames = spect.shape[0]
    part = spect[max(start, 0): min(start + cfg.chunk, frames)]
    left = max(0, -start)
    right = max(0, min(cfg.border, start + cfg.chunk - frames))
    return np.pad(part, ((left, right), (0, 0)))


def frame_logits(spect: np.ndarray, network: Callable, cfg: BeatConfig) -> tuple[np.ndarray, np.ndarray]:
    """(frames, mels) -> beat and downbeat logits per frame. network(x (1, T, mels)) -> (beat (1, T), downbeat (1, T)).
    Each chunk's first and last `border` frames are dropped; where chunks overlap, the earlier one wins."""
    frames = spect.shape[0]
    beat = np.full(frames, -1000.0, dtype=np.float32)
    down = np.full(frames, -1000.0, dtype=np.float32)
    starts = chunk_starts(frames, cfg)
    for start in reversed(starts):
        b, d = network(chunk_input(spect, start, cfg)[None])
        b, d = b[0][cfg.border: -cfg.border], d[0][cfg.border: -cfg.border]
        lo = start + cfg.border
        hi = lo + len(b)  # numpy-style slice assignment: clipped at the song end
        n = min(hi, frames) - lo
        beat[lo: lo + n] = b[:n]
        down[lo: lo + n] = d[:n]
    return beat, down


# ---------------------------------------------------------------- peaks

def pick_peaks(logits: np.ndarray) -> list[float]:
    """Frames that are the maximum within +-3 frames and above logit 0; runs of adjacent
    peaks (1 frame apart) become their mean frame."""
    padded = np.pad(logits.astype(np.float32), 3, constant_values=-np.inf)
    window_max = np.max(np.lib.stride_tricks.sliding_window_view(padded, 7), axis=1)
    peaks = np.nonzero((logits == window_max) & (logits > 0))[0]
    result: list[float] = []
    if len(peaks) == 0:
        return result
    p, c = float(peaks[0]), 1
    for p2 in peaks[1:]:
        if p2 - p <= 1:
            c += 1
            p += (p2 - p) / c
        else:
            result.append(p)
            p, c = float(p2), 1
    result.append(p)
    return result


def beats_from_logits(beat: np.ndarray, down: np.ndarray, cfg: BeatConfig) -> tuple[np.ndarray, np.ndarray]:
    beat_t = np.array(pick_peaks(beat)) / cfg.fps
    down_t = np.array(pick_peaks(down)) / cfg.fps
    if len(beat_t) > 0:
        down_t = np.array([beat_t[np.argmin(np.abs(beat_t - d))] for d in down_t])
    return beat_t, np.unique(down_t)


def track(mono22k: np.ndarray, network: Callable, cfg: BeatConfig = BeatConfig()) -> tuple[np.ndarray, np.ndarray]:
    """Mono audio at 22050 Hz -> (beat times, Beat 1 times) in seconds."""
    beat, down = frame_logits(log_mel(mono22k, cfg), network, cfg)
    return beats_from_logits(beat, down, cfg)
