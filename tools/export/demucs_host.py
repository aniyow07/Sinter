"""Host-side htdemucs code: everything around the exported ONNX network.

The ONNX file holds only the neural network. This module does the rest in plain
numpy, written to be ported line by line to C++ (src/analysis/):

    separate(mix)                       whole song -> 4 stems
      for each overlapping chunk:       chunk_offsets(), chunk_input()
        spec(chunk)                     STFT -> complex spectrogram
        cac(z)                          complex -> real "channels" input for the network
        network(chunk, mag)             ONNX: returns freq-branch + time-branch outputs
        uncac(freq_out) + ispec(...)    back to audio
        add the time branch, weight, overlap-add

It mirrors demucs 4.0.1 `apply_model(model, mix, shifts=0, split=True,
overlap=0.25)` and `HTDemucs._spec/_ispec/_magnitude/_mask`. No random shifts:
the app wants deterministic, single-pass output.
"""

from __future__ import annotations

import math
from dataclasses import dataclass
from typing import Callable

import numpy as np

# ---------------------------------------------------------------------------
# Model settings (htdemucs). Written to models/htdemucs.json by the exporter.
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class HTDemucsConfig:
    sample_rate: int = 44100
    channels: int = 2
    sources: tuple[str, ...] = ("drums", "bass", "other", "vocals")
    segment_samples: int = 343980  # int(7.8 s * 44100): the network's fixed input length
    nfft: int = 4096
    hop: int = 1024
    overlap: float = 0.25

    @property
    def freq_bins(self) -> int:
        return self.nfft // 2  # the Nyquist bin is dropped

    @property
    def frames(self) -> int:
        return math.ceil(self.segment_samples / self.hop)


# ---------------------------------------------------------------------------
# STFT / iSTFT (torch.stft / torch.istft semantics: hann window (periodic),
# center=True with reflect padding). htdemucs uses normalized=True, BS-RoFormer False.
# ---------------------------------------------------------------------------


def hann(n: int) -> np.ndarray:
    """Periodic Hann window, like torch.hann_window(n)."""
    return (0.5 - 0.5 * np.cos(2.0 * np.pi * np.arange(n) / n)).astype(np.float64)


