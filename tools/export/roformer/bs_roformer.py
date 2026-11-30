"""BS-RoFormer (band-split RoPE transformer), inference only, split for ONNX export.

Trimmed from lucidrains/BS-RoFormer (MIT, Phil Wang) as shipped in
audio-separator 0.49.0 (MIT).
Training-only parts (loss, dropout, checkpointing, device fallbacks) are removed;
parameter names are unchanged so the original checkpoints load as they are.

The model is split in two so it exports to ONNX (complex STFT ops do not):
  BSRoformer.core(features) -> mask        the network: exported to ONNX
  roformer_host.py                         STFT, complex mask multiply, iSTFT
BSRoformer.forward(audio) runs both in torch, exactly like the original forward,
and is the PyTorch reference for the parity test.
"""

from __future__ import annotations

import torch
import torch.nn.functional as F
from einops import rearrange
from torch import nn


class RMSNorm(nn.Module):
    def __init__(self, dim: int):
        super().__init__()
        self.scale = dim ** 0.5
        self.gamma = nn.Parameter(torch.ones(dim))

    def forward(self, x):
        return F.normalize(x, dim=-1) * self.scale * self.gamma


class RotaryEmbedding(nn.Module):
    """Rotary position embedding as rotary-embedding-torch applies it here
    (full head rotated, interleaved pairs, positions 0..n-1). `freqs` is stored
    in the checkpoint."""

    def __init__(self, dim: int, theta: float = 10000.0):
        super().__init__()
        freqs = 1.0 / (theta ** (torch.arange(0, dim, 2)[: dim // 2].float() / dim))
        self.freqs = nn.Parameter(freqs, requires_grad=False)

    def rotate(self, t):  # t: (b, h, n, d)
        *lead, n, d = t.shape
        angles = torch.arange(n, device=t.device, dtype=torch.float32)[:, None] * self.freqs[None, :]  # (n, d/2)
        cos, sin = angles.cos(), angles.sin()
        pairs = t.reshape(*lead, n, d // 2, 2)  # interleaved pairs (x1, x2) share one angle
        x1, x2 = pairs[..., 0], pairs[..., 1]
        # Same as t*cos + rotate_half(t)*sin with repeat_interleaved angles, written
        # per pair because the exporter mangles repeat_interleave.
        out = torch.stack((x1 * cos - x2 * sin, x2 * cos + x1 * sin), dim=-1)
        return out.reshape(*lead, n, d)


class FusedAttention(torch.autograd.Function):
    """Plain softmax(q k^T / sqrt(d)) v in torch; exported as one com.microsoft.MultiHeadAttention
    node instead of MatMul/Softmax/MatMul, so ONNX Runtime can use its fused GPU kernels."""

    @staticmethod
    def forward(ctx, q, k, v, heads):  # (b, n, h*d) each
        b, n, hd = q.shape
        split = lambda t: t.reshape(b, n, heads, hd // heads).transpose(1, 2)
        out = F.scaled_dot_product_attention(split(q), split(k), split(v))
        return out.transpose(1, 2).reshape(b, n, hd)

    @staticmethod
    def symbolic(g, q, k, v, heads):
        return g.op("com.microsoft::MultiHeadAttention", q, k, v, num_heads_i=heads)


class Attention(nn.Module):
    def __init__(self, dim, heads, dim_head, rotary_embed):
        super().__init__()
        self.heads = heads
        self.rotary_embed = rotary_embed
        self.norm = RMSNorm(dim)
        self.to_qkv = nn.Linear(dim, heads * dim_head * 3, bias=False)
        self.to_gates = nn.Linear(dim, heads)
        self.to_out = nn.Sequential(nn.Linear(heads * dim_head, dim, bias=False))
        self.fused = False  # set by use_fused_attention() before ONNX export

    def forward(self, x):
        x = self.norm(x)
        qkv = rearrange(self.to_qkv(x), "b n (qkv h d) -> qkv b h n d", qkv=3, h=self.heads)
        q, k, v = qkv[0], qkv[1], qkv[2]
        q = self.rotary_embed.rotate(q)
        k = self.rotary_embed.rotate(k)
        if self.fused:
            # (b, n, h*d) in and out: ONNX Runtime's com.microsoft.MultiHeadAttention, whose
            # GPU kernel never builds the full n x n score table (memory-efficient attention).
            out = FusedAttention.apply(rearrange(q, "b h n d -> b n (h d)"), rearrange(k, "b h n d -> b n (h d)"),
                                       rearrange(v, "b h n d -> b n (h d)"), self.heads)
            out = rearrange(out, "b n (h d) -> b h n d", h=self.heads)
        else:
            out = F.scaled_dot_product_attention(q, k, v)  # default scale 1/sqrt(dim_head)
        out = out * rearrange(self.to_gates(x), "b n h -> b h n 1").sigmoid()
        return self.to_out(rearrange(out, "b h n d -> b n (h d)"))


class FeedForward(nn.Module):
    def __init__(self, dim, mult=4):
        super().__init__()
        inner = dim * mult
        # Indices match the original Sequential (the two Dropouts were 3 and 5).
        self.net = nn.Sequential(RMSNorm(dim), nn.Linear(dim, inner), nn.GELU(), nn.Identity(),
                                 nn.Linear(inner, dim), nn.Identity())

    def forward(self, x):
        return self.net(x)


class Transformer(nn.Module):
    def __init__(self, dim, depth, heads, dim_head, rotary_embed):
        super().__init__()
        self.layers = nn.ModuleList(
            nn.ModuleList([Attention(dim, heads, dim_head, rotary_embed), FeedForward(dim)]) for _ in range(depth))

    def forward(self, x):
        for attn, ff in self.layers:
            x = attn(x) + x
            x = ff(x) + x
        return x


class BandSplit(nn.Module):
    def __init__(self, dim, dim_inputs):
        super().__init__()
        self.dim_inputs = dim_inputs
        self.to_features = nn.ModuleList(nn.Sequential(RMSNorm(d), nn.Linear(d, dim)) for d in dim_inputs)

    def forward(self, x):
        parts = x.split(self.dim_inputs, dim=-1)
        return torch.stack([net(p) for p, net in zip(parts, self.to_features)], dim=-2)


def mlp(dim_in, dim_out, dim_hidden, depth):
    dims = (dim_in, *((dim_hidden,) * (depth - 1)), dim_out)
    layers = []
    for i, (a, b) in enumerate(zip(dims[:-1], dims[1:])):
        layers.append(nn.Linear(a, b))
        if i < len(dims) - 2:
            layers.append(nn.Tanh())
    return nn.Sequential(*layers)


class GLU(nn.Module):
    """nn.GLU(dim=-1) with the split size fixed (the exporter's GLU misreads the shape)."""

    def __init__(self, half: int):
        super().__init__()
        self.half = half

    def forward(self, x):
        return x[..., : self.half] * torch.sigmoid(x[..., self.half:])


class MaskEstimator(nn.Module):
    def __init__(self, dim, dim_inputs, depth, mlp_expansion_factor=4):
        super().__init__()
        self.to_freqs = nn.ModuleList(
            nn.Sequential(mlp(dim, d * 2, dim * mlp_expansion_factor, depth), GLU(d)) for d in dim_inputs)

    def forward(self, x):
        return torch.cat([net(x[..., i, :]) for i, net in enumerate(self.to_freqs)], dim=-1)


class BSRoformer(nn.Module):
    def __init__(self, dim, *, depth, freqs_per_bands, stereo=True, num_stems=1, time_transformer_depth=1,
                 freq_transformer_depth=1, dim_head=64, heads=8, mask_estimator_depth=2, mlp_expansion_factor=4,
                 stft_n_fft=2048, stft_hop_length=441, stft_win_length=2048, stft_normalized=False, **_unused):
        super().__init__()
        assert stft_win_length == stft_n_fft, "host STFT assumes win_length == n_fft"
        self.audio_channels = 2 if stereo else 1
        self.num_stems = num_stems
        self.n_fft, self.hop, self.normalized = stft_n_fft, stft_hop_length, stft_normalized
        self.freq_bins = stft_n_fft // 2 + 1
        assert sum(freqs_per_bands) == self.freq_bins

        time_rotary, freq_rotary = RotaryEmbedding(dim_head), RotaryEmbedding(dim_head)
        self.layers = nn.ModuleList(
            nn.ModuleList([Transformer(dim, time_transformer_depth, heads, dim_head, time_rotary),
                           Transformer(dim, freq_transformer_depth, heads, dim_head, freq_rotary)])
            for _ in range(depth))
        self.final_norm = RMSNorm(dim)
        dims = tuple(2 * f * self.audio_channels for f in freqs_per_bands)
        self.band_split = BandSplit(dim, dims)
        self.mask_estimators = nn.ModuleList(
            MaskEstimator(dim, dims, mask_estimator_depth, mlp_expansion_factor) for _ in range(num_stems))

    @property
    def feature_size(self) -> int:
        return self.freq_bins * self.audio_channels * 2

    def core(self, features):
        """features (b, t, F*S*2) real, ordered [f][s][re/im] -> mask (b, n, t, F*S*2), same order."""
        x = self.band_split(features)  # (b, t, bands, d)
        b, t, f, d = x.shape
        # Plain permute/reshape instead of einops pack/unpack: same math, cleaner ONNX.
        for time_transformer, freq_transformer in self.layers:
            x = x.permute(0, 2, 1, 3).reshape(b * f, t, d)  # attend along time, per band
            x = time_transformer(x)
            x = x.reshape(b, f, t, d).permute(0, 2, 1, 3).reshape(b * t, f, d)  # along bands, per frame
            x = freq_transformer(x)
            x = x.reshape(b, t, f, d)
        x = self.final_norm(x)
        return torch.stack([fn(x) for fn in self.mask_estimators], dim=1)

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


def use_fused_attention(model: nn.Module, fused: bool = True) -> None:
    """Switch every attention layer to the exportable fused form (same math)."""
    for m in model.modules():
        if isinstance(m, Attention):
            m.fused = fused


def load_bs_roformer(ckpt_path, yaml_path) -> tuple[BSRoformer, dict]:
    """Model + the yaml config (as a dict) from an audio-separator / ZFTurbo checkpoint."""
    import yaml

    class Loader(yaml.SafeLoader):
        pass

    Loader.add_constructor("tag:yaml.org,2002:python/tuple", lambda l, n: tuple(l.construct_sequence(n)))
    with open(yaml_path, encoding="utf-8") as f:
        config = yaml.load(f, Loader=Loader)
    m = dict(config["model"])
    m["freqs_per_bands"] = tuple(m["freqs_per_bands"])
    model = BSRoformer(**m)
    state = torch.load(ckpt_path, map_location="cpu", weights_only=True)
    model.load_state_dict(state, strict=True)
    model.eval()
    return model, config
