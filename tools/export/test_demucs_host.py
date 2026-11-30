"""Unit tests: our host code matches demucs/torch exactly.

    uv run --project tools python -m unittest discover -s tools/export
"""

from __future__ import annotations

import unittest

import numpy as np
import torch

from demucs.apply import TensorChunk
from demucs.spec import ispectro, spectro

import demucs_host as host
from htdemucs_core import HTDemucsCore, config_from_model, load_htdemucs

CFG = host.HTDemucsConfig()

# demucs builds its Hann window in float32 (torch.hann_window default) before casting,
# so matching torch is limited to ~1e-7; our own round trips are exact to 1e-10.
TORCH_TOL = 1e-6


def rel_err(a: np.ndarray, b: np.ndarray) -> float:
    return float(np.max(np.abs(a - b)) / (np.max(np.abs(b)) + 1e-12))


class StftTests(unittest.TestCase):
    def setUp(self):
        self.x = np.random.default_rng(1).standard_normal((2, 50_000))

    def test_stft_matches_torch(self):
        ours = host.stft(self.x, 4096, 1024)
        ref = spectro(torch.from_numpy(self.x), 4096, 1024).numpy()
        self.assertEqual(ours.shape, ref.shape)
        self.assertLess(rel_err(ours, ref), TORCH_TOL)

    def test_istft_matches_torch(self):
        z = spectro(torch.from_numpy(self.x), 4096, 1024)
        ours = host.istft(z.numpy(), 4096, 1024, self.x.shape[-1])
        ref = ispectro(z, 1024, length=self.x.shape[-1]).numpy()
        self.assertLess(rel_err(ours, ref), TORCH_TOL)

    def test_round_trip_returns_the_input(self):
        z = host.stft(self.x, 4096, 1024)
        back = host.istft(z, 4096, 1024, self.x.shape[-1])
        self.assertLess(rel_err(back, self.x), 1e-10)


class HTDemucsSpecTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.model = load_htdemucs()
        cls.cfg = config_from_model(cls.model)

    def test_config_matches_the_model(self):
        self.assertEqual(self.cfg, CFG)

    def test_spec_and_ispec_match_the_model(self):
        x = np.random.default_rng(2).standard_normal((1, 2, CFG.segment_samples))
        ours = host.spec(x, CFG)
        ref = self.model._spec(torch.from_numpy(x)).numpy()
        self.assertEqual(ours.shape, ref.shape)
        self.assertLess(rel_err(ours, ref), TORCH_TOL)

        back = host.ispec(ours, CFG.segment_samples, CFG)
        ref_back = self.model._ispec(torch.from_numpy(ref), CFG.segment_samples).numpy()
        self.assertLess(rel_err(back, ref_back), TORCH_TOL)
        # (Not a perfect round trip: demucs drops the Nyquist bin and edge frames by design.)

    def test_cac_round_trip_matches_the_model_layout(self):
        z = host.spec(np.random.default_rng(3).standard_normal((1, 2, 20_000)), CFG)
        m = host.cac(z)
        ref = self.model._magnitude(torch.from_numpy(z)).numpy()
        np.testing.assert_array_equal(m, ref)
        # _mask treats the network output (B, S, 2C, F, T) the same way.
        stacked = np.stack([m, 2 * m], axis=1)
        ref_mask = self.model._mask(None, torch.from_numpy(stacked)).numpy()
        np.testing.assert_array_equal(host.uncac(stacked), ref_mask)

    def test_one_chunk_through_core_equals_full_forward(self):
        chunk = 0.1 * np.random.default_rng(4).standard_normal((2, CFG.segment_samples)).astype(np.float32)
        core = HTDemucsCore(self.model).eval()

        def torch_network(mix, mag):
            with torch.no_grad():
                f, t = core(torch.from_numpy(mix), torch.from_numpy(mag))
            return f.numpy(), t.numpy()

        ours = host.separate_chunk(chunk, torch_network, CFG)
        with torch.no_grad():
            ref = self.model(torch.from_numpy(chunk[None]))[0].numpy()
        self.assertLess(rel_err(ours, ref), 1e-4)


class ChunkingTests(unittest.TestCase):
    def test_chunk_input_matches_demucs_padding(self):
        cfg = host.HTDemucsConfig(segment_samples=1000)
        mix = np.random.default_rng(5).standard_normal((2, 2600))
        _, offsets = host.chunk_offsets(mix.shape[-1], cfg)
        self.assertEqual(offsets, [0, 750, 1500, 2250])
        for offset in offsets:
            ours, valid, trim = host.chunk_input(mix, offset, cfg)
            chunk = TensorChunk(torch.from_numpy(mix), offset, cfg.segment_samples)
            ref = chunk.padded(cfg.segment_samples).numpy()
            np.testing.assert_array_equal(ours, ref)
            self.assertEqual(valid, chunk.length)
            np.testing.assert_array_equal(ours[:, trim: trim + valid], mix[:, offset: offset + valid])

    def test_identity_network_gives_back_the_mix(self):
        # A fake network that puts the whole mix in source 0's time branch.
        cfg = host.HTDemucsConfig(segment_samples=4096 * 3)

        def identity(mix, mag):
            freq = np.zeros((1, len(cfg.sources)) + mag.shape[1:], dtype=np.float32)
            time = np.zeros((1, len(cfg.sources)) + mix.shape[1:], dtype=np.float32)
            time[:, 0] = mix
            return freq, time

        mix = np.random.default_rng(6).standard_normal((2, 30_000)).astype(np.float32)
        stems = host.separate(mix, identity, cfg)
        self.assertLess(rel_err(stems[0], mix), 1e-6)
        self.assertLess(float(np.max(np.abs(stems[1:]))), 1e-12)


if __name__ == "__main__":
    unittest.main()