def stft(x: np.ndarray, nfft: int, hop: int, normalized: bool = True) -> np.ndarray:
    """x: (..., length) real -> (..., nfft//2+1, frames) complex. Matches torch.stft
    (center=True, pad_mode='reflect', onesided; normalized as given)."""
    *lead, length = x.shape
    x2 = x.reshape(-1, length).astype(np.float64)
    x2 = np.pad(x2, ((0, 0), (nfft // 2, nfft // 2)), mode="reflect")
    frames = 1 + (x2.shape[-1] - nfft) // hop
    window = hann(nfft)
    idx = np.arange(nfft)[None, :] + hop * np.arange(frames)[:, None]  # (frames, nfft)
    segments = x2[:, idx] * window  # (batch, frames, nfft)
    z = np.fft.rfft(segments, axis=-1)
    if normalized:
        z /= math.sqrt(nfft)
    z = np.swapaxes(z, -1, -2)  # (batch, freqs, frames)
    return z.reshape(*lead, z.shape[-2], z.shape[-1])


def istft(z: np.ndarray, nfft: int, hop: int, length: int, normalized: bool = True) -> np.ndarray:
    """Inverse of stft(): (..., nfft//2+1, frames) -> (..., length). Matches torch.istft
    (center=True, hann window, window-squared normalisation; normalized as given)."""
    *lead, freqs, frames = z.shape
    z2 = z.reshape(-1, freqs, frames)
    window = hann(nfft)
    segments = np.fft.irfft(np.swapaxes(z2, -1, -2), n=nfft, axis=-1)
    if normalized:
        segments *= math.sqrt(nfft)
    segments *= window
    total = nfft + hop * (frames - 1)
    out = np.zeros((z2.shape[0], total))
    envelope = np.zeros(total)
    for f in range(frames):
        out[:, f * hop: f * hop + nfft] += segments[:, f]
        envelope[f * hop: f * hop + nfft] += window ** 2
    start = nfft // 2
    out = out[:, start: start + length]
    envelope = envelope[start: start + length]
    out /= np.where(envelope > 1e-11, envelope, 1.0)
    if out.shape[-1] < length:  # torch.istft pads with zeros past the last frame
        out = np.pad(out, ((0, 0), (0, length - out.shape[-1])))
    return out.reshape(*lead, length)


# ---------------------------------------------------------------------------
# HTDemucs spectrogram conventions (_spec, _ispec, _magnitude with cac=True, _mask)
# ---------------------------------------------------------------------------


def spec(x: np.ndarray, cfg: HTDemucsConfig) -> np.ndarray:
    """Like HTDemucs._spec: (..., length) -> (..., nfft//2, length/hop) complex."""
    hl, length = cfg.hop, x.shape[-1]
    le = math.ceil(length / hl)
    pad = hl // 2 * 3
    widths = [(0, 0)] * (x.ndim - 1) + [(pad, pad + le * hl - length)]
    x = np.pad(x, widths, mode="reflect")
    z = stft(x, cfg.nfft, hl)[..., :-1, :]  # drop the Nyquist bin
    assert z.shape[-1] == le + 4, (z.shape, le)
    return z[..., 2: 2 + le]


def ispec(z: np.ndarray, length: int, cfg: HTDemucsConfig) -> np.ndarray:
    """Like HTDemucs._ispec: inverse of spec()."""
    hl = cfg.hop
    widths = [(0, 0)] * (z.ndim - 2) + [(0, 1), (2, 2)]  # restore Nyquist bin, 2 frames each side
    z = np.pad(z, widths)
    pad = hl // 2 * 3
    le = hl * math.ceil(length / hl) + 2 * pad
    x = istft(z, cfg.nfft, hl, le)
    return x[..., pad: pad + length]


def cac(z: np.ndarray) -> np.ndarray:
    """Complex-as-channels, like HTDemucs._magnitude (cac=True):
    (B, C, F, T) complex -> (B, C*2, F, T) real, channel order [c0.re, c0.im, c1.re, c1.im]."""
    b, c, f, t = z.shape
    m = np.stack([z.real, z.imag], axis=2)  # (B, C, 2, F, T)
    return m.reshape(b, c * 2, f, t)


def uncac(m: np.ndarray) -> np.ndarray:
    """Inverse of cac() per source, like HTDemucs._mask (cac=True):
    (B, S, C*2, F, T) real -> (B, S, C, F, T) complex."""
    b, s, c2, f, t = m.shape
    m = m.reshape(b, s, c2 // 2, 2, f, t)
    return m[:, :, :, 0] + 1j * m[:, :, :, 1]


# ---------------------------------------------------------------------------
# One network pass and the chunked whole-song pipeline
# ---------------------------------------------------------------------------

# network(mix_chunk (1,C,L) float32, mag (1,C*2,F,T) float32) -> (freq_out (1,S,C*2,F,T), time_out (1,S,C,L))
Network = Callable[[np.ndarray, np.ndarray], tuple[np.ndarray, np.ndarray]]


def network_inputs(chunk: np.ndarray, cfg: HTDemucsConfig) -> tuple[np.ndarray, np.ndarray]:
    """chunk: (C, segment_samples) -> the two float32 inputs of the ONNX network."""
    mix = chunk[None].astype(np.float32)
    mag = cac(spec(chunk[None].astype(np.float64), cfg)).astype(np.float32)
    return mix, mag


def separate_chunk(chunk: np.ndarray, network: Network, cfg: HTDemucsConfig) -> np.ndarray:
    """One full-length chunk (C, segment_samples) -> (S, C, segment_samples)."""
    mix, mag = network_inputs(chunk, cfg)
    freq_out, time_out = network(mix, mag)
    z = uncac(freq_out.astype(np.float64))
    x = ispec(z, cfg.segment_samples, cfg)
    return (x + time_out.astype(np.float64))[0]


def chunk_offsets(length: int, cfg: HTDemucsConfig) -> tuple[int, list[int]]:
    """Start sample of every chunk, and the stride between them."""
    stride = int((1 - cfg.overlap) * cfg.segment_samples)
    return stride, list(range(0, length, stride))


def chunk_input(mix: np.ndarray, offset: int, cfg: HTDemucsConfig) -> tuple[np.ndarray, int, int]:
    """The network input for the chunk starting at `offset`.

    A chunk is segment_samples long. The last chunk is shorter (`valid`); demucs then
    centres it in a full window that borrows real audio from before it, padding with
    zeros only past the ends of the song. Returns (input, valid, trim) where the
    chunk's own samples sit at input[:, trim:trim + valid].
    """
    total = mix.shape[-1]
    seg = cfg.segment_samples
    valid = min(seg, total - offset)
    delta = seg - valid
    start = offset - delta // 2
    lo, hi = max(0, start), min(total, start + seg)
    out = np.zeros((mix.shape[0], seg), dtype=mix.dtype)
    out[:, lo - start: hi - start] = mix[:, lo:hi]
    return out, valid, delta // 2


def transition_weight(cfg: HTDemucsConfig) -> np.ndarray:
    """Triangle weight used to blend overlapping chunks (transition_power = 1)."""
    seg = cfg.segment_samples
    w = np.concatenate([np.arange(1, seg // 2 + 1), np.arange(seg - seg // 2, 0, -1)]).astype(np.float64)
    return w / w.max()


def separate(mix: np.ndarray, network: Network, cfg: HTDemucsConfig = HTDemucsConfig(),
             progress: Callable[[int, int], None] | None = None) -> np.ndarray:
    """Whole song (C, length) at cfg.sample_rate -> stems (S, C, length)."""
    channels, length = mix.shape
    out = np.zeros((len(cfg.sources), channels, length))
    weight_sum = np.zeros(length)
    weight = transition_weight(cfg)
    _, offsets = chunk_offsets(length, cfg)
    for i, offset in enumerate(offsets):
        chunk, valid, trim = chunk_input(mix, offset, cfg)
        stems = separate_chunk(chunk, network, cfg)[..., trim: trim + valid]
        out[..., offset: offset + valid] += weight[:valid] * stems
        weight_sum[offset: offset + valid] += weight[:valid]
        if progress:
            progress(i + 1, len(offsets))
    return out / weight_sum


def separate_bag(mix: np.ndarray, networks: list[Network], weights: list[list[float]],
                 cfg: HTDemucsConfig = HTDemucsConfig(),
                 progress: Callable[[int, int, int], None] | None = None) -> np.ndarray:
    """A bag of networks (like htdemucs_ft: one specialist per stem) -> stems (S, C, length).

    Mirrors demucs BagOfModels in apply_model: each network separates the whole song,
    and stem s is the weighted average over networks with weights[k][s]. A network
    whose weights are all zero for the stems still needed is skipped."""
    w = np.asarray(weights, dtype=np.float64)  # (networks, S)
    out = np.zeros((len(cfg.sources), mix.shape[0], mix.shape[-1]))
    for k, network in enumerate(networks):
        if not w[k].any():
            continue
        report = (lambda i, n, k=k: progress(k + 1, i, n)) if progress else None
        out += w[k][:, None, None] * separate(mix, network, cfg, report)
        if hasattr(network, "close"):  # let the caller free this network before the next one
            network.close()
    return out / w.sum(axis=0)[:, None, None]
