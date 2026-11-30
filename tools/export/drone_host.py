"""Host-side drone code (key detection): everything around the drone network, in plain numpy
to be ported line by line to C++ (src/analysis/), like beat_this_host.py:

    analyze(audio 22050 Hz mono, network)  song -> 24 key probabilities, tuning (cents)
      tuning                              librosa.estimate_tuning: STFT 2048/512 peaks (150-4000 Hz),
                                          parabolic interpolation, histogram of the offsets from the
                                          nearest semitone (librosa: from the nearest quarter tone)
      cqt(x, tuning)                      librosa.cqt as drone calls it (24 bins/octave, 208 bins
                                          from 4 semitones below C1, hop 4096, Hann wavelets, L1 norm,
                                          sparsity 0.01, scaled by 1/sqrt(length)) -> log1p |.|
                                          computed in one pass at the full rate instead of
                                          octave by octave with resampling (so not bit-exact)
      window(.)                           the 192 core bins
      network(1, 192, T) -> 24 logits     softmax; class = tonic * 2 + minor

drone: https://github.com/lvndry/drone (MIT code and weights), cloned in tools/vendor/drone.
"""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np

SR = 22050
HOP = 4096
BINS_PER_OCT = 24
N_BINS = 208                 # 8 octaves + 4 semitones on each side
N_CORE = 192
PAD_BINS = 8                 # 4 semitones * 2 bins
C1 = 32.70319566257483
FMIN = C1 * 2.0 ** (-4 / 12)
TONICS = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")


def key_name(class_id: int) -> str:
    return f"{TONICS[class_id // 2]} {'minor' if class_id % 2 else 'major'}"


# ---------------------------------------------------------------- tuning

