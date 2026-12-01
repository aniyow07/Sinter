"""SongFormer's networks, split into the pieces that are exported to ONNX.

SongFormer (tools/vendor/SongFormer) finds song sections from two self-supervised music encoders,
MuQ and MusicFM. Both have the same shape: a log-mel spectrogram (24 kHz, 2048-point FFT, hop 240,
128 bands, so 100 frames per second), a 2-layer residual conv front end that subsamples time by 4
(25 frames per second), and a 12-layer rotary Conformer. SongFormer reads the hidden state that
enters layer 10 (hidden_states[10]) of both, concatenates them (4096 values per frame, from a
420 s window and from 30 s pieces), and its head turns that into section boundaries and labels.

Exported pieces (each one is a torch module here, with the original weights):

    LogMel          wave (1, N) at 24 kHz        -> dB mel (1, 128, F)      F = N // 240; one per encoder
    Front           dB mel (1, 128, F)           -> (1, T, 1024)            T = ceil(F / 4); one per encoder
    Encoder         (1, T, 1024)                 -> (1, T, 1024)            layers 0..9 only; one per encoder
    Head            (1, T, 4096)                 -> boundary (1, T3), function (1, T3, K)   T3 = T // 3

Why the split: the front end is local (each output frame sees 37 mel frames) but huge at full
length (512 channels x 64 bands x 21000 frames is 2.75 GB per tensor for a 420 s window), so the
host runs it in overlapping time chunks; the Conformer needs the whole window at once, but with
fused attention its memory is small. Layers 10 and 11 and the final layer norm are never run.
"""

from __future__ import annotations

import math
import sys
from pathlib import Path

import numpy as np
import torch
import torch.nn.functional as F
from torch import nn

REPO = Path(__file__).resolve().parents[2]
SONGFORMER = REPO / "tools" / "vendor" / "SongFormer" / "src" / "SongFormer"
THIRD_PARTY = SONGFORMER.parent / "third_party"

SAMPLE_RATE = 24000
N_FFT = 2048
HOP = 240
N_MELS = 128
LAYER = 10                 # hidden_states[LAYER] = the input of Conformer layer LAYER
SUBSAMPLE = 4              # mel frames per encoder frame
FRONT_CONTEXT = 16         # mel frames of context each side when the front end runs in chunks (needs >= 9, multiple of 4)
DATASET_LABEL = "SongForm-HX-8Class"   # what infer.py asks the head for
MUQ_REPO = "OpenMuQ/MuQ-large-msd-iter"


def setup_imports() -> None:
    """Makes SongFormer, MuQ and MusicFM importable (infer.py does this with PYTHONPATH and cwd)."""
    for p in (str(SONGFORMER), str(THIRD_PARTY)):
        if p not in sys.path:
            sys.path.insert(0, p)
    import scipy
    scipy.inf = np.inf  # msaf (imported by SongFormer's model) still uses scipy.inf, removed in SciPy 1.12


# --- loading the original models -------------------------------------------------------------

def load_muq() -> nn.Module:
    from muq import MuQ
    return MuQ.from_pretrained(MUQ_REPO).eval()


def load_musicfm() -> nn.Module:
    setup_imports()
    from musicfm.model.musicfm_25hz import MusicFM25Hz
    home = SONGFORMER / "ckpts" / "MusicFM"
    return MusicFM25Hz(is_flash=False, stat_path=str(home / "msd_stats.json"),
                       model_path=str(home / "pretrained_msd.pt")).eval()


def load_head() -> tuple[nn.Module, object]:
    """SongFormer's own model (EMA weights, as infer.py loads them) and its config."""
    setup_imports()
    from ema_pytorch import EMA
    from omegaconf import OmegaConf
    from safetensors.torch import load_file
    from models.SongFormer import Model

    hp = OmegaConf.load(str(SONGFORMER / "configs" / "SongFormer.yaml"))
    model = Model(hp)
    ema = EMA(model, include_online_model=False)
    ema.load_state_dict(load_file(str(SONGFORMER / "ckpts" / "SongFormer.safetensors")))
    model.load_state_dict(ema.ema_model.state_dict())
    return model.eval(), hp


def allowed_labels() -> tuple[int, list[int], list[str]]:
    """(dataset id, label ids the head may answer, their names) for DATASET_LABEL."""
    setup_imports()
    from dataset.label2id import DATASET_ID_ALLOWED_LABEL_IDS, DATASET_LABEL_TO_DATASET_ID, ID_TO_LABEL
    dataset_id = DATASET_LABEL_TO_DATASET_ID[DATASET_LABEL]
    ids = sorted(DATASET_ID_ALLOWED_LABEL_IDS[dataset_id])
    return dataset_id, ids, [ID_TO_LABEL[i] for i in ids]


def encoder_parts(model: nn.Module) -> tuple[nn.Module, nn.Module, dict]:
    """(conv front end, Conformer, mel stats) of a MuQ (wrapper) or MusicFM model."""
    inner = getattr(model, "model", model)  # MuQ wraps a MuQModel; MusicFM25Hz is the model
    stat = inner.stat
    return inner.conv, inner.conformer, {"mean": float(stat["melspec_2048_mean"]), "std": float(stat["melspec_2048_std"])}


# --- exported pieces -------------------------------------------------------------------------

