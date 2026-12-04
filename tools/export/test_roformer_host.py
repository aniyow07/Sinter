"""Unit tests: roformer_host.py matches torch / audio-separator exactly.

    uv run --project tools python -m unittest discover -s tools/export
"""

from __future__ import annotations

import unittest
from pathlib import Path

import numpy as np
import torch
from scipy.signal import windows

import roformer_host as host
from demucs_host import istft, stft

CFG = host.RoformerConfig()
MODELS = Path(__file__).resolve().parents[2] / "models"
HAVE_CHECKPOINT = (MODELS / "MelBandRoformer.ckpt").exists()


def rel_err(a, b) -> float:
    return float(np.max(np.abs(a - b)) / (np.max(np.abs(b)) + 1e-12))


def identity_mask(x: np.ndarray) -> np.ndarray:
    """A mask of 1 + 0j everywhere, in the network's output layout."""
    m = np.zeros((1, 1) + x.shape[1:], dtype=np.float32)
    m[..., 0::2] = 1.0
    return m


class StftTests(unittest.TestCase):
    def test_unnormalized_stft_matches_torch(self):
        x = np.random.default_rng(1).standard_normal((2, 30_000))
        ours = stft(x, 2048, 441, normalized=False)
        ref = torch.stft(torch.from_numpy(x), 2048, 441, window=torch.hann_window(2048, dtype=torch.float64),
                         return_complex=True).numpy()
        self.assertLess(rel_err(ours, ref), 1e-10)
        back = istft(ref, 2048, 441, x.shape[-1], normalized=False)
        ref_back = torch.istft(torch.from_numpy(ref), 2048, 441, window=torch.hann_window(2048, dtype=torch.float64),
                               length=x.shape[-1]).numpy()
        self.assertLess(rel_err(back, ref_back), 1e-10)


class ChunkingTests(unittest.TestCase):
    def test_hamming_matches_scipy(self):
        np.testing.assert_allclose(host.hamming(1001), windows.hamming(1001), atol=1e-12)

    def test_chunk_starts_match_audio_separator(self):
        # audio-separator 0.49.0 MDXCSeparator._roformer_chunk_starts, worked by hand.
        self.assertEqual(host.chunk_starts(10, 4, 2), [0, 2, 4, 6])
        self.assertEqual(host.chunk_starts(11, 4, 2), [0, 2, 4, 6, 7])
        self.assertEqual(host.chunk_starts(3, 4, 1), [0])
        self.assertEqual(host.chunk_starts(4, 4, 1), [0])

    def test_identity_mask_gives_back_the_chunk(self):
        chunk = np.random.default_rng(2).standard_normal((2, CFG.chunk_samples)).astype(np.float32)
        x, z = host.features(chunk, CFG)
        self.assertEqual(x.shape, (1, CFG.frames, CFG.feature_size))
        out = host.apply_mask(z, identity_mask(x), chunk.shape[-1], CFG)
        self.assertLess(rel_err(out, chunk), 1e-6)

    def test_identity_network_gives_back_the_mix_at_its_own_level(self):
        rng = np.random.default_rng(3)
        loud = 1.5 * rng.standard_normal((2, CFG.chunk_samples * 2 + 12345))  # peak > 0.9: input gets limited
        for mix in (loud, loud[:, :50_000]):  # second one is shorter than one chunk
            out = host.separate(mix, identity_mask, CFG)
            self.assertEqual(out.shape, mix.shape)
            self.assertLess(rel_err(out, mix), 1e-6)


@unittest.skipUnless(HAVE_CHECKPOINT, "Mel-Band RoFormer (Kim) checkpoint not in models/")
class ModelTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from export_roformer import load
        cls.model, cls.cfg, _ = load("kim", MODELS)

    def test_config_matches_the_model(self):
        self.assertEqual(self.cfg, CFG)

    def test_host_around_core_equals_full_forward(self):
        chunk = 0.1 * np.random.default_rng(4).standard_normal((2, CFG.chunk_samples)).astype(np.float32)

        def network(x):
            with torch.no_grad():
                return self.model.core(torch.from_numpy(x)).numpy()

        ours = host.separate_chunk(chunk, network, CFG)
        with torch.no_grad():
            ref = self.model(torch.from_numpy(chunk)[None])[0, 0].numpy()
        self.assertLess(rel_err(ours, ref), 1e-4)


if __name__ == "__main__":
    unittest.main()