def _stft_magnitude(x: np.ndarray, n_fft: int, hop: int) -> np.ndarray:
    """|STFT| (bins, frames): periodic Hann, centered, zero padding (librosa.stft defaults
    with pad_mode='constant')."""
    window = 0.5 - 0.5 * np.cos(2 * np.pi * np.arange(n_fft) / n_fft)
    padded = np.pad(x, n_fft // 2)
    frames = 1 + (len(padded) - n_fft) // hop
    out = np.empty((n_fft // 2 + 1, frames), dtype=np.float64)
    for t in range(frames):
        out[:, t] = np.abs(np.fft.rfft(padded[t * hop: t * hop + n_fft] * window))
    return out


def peak_frequencies(x: np.ndarray, sr: int = SR, n_fft: int = 2048) -> np.ndarray:
    """librosa.piptrack (fmin 150, fmax 4000, threshold 0.1 of each frame's max) followed by
    estimate_tuning's selection (peaks at or above the median peak magnitude)."""
    S = _stft_magnitude(np.asarray(x, dtype=np.float64), n_fft, n_fft // 4)
    freqs = np.arange(S.shape[0]) * sr / n_fft
    # Same as the per-frame loop: for each bin 1 <= k < bins-1 inside [150, 4000) Hz that is a
    # local maximum (s[k] > s[k-1], s[k] >= s[k+1]) above 0.1 * the frame's maximum, interpolate
    # a parabola through k-1, k, k+1.
    in_range = (freqs >= 150.0) & (freqs < 4000.0)
    in_range[0] = in_range[-1] = False
    c, lo, hi = S[1:-1], S[:-2], S[2:]
    peak = (c > lo) & (c >= hi) & in_range[1:-1, None] & (c > 0.1 * S.max(axis=0, keepdims=True))
    k, _ = np.nonzero(peak)
    a = (hi + lo - 2.0 * c)[peak]
    b = (0.5 * (hi - lo))[peak]
    shift = np.zeros_like(b)
    valid = np.abs(b) < np.abs(a)
    shift[valid] = -b[valid] / a[valid]
    pitches = (k + 1 + shift) * sr / n_fft
    mags = c[peak] + 0.5 * b * shift
    if len(pitches) == 0:
        return pitches
    return pitches[mags >= np.median(mags)]


def pitch_tuning(frequencies: np.ndarray, bins_per_octave: int, resolution: float = 0.01) -> float:
    """librosa.pitch_tuning: the most common offset from the nearest bin, in fractions of a bin."""
    frequencies = frequencies[frequencies > 0]
    if len(frequencies) == 0:
        return 0.0
    octs = np.log2(frequencies / (440.0 / 16))  # librosa hz_to_octs (A440)
    residual = np.mod(bins_per_octave * octs, 1.0)
    residual[residual >= 0.5] -= 1.0
    edges = np.linspace(-0.5, 0.5, int(math.ceil(1.0 / resolution)) + 1)
    counts, _ = np.histogram(residual, edges)
    return float(edges[np.argmax(counts)])


# ---------------------------------------------------------------- CQT

@dataclass
class CqtKernel:
    n_fft: int
    lengths: np.ndarray            # filter length per bin (samples)
    rows: list[tuple[int, np.ndarray]]  # per bin: first FFT bin kept, complex weights


def cqt_kernel(tuning_bins: float, sr: int = SR) -> CqtKernel:
    fmin = FMIN * 2.0 ** (tuning_bins / BINS_PER_OCT)
    freqs = fmin * 2.0 ** (np.arange(N_BINS) / BINS_PER_OCT)
    r = 2.0 ** (2.0 / BINS_PER_OCT)
    alpha = (r - 1.0) / (r + 1.0)
    lengths = (1.0 / alpha) * sr / freqs
    n_fft = int(2.0 ** math.ceil(math.log2(lengths.max())))
    rows = []
    for length, f in zip(lengths, freqs):
        n = np.arange(-length // 2, length // 2, dtype=float)
        sig = np.exp(1j * 2 * np.pi * f * n / sr)
        m = len(sig)
        sig *= 0.5 - 0.5 * np.cos(2 * np.pi * np.arange(m) / m)  # periodic Hann
        sig /= np.sum(np.abs(sig))                               # L1 norm
        padded = np.zeros(n_fft, dtype=complex)
        start = (n_fft - m) // 2                                 # librosa pad_center
        padded[start: start + m] = sig
        spec = np.fft.fft(padded * (length / n_fft))[: n_fft // 2 + 1]
        # sparsify_rows(quantile 0.01): drop the smallest values holding 1% of the total
        mags = np.abs(spec)
        order = np.sort(mags)
        cumulative = np.cumsum(order / mags.sum())
        threshold = order[np.argmin(cumulative < 0.01)]
        keep = np.nonzero(mags >= threshold)[0]
        lo, hi = keep[0], keep[-1] + 1
        weights = np.where(mags[lo:hi] >= threshold, spec[lo:hi], 0)
        rows.append((int(lo), weights))
    return CqtKernel(n_fft, lengths, rows)


def cqt(x: np.ndarray, kernel: CqtKernel, hop: int = HOP) -> np.ndarray:
    """(N_BINS, frames) log1p |CQT|, frames = 1 + len(x) // hop, centered with zero padding."""
    x = np.asarray(x, dtype=np.float64)
    n = kernel.n_fft
    frames = 1 + len(x) // hop
    padded = np.pad(x, (n // 2, n // 2 + hop))
    out = np.empty((N_BINS, frames), dtype=np.float32)
    for t in range(frames):
        spec = np.fft.rfft(padded[t * hop: t * hop + n])
        for b, (lo, w) in enumerate(kernel.rows):
            out[b, t] = abs(np.dot(w, spec[lo: lo + len(w)]))
    out /= np.sqrt(kernel.lengths)[:, None].astype(np.float32)
    return np.log1p(out).astype(np.float32)


# ---------------------------------------------------------------- key

def softmax(z: np.ndarray) -> np.ndarray:
    e = np.exp(z - z.max())
    return e / e.sum()


def key_probabilities(mono22k: np.ndarray, network, tuning_cents: float) -> np.ndarray:
    """24 key probabilities with the CQT tuned by `tuning_cents`.
    network(x (1, 192, T) float32) -> logits (1, 24)."""
    spect = cqt(mono22k, cqt_kernel(tuning_cents / 50.0))[PAD_BINS: PAD_BINS + N_CORE]
    logits = np.asarray(network(spect[None].astype(np.float32))).reshape(-1)
    return softmax(logits)


def analyze(mono22k: np.ndarray, network) -> tuple[np.ndarray, float]:
    """-> (24 key probabilities, tuning in cents from A440).

    Unlike drone (librosa.cqt's own tuning, to the nearest quarter tone), the CQT is tuned to the
    nearest semitone: a song about a quarter tone sharp otherwise
    puts its notes between drone's semitone bins and the key comes out wrong."""
    tuning_cents = 100.0 * pitch_tuning(peak_frequencies(mono22k), 12)
    return key_probabilities(mono22k, network, tuning_cents), tuning_cents
