"""Host code around SongFormer's exported networks: the numpy reference for the C++ port.

Mirrors tools/vendor/SongFormer/src/SongFormer/infer/infer.py, with each network a plain callable
(ONNX Runtime session or torch module, numpy in and out), so the same code runs both:

    1. Windows of 420 s (one window for any song under 7 minutes). For each window, both encoders
       embed the whole window and, separately, every 30 s piece of it.
    2. Per encoder: dB mel of the audio, the conv front end in overlapping chunks (front_chunked),
       then layers 0..9 of the Conformer.
    3. The four embeddings (MusicFM 30 s, MuQ 30 s, MusicFM 420 s, MuQ 420 s) are trimmed to the
       same length and stacked into 4096 values per 40 ms frame; the head turns them into boundary
       and label logits at 8.333 frames per second.
    4. Post-processing: local maxima and peak picking of the boundary probability, mean label
       probability per segment, then infer.py's rules for very short first and last segments.

    sections = find_sections(audio_24k_mono, networks, settings)
"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

import numpy as np

Network = Callable[..., tuple[np.ndarray, ...]]


@dataclass
class Settings:
    sample_rate: int
    subsample: int
    front_context: int
    front_chunk: int
    window_seconds: int
    piece_seconds: int
    frame_rate: float
    local_maxima_filter_size: int
    peak_window_seconds: float
    labels: list[str]

    @staticmethod
    def load(path: Path) -> "Settings":
        meta = json.loads(Path(path).read_text())
        return Settings(**{k: meta[k] for k in Settings.__dataclass_fields__})


@dataclass
class Encoder:
    mel: Network      # wave (1, N) -> (mel (1, 128, F),)
    front: Network    # mel (1, 128, F) -> (hidden (1, ceil(F/4), 1024),)
    encoder: Network  # hidden (1, T, 1024) -> (embedding (1, T, 1024),)


@dataclass
class Networks:
    muq: Encoder
    musicfm: Encoder
    head: Network     # embeddings (1, T, 4096) -> (boundary (1, T3), function (1, T3, K))


@dataclass
class Section:
    start: float  # seconds
    end: float
    label: str


# --- encoders --------------------------------------------------------------------------------

def front_chunked(front: Network, mel: np.ndarray, chunk: int, context: int, subsample: int) -> np.ndarray:
    """The conv front end over any length, `chunk` mel frames at a time, each run with `context`
    extra frames on both sides (the real neighbours, not padding) whose outputs are dropped.
    Identical to one run over the whole mel, as long as `context` covers the front end's reach
    (9 mel frames) and `chunk` and `context` are multiples of `subsample`."""
    assert chunk % subsample == 0 and context % subsample == 0
    frames = mel.shape[-1]
    pieces = []
    for a in range(0, frames, chunk):
        b = min(a + chunk, frames)
        lo, hi = max(0, a - context), min(frames, b + context)
        (out,) = front(np.ascontiguousarray(mel[..., lo:hi]))
        first = (a - lo) // subsample
        count = math.ceil(b / subsample) - a // subsample
        pieces.append(out[:, first:first + count])
    return np.concatenate(pieces, axis=1)


def embed(net: Encoder, wave: np.ndarray, s: Settings) -> np.ndarray:
    """Hidden state entering Conformer layer 10, (T, 1024), at 25 frames per second."""
    (mel,) = net.mel(wave[None, :].astype(np.float32))
    hidden = front_chunked(net.front, mel, s.front_chunk, s.front_context, s.subsample)
    (embedding,) = net.encoder(hidden)
    return embedding[0]


def window_embeddings(audio: np.ndarray, start_s: int, nets: Networks, s: Settings) -> np.ndarray:
    """(T, 4096) for the window starting at `start_s` seconds: infer.py's inner loop."""
    sr, n = s.sample_rate, len(audio)
    window = audio[start_s * sr:min((start_s + s.window_seconds) * sr, n)]
    muq_long, fm_long = embed(nets.muq, window, s), embed(nets.musicfm, window, s)
    muq_pieces, fm_pieces = [], []
    for piece_s in range(start_s, start_s + s.window_seconds, s.piece_seconds):
        a = piece_s * sr
        b = min((piece_s + s.piece_seconds) * sr, n, (start_s + s.window_seconds) * sr)
        if a >= n:
            break
        if b - a <= 1024:
            continue
        muq_pieces.append(embed(nets.muq, audio[a:b], s))
        fm_pieces.append(embed(nets.musicfm, audio[a:b], s))
    parts = [np.concatenate(fm_pieces), np.concatenate(muq_pieces), fm_long, muq_long]
    lengths = [len(p) for p in parts]
    if max(lengths) - min(lengths) > 4:
        raise ValueError(f"embedding lengths differ too much: {lengths}")
    return np.concatenate([p[:min(lengths)] for p in parts], axis=-1)


