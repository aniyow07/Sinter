"""Unit tests: songformer_host.py matches SongFormer's own code (CPU only, no model weights needed).

    uv run --project tools python -m unittest discover -s tools/export
"""

from __future__ import annotations

import math
import unittest

import numpy as np
import torch
from torch import nn

import songformer_core as core
import songformer_host as host

core.setup_imports()
from postprocessing.functional import postprocess_functional_structure  # noqa: E402  (SongFormer)
from postprocessing.helpers import local_maxima as sf_local_maxima, peak_picking as sf_peak_picking  # noqa: E402

LABELS = ["intro", "verse", "chorus", "bridge", "inst", "outro", "silence", "prechorus"]


def settings(**overrides) -> host.Settings:
    s = host.Settings(sample_rate=24000, subsample=4, front_context=16, front_chunk=6000, window_seconds=420,
                      piece_seconds=30, frame_rate=8.333, local_maxima_filter_size=3, peak_window_seconds=12,
                      labels=LABELS)
    for k, v in overrides.items():
        setattr(s, k, v)
    return s


def infer_rules(msa_list):
    """infer.py's rule_post_processing, copied: infer.py itself loads every model on import."""
    if len(msa_list) <= 2:
        return msa_list
    result = msa_list.copy()
    while len(result) > 2:
        if result[1][0] - result[0][0] < 1.0 and len(result) > 2:
            result[0] = (result[0][0], result[1][1])
            result = [result[0]] + result[2:]
        else:
            break
    while len(result) > 2:
        if result[-1][0] - result[-2][0] < 1.0:
            result = result[:-2] + [result[-1]]
        else:
            break
    while len(result) > 2:
        if result[0][1] == result[1][1] and result[1][0] <= 10.0:
            result = [(result[0][0], result[0][1])] + result[2:]
        else:
            break
    while len(result) > 2:
        if result[-2][1] == result[-3][1] and result[-1][0] - result[-2][0] <= 10.0:
            result = result[:-2] + [result[-1]]
        else:
            break
    return result


class Res(nn.Module):
    """A front end shaped like MuQ's / MusicFM's (two residual 3x3 conv blocks, stride 2 in time)."""

    def __init__(self):
        super().__init__()
        torch.manual_seed(0)
        self.a = nn.Conv2d(1, 4, 3, padding=1, stride=2)
        self.a2 = nn.Conv2d(4, 4, 3, padding=1)
        self.b = nn.Conv2d(4, 4, 3, padding=1, stride=2)
        self.b2 = nn.Conv2d(4, 4, 3, padding=1)
        self.skip_a = nn.Conv2d(1, 4, 3, padding=1, stride=2)
        self.skip_b = nn.Conv2d(4, 4, 3, padding=1, stride=2)

    def forward(self, x):  # (1, F, T) -> (1, ceil(T / 4), 4 * F / 4)
        x = x[:, None]
        x = torch.relu(self.a2(torch.relu(self.a(x))) + self.skip_a(x))
        x = torch.relu(self.b2(torch.relu(self.b(x))) + self.skip_b(x))
        return x.permute(0, 3, 1, 2).flatten(2)


