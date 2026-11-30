"""The exportable part of htdemucs: the network without the spectrogram math.

HTDemucs.forward = _spec -> _magnitude -> [network] -> _mask -> _ispec -> + time branch.
The STFT/iSTFT use complex tensors, which do not export to ONNX, so HTDemucsCore
takes the spectrogram as an input and returns the raw outputs. demucs_host.py does
the rest (and later, the C++ app).

The body of forward() below is copied from demucs 4.0.1 HTDemucs.forward (eval mode,
input already at the training length), with the spectrogram lines removed.
"""

from __future__ import annotations

import torch
from torch import nn

from demucs.htdemucs import HTDemucs
from demucs.pretrained import get_model
from einops import rearrange

from demucs_host import HTDemucsConfig


def load_htdemucs(name: str = "htdemucs") -> HTDemucs:
    """The pretrained single htdemucs model (the bag holds exactly one)."""
    bag = get_model(name)
    assert len(bag.models) == 1, "expected a single-model bag"
    model = bag.models[0]
    assert isinstance(model, HTDemucs)
    model.eval()
    return model


def load_htdemucs_bag(name: str = "htdemucs") -> tuple[list[HTDemucs], list[list[float]]]:
    """All networks of a pretrained bag and their per-stem weights.
    htdemucs: 1 network; htdemucs_ft: 4 specialists with one-hot weights (drums, bass, other, vocals)."""
    bag = get_model(name)
    models = list(bag.models)
    for m in models:
        assert isinstance(m, HTDemucs)
        assert list(m.sources) == list(bag.sources)
        m.eval()
    return models, [list(map(float, w)) for w in bag.weights]


def network_names(name: str, weights: list[list[float]], sources) -> list[str]:
    """File stem for each network: `htdemucs` alone, or `htdemucs_ft_drums` etc. for
    a bag of one-hot specialists."""
    if len(weights) == 1:
        return [name]
    names = []
    for w in weights:
        hot = [s for s, x in zip(sources, w) if x]
        names.append(f"{name}_{hot[0]}" if len(hot) == 1 else f"{name}_{len(names)}")
    return names


def config_from_model(model: HTDemucs) -> HTDemucsConfig:
    cfg = HTDemucsConfig(
        sample_rate=model.samplerate,
        channels=model.audio_channels,
        sources=tuple(model.sources),
        segment_samples=int(model.segment * model.samplerate),
        nfft=model.nfft,
        hop=model.hop_length,
    )
    assert model.cac, "host code assumes complex-as-channels"
    assert model.use_train_segment
    return cfg


class HTDemucsCore(nn.Module):
    """Inputs:  mix (1, C, L) and mag (1, 2C, F, T) = cac(spec(mix)).
    Outputs: freq_out (1, S, 2C, F, T) and time_out (1, S, C, L)."""

    def __init__(self, model: HTDemucs):
        super().__init__()
        self.m = model

    def forward(self, mix: torch.Tensor, mag: torch.Tensor):
        m = self.m
        x = mag
        B, C, Fq, T = x.shape

        mean = x.mean(dim=(1, 2, 3), keepdim=True)
        std = x.std(dim=(1, 2, 3), keepdim=True)
        x = (x - mean) / (1e-5 + std)

        xt = mix
        meant = xt.mean(dim=(1, 2), keepdim=True)
        stdt = xt.std(dim=(1, 2), keepdim=True)
        xt = (xt - meant) / (1e-5 + stdt)

        saved, saved_t, lengths, lengths_t = [], [], [], []
        for idx, encode in enumerate(m.encoder):
            lengths.append(x.shape[-1])
            inject = None
            if idx < len(m.tencoder):
                lengths_t.append(xt.shape[-1])
                tenc = m.tencoder[idx]
                xt = tenc(xt)
                if not tenc.empty:
                    saved_t.append(xt)
                else:
                    inject = xt
            x = encode(x, inject)
            if idx == 0 and m.freq_emb is not None:
                frs = torch.arange(x.shape[-2], device=x.device)
                emb = m.freq_emb(frs).t()[None, :, :, None].expand_as(x)
                x = x + m.freq_emb_scale * emb
            saved.append(x)

        if m.crosstransformer:
            if m.bottom_channels:
                b, c, f, t = x.shape
                x = rearrange(x, "b c f t-> b c (f t)")
                x = m.channel_upsampler(x)
                x = rearrange(x, "b c (f t)-> b c f t", f=f)
                xt = m.channel_upsampler_t(xt)
            x, xt = m.crosstransformer(x, xt)
            if m.bottom_channels:
                x = rearrange(x, "b c f t-> b c (f t)")
                x = m.channel_downsampler(x)
                x = rearrange(x, "b c (f t)-> b c f t", f=f)
                xt = m.channel_downsampler_t(xt)

        for idx, decode in enumerate(m.decoder):
            skip = saved.pop(-1)
            x, pre = decode(x, skip, lengths.pop(-1))
            offset = m.depth - len(m.tdecoder)
            if idx >= offset:
                tdec = m.tdecoder[idx - offset]
                length_t = lengths_t.pop(-1)
                if tdec.empty:
                    pre = pre[:, :, 0]
                    xt, _ = tdec(pre, None, length_t)
                else:
                    skip = saved_t.pop(-1)
                    xt, _ = tdec(xt, skip, length_t)

        S = len(m.sources)
        x = x.view(B, S, -1, Fq, T)
        x = x * std[:, None] + mean[:, None]
        xt = xt.view(B, S, -1, mix.shape[-1])
        xt = xt * stdt[:, None] + meant[:, None]
        return x, xt
