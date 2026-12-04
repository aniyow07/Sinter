"""Host-side RoFormer code (BS or Mel-Band, same network interface): everything around the exported ONNX network.

Written in plain numpy to be ported line by line to C++, like demucs_host.py:

    separate(mix)                        whole song -> vocals (instrumental = mix - vocals)
      peak-limit the input to 0.9        like audio-separator
      for each chunk (8 s, step 2 s):    chunk_starts()
        features(chunk)                  STFT -> real network input (b, t, F*S*2)
        network(features)                ONNX: returns a complex mask, same layout
        apply_mask(z, mask)              complex multiply + iSTFT -> audio
        Hamming-weighted overlap-add

It mirrors audio-separator 0.49.0 `MDXCSeparator.demix` for RoFormer models with the
model's own settings (dim_t 801, num_overlap 4), and the models' torch forward().
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Callable

import numpy as np

from demucs_host import istft, stft


@dataclass(frozen=True)
class RoformerConfig:
    sample_rate: int = 44100
    channels: int = 2
    nfft: int = 2048
    hop: int = 441
    frames: int = 801          # inference.dim_t: frames per chunk
    overlap: int = 4           # inference.num_overlap: chunks covering each sample
    input_peak: float = 0.9    # audio-separator's default normalization threshold
    target: str = "vocals"

    @property
    def chunk_samples(self) -> int:
        return self.hop * (self.frames - 1)  # 352800 = 8 s

    @property
    def step(self) -> int:
        return self.chunk_samples // self.overlap

    @property
    def freq_bins(self) -> int:
        return self.nfft // 2 + 1

    @property
    def feature_size(self) -> int:
        return self.freq_bins * self.channels * 2


def hamming(n: int) -> np.ndarray:
    """Symmetric Hamming window, like scipy.signal.windows.hamming(n)."""
    return 0.54 - 0.46 * np.cos(2.0 * np.pi * np.arange(n) / (n - 1))


def chunk_starts(length: int, chunk: int, step: int) -> list[int]:
    """Chunk start offsets: every `step`, and the last chunk ends exactly at the end
    (audio-separator `_roformer_chunk_starts`)."""
    starts: list[int] = []
    for offset in range(0, length, step):
        if offset + chunk >= length:
            tail = max(length - chunk, 0)
            if not starts or starts[-1] != tail:
                starts.append(tail)
            break
        starts.append(offset)
    return starts


def features(chunk: np.ndarray, cfg: RoformerConfig) -> tuple[np.ndarray, np.ndarray]:
    """chunk (S, chunk_samples) -> (network input (1, T, F*S*2) float32, spectrogram (S, F, T) complex).
    Feature order is [freq][channel][re, im], as the RoFormer models pack it."""
    z = stft(chunk, cfg.nfft, cfg.hop, normalized=False)  # (S, F, T)
    x = np.stack([z.real, z.imag], axis=-1)  # (S, F, T, 2)
    x = np.transpose(x, (2, 1, 0, 3))  # (T, F, S, 2)
    return x.reshape(1, x.shape[0], -1).astype(np.float32), z


def apply_mask(z: np.ndarray, mask: np.ndarray, length: int, cfg: RoformerConfig) -> np.ndarray:
    """z (S, F, T) complex, mask (1, 1, T, F*S*2) -> audio (S, length)."""
    s, f, t = z.shape
    m = mask.reshape(t, f, s, 2).astype(np.float64)
    m = np.transpose(m[..., 0] + 1j * m[..., 1], (2, 1, 0))  # (S, F, T)
    return istft(z * m, cfg.nfft, cfg.hop, length, normalized=False)


def separate_chunk(chunk: np.ndarray, network: Callable, cfg: RoformerConfig) -> np.ndarray:
    """One chunk of exactly chunk_samples -> target stem (S, chunk_samples)."""
    x, z = features(chunk, cfg)
    return apply_mask(z, network(x), chunk.shape[-1], cfg)


def separate(mix: np.ndarray, network: Callable, cfg: RoformerConfig,
             progress: Callable[[int, int], None] | None = None) -> np.ndarray:
    """mix (S, length) float -> target stem (S, length) float64, at the mix's own level.

    network(features (1, T, F*S*2) float32) -> mask (1, 1, T, F*S*2).
    Songs shorter than one chunk are zero-padded (audio-separator instead runs the
    model on the short input; the ONNX network has a fixed length)."""
    mix = np.asarray(mix, dtype=np.float64)
    peak = float(np.max(np.abs(mix)))
    gain = cfg.input_peak / peak if peak > cfg.input_peak else 1.0
    x = mix * gain

    length, chunk = x.shape[-1], cfg.chunk_samples
    padded = np.pad(x, ((0, 0), (0, max(0, chunk - length))))
    window = hamming(chunk)
    out = np.zeros_like(padded)
    counter = np.zeros(padded.shape[-1])
    starts = chunk_starts(padded.shape[-1], chunk, cfg.step)
    for i, start in enumerate(starts):
        part = padded[:, start: start + chunk].astype(np.float32)
        out[:, start: start + chunk] += separate_chunk(part, network, cfg) * window
        counter[start: start + chunk] += window
        if progress:
            progress(i + 1, len(starts))
    out /= np.maximum(counter, 1e-10)
    return out[:, :length] / gain