class PostProcessingTests(unittest.TestCase):
    def test_local_maxima_matches_songformer(self):
        x = np.random.default_rng(0).random(500)
        x[100:103] = 0.9  # a plateau: ties
        ref, _ = sf_local_maxima(torch.from_numpy(x), filter_size=3)
        np.testing.assert_array_equal(host.local_maxima(x, 3), ref.numpy())

    def test_peak_picking_matches_songformer(self):
        x = host.local_maxima(np.random.default_rng(1).random(800), 3)
        np.testing.assert_allclose(host.peak_picking(x, 99, 99), sf_peak_picking(x, 99, 99), rtol=0, atol=1e-12)

    def test_rules_match_infer(self):
        rng = np.random.default_rng(2)
        for _ in range(300):
            times = np.cumsum(rng.choice([0.4, 3.0, 8.0, 12.0, 30.0], size=rng.integers(2, 9)))
            points = [(0.0, LABELS[rng.integers(3)])] + [(float(t), LABELS[rng.integers(3)]) for t in times[:-1]]
            points.append((float(times[-1]), "end"))
            self.assertEqual(host.rule_post_processing(points), infer_rules(points))

    def test_sections_match_songformer(self):
        """Random logits through both post-processings (SongFormer's over all 128 labels, the others -inf)."""
        from dataset.label2id import LABEL_TO_ID
        ids = [LABEL_TO_ID[l] for l in LABELS]
        hp = type("Cfg", (), {"local_maxima_filter_size": 3, "frame_rates": 8.333})
        rng = np.random.default_rng(3)
        for trial in range(20):
            t = 1500
            boundary = rng.normal(-4, 1.5, t)
            boundary[rng.integers(0, t, 12)] += 6  # some clear boundaries
            function = rng.normal(0, 1, (t, len(LABELS)))
            full = np.full((t, 128), -np.inf)
            full[:, ids] = function
            ref = postprocess_functional_structure({"boundary_logits": torch.from_numpy(boundary)[None],
                                                    "function_logits": torch.from_numpy(full)[None]}, hp)
            ref = infer_rules(ref)
            got = host.sections_from_logits(boundary, function, settings())
            self.assertEqual([(round(x.start, 9), x.label) for x in got], [(round(p[0], 9), p[1]) for p in ref[:-1]],
                             f"trial {trial}")
            self.assertAlmostEqual(got[-1].end, ref[-1][0])


class FrontChunkTests(unittest.TestCase):
    def test_chunked_equals_one_run(self):
        front = Res().eval()
        run = lambda m: (front(torch.from_numpy(m)).detach().numpy(),)
        for frames in (37, 400, 1601, 2003):
            mel = np.random.default_rng(frames).standard_normal((1, 16, frames)).astype(np.float32)
            (one,) = run(mel)
            self.assertEqual(one.shape[1], math.ceil(frames / 4))
            for chunk in (16, 100, 400):
                many = host.front_chunked(run, mel, chunk, 16, 4)
                # torch picks conv kernels by size, so the last bit may differ; a missing neighbour would not
                np.testing.assert_allclose(many, one, rtol=0, atol=1e-6, err_msg=f"{frames} frames in chunks of {chunk}")

    def test_too_little_context_is_not_exact(self):
        """Guards the test above: with no context the chunk edges do differ."""
        front = Res().eval()
        run = lambda m: (front(torch.from_numpy(m)).detach().numpy(),)
        mel = np.random.default_rng(0).standard_normal((1, 16, 800)).astype(np.float32)
        self.assertGreater(np.abs(host.front_chunked(run, mel, 100, 0, 4) - run(mel)[0]).max(), 1e-3)


class WindowTests(unittest.TestCase):
    """Window and frame bookkeeping, with stand-in networks (40 ms frames in, 3 per head frame out)."""

    def fake(self):
        sr, sub = 24000, 4
        mel = lambda w: (np.zeros((1, 128, w.shape[1] // 240), np.float32),)
        front = lambda m: (np.zeros((1, math.ceil(m.shape[2] / sub), 1024), np.float32),)
        enc = lambda h: (h,)
        self.windows = []

        def head(e):
            self.windows.append(e.shape[1])
            t3 = e.shape[1] // 3
            return np.full((1, t3), -5.0, np.float32), np.zeros((1, t3, len(LABELS)), np.float32)
        return host.Networks(host.Encoder(mel, front, enc), host.Encoder(mel, front, enc), head), sr

    def test_short_song_is_one_window(self):
        nets, sr = self.fake()
        boundary, function = host.song_logits(np.zeros(sr * 200, np.float32), nets, settings())
        self.assertEqual(self.windows, [5000])           # 200 s at 25 frames per second
        self.assertEqual(len(boundary), 5000 // 3)
        self.assertEqual(function.shape, (5000 // 3, len(LABELS)))

    def test_long_song_is_two_windows(self):
        nets, sr = self.fake()
        boundary, _ = host.song_logits(np.zeros(sr * 500, np.float32), nets, settings())
        self.assertEqual(self.windows, [10500, 2000])    # 420 s, then the last 80 s
        self.assertEqual(len(boundary), 3500 + 666)


if __name__ == "__main__":
    unittest.main()
