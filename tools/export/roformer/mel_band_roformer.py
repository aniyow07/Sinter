"""Mel-Band RoFormer (mel-band-split RoPE transformer), inference only, split for ONNX export.

Trimmed from lucidrains/BS-RoFormer (MIT, Phil Wang) as shipped with Kimberley Jensen's
vocal model (github.com/KimberleyJensen/Mel-Band-Roformer-Vocal-Model; the checkpoint at
huggingface.co/KimberleyJSN/melbandroformer is MIT). Parameter names are unchanged so the
original checkpoint loads as it is. Shares RMSNorm, rotary embedding, attention and
feed-forward with blocks.py; the differences from BS-RoFormer are:

  - bands come from a 60-band mel filter bank and overlap: each band gathers its own
    frequencies, and frequencies in two bands get the average of both masks
  - every Transformer ends in its own RMSNorm (no final norm)
  - the mask MLPs have `depth` hidden layers (BS-RoFormer: depth - 1)

The gather and the averaging are inside core(), so the ONNX network has the same
interface as BS-RoFormer (features (1, T, F*S*2) -> mask, same layout) and the host
code (roformer_host.py, src/separation/roformer.cpp) is shared.
"""

from __future__ import annotations

import torch
from einops import rearrange
from torch import nn

from .blocks import GLU, Attention, BandSplit, FeedForward, RMSNorm, RotaryEmbedding


class Transformer(nn.Module):
    def __init__(self, dim, depth, heads, dim_head, rotary_embed):
        super().__init__()
        self.layers = nn.ModuleList(
            nn.ModuleList([Attention(dim, heads, dim_head, rotary_embed), FeedForward(dim)]) for _ in range(depth))
        self.norm = RMSNorm(dim)

    def forward(self, x):
        for attn, ff in self.layers:
            x = attn(x) + x
            x = ff(x) + x
        return self.norm(x)


def mlp(dim_in, dim_out, dim_hidden, depth):
    dims = (dim_in, *((dim_hidden,) * depth), dim_out)
    layers = []
    for i, (a, b) in enumerate(zip(dims[:-1], dims[1:])):
        layers.append(nn.Linear(a, b))
        if i < len(dims) - 2:
            layers.append(nn.Tanh())
    return nn.Sequential(*layers)


class MaskEstimator(nn.Module):
    def __init__(self, dim, dim_inputs, depth, mlp_expansion_factor=4):
        super().__init__()
        self.to_freqs = nn.ModuleList(
            nn.Sequential(mlp(dim, d * 2, dim * mlp_expansion_factor, depth), GLU(d)) for d in dim_inputs)

    def forward(self, x):
        return torch.cat([net(x[..., i, :]) for i, net in enumerate(self.to_freqs)], dim=-1)


def mel_bands(sample_rate: int, n_fft: int, num_bands: int) -> torch.Tensor:
    """(bands, freqs) bool: which STFT bins each band covers (librosa mel filter > 0),
    with the first and last bin forced in exactly as the original does."""
    from librosa import filters

    bank = torch.from_numpy(filters.mel(sr=sample_rate, n_fft=n_fft, n_mels=num_bands))
    bank[0][0] = 1.0
    bank[-1, -1] = 1.0
    bands = bank > 0
    assert bands.any(dim=0).all(), "every frequency must be in some band"
    return bands


