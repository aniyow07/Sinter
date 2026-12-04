"""RoFormer building blocks shared by the exported models, inference only.

Trimmed from lucidrains/BS-RoFormer (MIT, Phil Wang) as shipped in audio-separator 0.49.0
(MIT) and with Kimberley Jensen's Mel-Band RoFormer. Training-only parts (loss, dropout,
checkpointing, device fallbacks) are removed; parameter names are unchanged so the original
checkpoints load as they are. The models themselves are in mel_band_roformer.py (vocals)
and songformer_core.py uses FusedAttention.

The models are split in two so they export to ONNX (complex STFT ops do not):
  Model.core(features) -> mask             the network: exported to ONNX
  roformer_host.py                         STFT, complex mask multiply, iSTFT
Model.forward(audio) runs both in torch, exactly like the original forward,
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


class BandSplit(nn.Module):
    def __init__(self, dim, dim_inputs):
        super().__init__()
        self.dim_inputs = dim_inputs
        self.to_features = nn.ModuleList(nn.Sequential(RMSNorm(d), nn.Linear(d, dim)) for d in dim_inputs)

    def forward(self, x):
        parts = x.split(self.dim_inputs, dim=-1)
        return torch.stack([net(p) for p, net in zip(parts, self.to_features)], dim=-2)


class GLU(nn.Module):
    """nn.GLU(dim=-1) with the split size fixed (the exporter's GLU misreads the shape)."""

    def __init__(self, half: int):
        super().__init__()
        self.half = half

    def forward(self, x):
        return x[..., : self.half] * torch.sigmoid(x[..., self.half:])


def use_fused_attention(model: nn.Module, fused: bool = True) -> None:
    """Switch every attention layer to the exportable fused form (same math)."""
    for m in model.modules():
        if isinstance(m, Attention):
            m.fused = fused


def load_yaml(yaml_path) -> dict:
    """A ZFTurbo / audio-separator model config (they use !!python/tuple)."""
    import yaml

    class Loader(yaml.SafeLoader):
        pass

    Loader.add_constructor("tag:yaml.org,2002:python/tuple", lambda l, n: tuple(l.construct_sequence(n)))
    with open(yaml_path, encoding="utf-8") as f:
        return yaml.load(f, Loader=Loader)