class LogMel(nn.Module):
    """The model's own MelSpectrogram(24000, n_fft=2048, hop=240, n_mels=128) + AmplitudeToDB, last
    frame dropped, as MuQ and MusicFM compute it. The window and mel filters come from the model:
    MusicFM's checkpoint stores slightly different ones (up to 0.002 off, about 0.09 dB), so each
    encoder gets its own LogMel. The STFT is a strided conv with a DFT basis, so it exports to plain
    ONNX ops that run on the GPU (and needs no FFT in the C++ host)."""

    def __init__(self, model: nn.Module):
        super().__init__()
        inner = getattr(model, "model", model)
        mel_stft = inner.preprocessor_melspec_2048.mel_stft
        spec, scale = mel_stft.spectrogram, mel_stft.mel_scale
        assert spec.n_fft == N_FFT and spec.hop_length == HOP and spec.center and spec.pad_mode == "reflect"
        assert spec.power == 2.0 and not spec.normalized and scale.n_mels == N_MELS
        n = torch.arange(N_FFT, dtype=torch.float64)
        k = torch.arange(N_FFT // 2 + 1, dtype=torch.float64)[:, None]
        window = spec.window.double()
        angle = 2.0 * math.pi * k * n / N_FFT
        basis = torch.cat([torch.cos(angle) * window, -torch.sin(angle) * window])  # (2 * 1025, 2048)
        self.register_buffer("basis", basis.float()[:, None, :])
        self.register_buffer("mel_t", scale.fb.T.float().contiguous())  # (128, 1025)

    def forward(self, wave):  # (1, N)
        x = F.pad(wave[:, None, :], (N_FFT // 2, N_FFT // 2), mode="reflect")
        spec = F.conv1d(x, self.basis, stride=HOP)  # (1, 2050, F + 1)
        bins = N_FFT // 2 + 1
        power = spec[:, :bins] ** 2 + spec[:, bins:] ** 2
        mel = torch.matmul(self.mel_t, power)  # (1, 128, F + 1)
        db = 10.0 * torch.log10(torch.clamp(mel, min=1e-10))
        return db[..., :-1]


class Front(nn.Module):
    """dB mel -> normalized -> conv front end (time / 4)."""

    def __init__(self, model: nn.Module):
        super().__init__()
        self.conv, _, stat = encoder_parts(model)
        self.mean, self.std = stat["mean"], stat["std"]

    def forward(self, mel):  # (1, 128, F)
        return self.conv((mel - self.mean) / self.std)


class Encoder(nn.Module):
    """The first LAYER Conformer layers; returns what enters layer LAYER (hidden_states[LAYER]).
    Same math as transformers' Wav2Vec2ConformerEncoder (eval, no mask, rotary positions), with the
    attention as one fused node and the rotary table computed from the input length (the original
    caches it in Python, which tracing would freeze to the example length)."""

    def __init__(self, model: nn.Module, fused: bool = True):
        super().__init__()
        _, conformer, _ = encoder_parts(model)
        assert conformer.config.position_embeddings_type == "rotary", conformer.config.position_embeddings_type
        self.layers = nn.ModuleList(conformer.layers[:LAYER])
        self.register_buffer("inv_freq", conformer.embed_positions.inv_freq.float().clone())
        self.heads = conformer.config.num_attention_heads
        self.fused = fused

    def rotary(self, x, cos, sin):  # x (b, n, h*d); cos/sin (1, n, 1, d)
        b, n, hd = x.shape
        x = x.reshape(b, n, self.heads, hd // self.heads)
        half = x.shape[-1] // 2
        rotated = torch.cat((-x[..., half:], x[..., :half]), dim=-1)
        return (x * cos + rotated * sin).reshape(b, n, hd)

    def attention(self, attn, x, cos, sin):
        qk = self.rotary(x, cos, sin)
        q, k, v = attn.linear_q(qk), attn.linear_k(qk), attn.linear_v(x)
        if self.fused:
            from roformer.bs_roformer import FusedAttention
            out = FusedAttention.apply(q, k, v, self.heads)
        else:
            b, n, hd = q.shape
            split = lambda t: t.reshape(b, n, self.heads, hd // self.heads).transpose(1, 2)
            out = F.scaled_dot_product_attention(split(q), split(k), split(v)).transpose(1, 2).reshape(b, n, hd)
        return attn.linear_out(out)

    def forward(self, h):  # (1, T, 1024)
        t = torch.arange(h.shape[1], device=h.device, dtype=torch.float32)
        freqs = t[:, None] * self.inv_freq[None, :]
        emb = torch.cat((freqs, freqs), dim=-1)[None, :, None, :]  # (1, T, 1, d)
        cos, sin = emb.cos(), emb.sin()
        for layer in self.layers:
            residual = h
            h = layer.ffn1(layer.ffn1_layer_norm(h)) * 0.5 + residual
            residual = h
            h = self.attention(layer.self_attn, layer.self_attn_layer_norm(h), cos, sin) + residual
            h = layer.conv_module(h) + h
            residual = h
            h = layer.ffn2(layer.ffn2_layer_norm(h)) * 0.5 + residual
            h = layer.final_layer_norm(h)
        return h


class Head(nn.Module):
    """SongFormer's head for DATASET_LABEL: (1, T, 4096) -> boundary logits (1, T3) and the logits
    of the allowed labels only (1, T3, K); infer.py masks the other labels to -inf, which is the
    same as leaving them out of the softmax."""

    def __init__(self, model: nn.Module, dataset_id: int, label_ids: list[int]):
        super().__init__()
        self.m = model
        self.register_buffer("dataset_id", torch.tensor([dataset_id], dtype=torch.long))
        self.register_buffer("label_ids", torch.tensor(label_ids, dtype=torch.long))

    def forward(self, embeddings):
        m = self.m
        x = m.input_norm(m.mixed_win_downsample(embeddings))
        x = m.down_sample_conv(x)
        x = x + m.dataset_class_prefix(self.dataset_id)[:, None, :]
        x = m.transformer(x=x, src_key_padding_mask=None)
        function = m.function_head(x).index_select(-1, self.label_ids)
        boundary = m.boundary_head(x).squeeze(-1)
        return boundary, function