def song_logits(audio: np.ndarray, nets: Networks, s: Settings,
                on_window: Callable[[np.ndarray], None] | None = None) -> tuple[np.ndarray, np.ndarray]:
    """Boundary logits (T3,) and label logits (T3, K) for the whole song, window by window."""
    sr, n = s.sample_rate, len(audio)
    total_seconds = (n // sr) // s.window_seconds * s.window_seconds + s.window_seconds
    total = math.ceil(total_seconds * s.frame_rate)
    function = np.zeros((total, len(s.labels)))
    boundary = np.zeros(total)
    counts = np.zeros(total)
    length = 0
    start_s = 0
    while start_s * sr < n:
        if min((start_s + s.window_seconds) * sr, n) - start_s * sr <= 1024:
            break  # infer.py would loop forever here; a last sliver under 43 ms adds nothing
        embeddings = window_embeddings(audio, start_s, nets, s)
        if on_window:
            on_window(embeddings)
        b, f = nets.head(embeddings[None].astype(np.float32))
        first = int(start_s * s.frame_rate)
        last = first + min(math.ceil(s.window_seconds * s.frame_rate), b.shape[1])
        function[first:last] += f[0, :last - first]
        boundary[first:last] = b[0, :last - first]
        counts[first:last] += 1
        length += last - first
        start_s += s.window_seconds
    counts = np.maximum(counts[:length], 1)  # a frame no window reached stays 0 (infer.py: 0 / 0 = NaN)
    return boundary[:length] / counts, function[:length] / counts[:, None]


# --- post-processing ---------------------------------------------------------------------------

def local_maxima(x: np.ndarray, size: int) -> np.ndarray:
    """x where it is the largest in a window of `size` around it (ties keep all), else 0."""
    pad = size // 2
    padded = np.pad(x, pad, constant_values=-np.inf)
    windows = np.lib.stride_tricks.sliding_window_view(padded, size)
    return np.where(x == windows.max(axis=-1), x, 0.0)


def peak_picking(activation: np.ndarray, past: int, future: int) -> np.ndarray:
    """Strength (value minus the mean of the past and future windows) at each local maximum over
    past + 1 + future frames that is above 0; 0 elsewhere. As all-in-one / SongFormer."""
    padded = np.pad(activation, (past, future))
    windows = np.lib.stride_tricks.sliding_window_view(padded, past + future + 1)
    peaks = (activation == windows.max(axis=-1)) & (activation > 0)
    past_mean = np.lib.stride_tricks.sliding_window_view(padded[:-(future + 1)], past).mean(axis=-1)
    future_mean = np.lib.stride_tricks.sliding_window_view(padded[past + 1:], future).mean(axis=-1)
    strength = activation - (past_mean + future_mean) / 2
    out = np.zeros_like(activation)
    out[peaks] = strength[peaks]
    return out


def rule_post_processing(points: list[tuple[float, str]]) -> list[tuple[float, str]]:
    """infer.py's rules: a first or last segment under 1 s joins its neighbour, and a first or
    last segment of up to 10 s with the same label as its neighbour merges into it."""
    r = list(points)
    while len(r) > 2 and r[1][0] - r[0][0] < 1.0:
        r = [(r[0][0], r[1][1])] + r[2:]
    while len(r) > 2 and r[-1][0] - r[-2][0] < 1.0:
        r = r[:-2] + [r[-1]]
    while len(r) > 2 and r[0][1] == r[1][1] and r[1][0] <= 10.0:
        r = [r[0]] + r[2:]
    while len(r) > 2 and r[-2][1] == r[-3][1] and r[-1][0] - r[-2][0] <= 10.0:
        r = r[:-2] + [r[-1]]
    return r


def sections_from_logits(boundary: np.ndarray, function: np.ndarray, s: Settings) -> list[Section]:
    prob = 1.0 / (1.0 + np.exp(-boundary))
    e = np.exp(function - function.max(axis=1, keepdims=True))
    label_prob = e / e.sum(axis=1, keepdims=True)  # (T3, K)

    window = int(s.peak_window_seconds * s.frame_rate)
    candidates = peak_picking(local_maxima(prob, s.local_maxima_filter_size), window, window)
    frames = np.flatnonzero(candidates > 0.0)
    duration = len(prob) / s.frame_rate
    times = frames / s.frame_rate
    if len(times) == 0 or times[0] != 0:
        times = np.insert(times, 0, 0.0)
    if times[-1] != duration:
        times = np.append(times, duration)
    cuts = frames[frames > 0]
    segments = np.split(label_prob, cuts, axis=0)
    points = [(float(t), s.labels[int(seg.mean(axis=0).argmax())]) for t, seg in zip(times[:-1], segments)]
    points.append((float(times[-1]), "end"))
    points = rule_post_processing(points)
    return [Section(points[i][0], points[i + 1][0], points[i][1]) for i in range(len(points) - 1)]


def find_sections(audio: np.ndarray, nets: Networks, s: Settings) -> list[Section]:
    """`audio`: mono float32 at s.sample_rate (24 kHz)."""
    boundary, function = song_logits(audio, nets, s)
    return sections_from_logits(boundary, function, s)