class MelBandRoformer(nn.Module):
    def __init__(self, dim, *, depth, stereo=True, num_stems=1, time_transformer_depth=1, freq_transformer_depth=1,
                 num_bands=60, dim_head=64, heads=8, sample_rate=44100, stft_n_fft=2048, stft_hop_length=441,
                 stft_win_length=2048, stft_normalized=False, mask_estimator_depth=1, mlp_expansion_factor=4,
                 **_unused):
        super().__init__()
        assert stft_win_length == stft_n_fft, "host STFT assumes win_length == n_fft"
        self.audio_channels = 2 if stereo else 1
        self.num_stems = num_stems
        self.n_fft, self.hop, self.normalized = stft_n_fft, stft_hop_length, stft_normalized
        self.freq_bins = stft_n_fft // 2 + 1

        time_rotary, freq_rotary = RotaryEmbedding(dim_head), RotaryEmbedding(dim_head)
        self.layers = nn.ModuleList(
            nn.ModuleList([Transformer(dim, time_transformer_depth, heads, dim_head, time_rotary),
                           Transformer(dim, freq_transformer_depth, heads, dim_head, freq_rotary)])
            for _ in range(depth))

        bands = mel_bands(sample_rate, stft_n_fft, num_bands)  # (bands, F)
        freq_indices = torch.arange(self.freq_bins).repeat(num_bands, 1)[bands]  # band after band, ascending
        s = self.audio_channels
        # Features are ordered [freq][channel]: bin f of channel c sits at f*S + c.
        freq_indices = (freq_indices[:, None] * s + torch.arange(s)).reshape(-1)
        self.register_buffer("freq_indices", freq_indices, persistent=False)
        self.register_buffer("num_bands_per_freq", bands.sum(dim=0), persistent=False)
        self.num_bands = num_bands

        dims = tuple(2 * int(f) * s for f in bands.sum(dim=1).tolist())
        self.band_split = BandSplit(dim, dims)
        self.mask_estimators = nn.ModuleList(
            MaskEstimator(dim, dims, mask_estimator_depth, mlp_expansion_factor) for _ in range(num_stems))

    @property
    def feature_size(self) -> int:
        return self.freq_bins * self.audio_channels * 2

    def core(self, features):
        """features (b, t, F*S*2) real, ordered [f][s][re/im] -> mask (b, n, t, F*S*2), same order."""
        b, t, _ = features.shape
        fs = self.freq_bins * self.audio_channels
        z = features.reshape(b, t, fs, 2)
        x = z.index_select(2, self.freq_indices).reshape(b, t, -1)  # each band's bins, bands may share bins
        x = self.band_split(x)  # (b, t, bands, d)
        f, d = x.shape[2], x.shape[3]
        for time_transformer, freq_transformer in self.layers:
            x = x.permute(0, 2, 1, 3).reshape(b * f, t, d)  # attend along time, per band
            x = time_transformer(x)
            x = x.reshape(b, f, t, d).permute(0, 2, 1, 3).reshape(b * t, f, d)  # along bands, per frame
            x = freq_transformer(x)
            x = x.reshape(b, t, f, d)
        masks = torch.stack([fn(x) for fn in self.mask_estimators], dim=1)  # (b, n, t, K*2)
        n = masks.shape[1]
        masks = masks.reshape(b, n, t, -1, 2)
        # Average the masks of bins that sit in two bands: sum into place, divide by the count.
        index = self.freq_indices.view(1, 1, 1, -1, 1).expand(b, n, t, -1, 2)
        summed = torch.zeros(b, n, t, fs, 2, dtype=masks.dtype, device=masks.device).scatter_add(3, index, masks)
        count = self.num_bands_per_freq.repeat_interleave(self.audio_channels).to(masks.dtype)
        averaged = summed / count.clamp(min=1e-8).view(1, 1, 1, fs, 1)
        return averaged.reshape(b, n, t, fs * 2)

    def forward(self, audio):
        """audio (b, s, length) -> (b, n, s, length'), the original forward in torch."""
        b, s, _ = audio.shape
        window = torch.hann_window(self.n_fft, device=audio.device)
        z = torch.stft(audio.reshape(b * s, -1), self.n_fft, self.hop, window=window,
                       normalized=self.normalized, return_complex=True)  # (b*s, F, T)
        z = torch.view_as_real(z).reshape(b, s, self.freq_bins, -1, 2)
        z = rearrange(z, "b s f t c -> b (f s) t c")
        mask = self.core(rearrange(z, "b f t c -> b t (f c)"))
        mask = rearrange(mask, "b n t (f c) -> b n f t c", c=2)
        y = torch.view_as_complex(z[:, None].contiguous()) * torch.view_as_complex(mask.contiguous())
        y = rearrange(y, "b n (f s) t -> (b n s) f t", s=s)
        out = torch.istft(y, self.n_fft, self.hop, window=window, normalized=self.normalized)
        return rearrange(out, "(b n s) t -> b n s t", b=b, s=s)


def load_mel_band_roformer(ckpt_path, yaml_path) -> tuple[MelBandRoformer, dict]:
    """Model + the yaml config (as a dict) from a ZFTurbo-style checkpoint."""
    from .blocks import load_yaml

    config = load_yaml(yaml_path)
    model = MelBandRoformer(**config["model"])
    state = torch.load(ckpt_path, map_location="cpu", weights_only=True)
    if "state_dict" in state:
        state = state["state_dict"]
    model.load_state_dict(state, strict=True)
    model.eval()
    return model, config
