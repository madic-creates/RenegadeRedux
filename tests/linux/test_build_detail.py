#!/usr/bin/env python3
"""Unit tests for setup/hd/build_detail.py (the close-range detail tiles, generated on the player's PC).

Run: python -I tests/linux/test_build_detail.py
"""
import importlib.util
import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

try:
    import numpy as np
    from PIL import Image
except ImportError:         # the HD generator's own dependencies (embedded in the setup)
    np = None


def load():
    spec = importlib.util.spec_from_file_location("build_detail", ROOT / "setup" / "hd" / "build_detail.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["build_detail"] = mod
    spec.loader.exec_module(mod)
    return mod


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class BuildDetailTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.bd = load()
        cls.tmp = tempfile.TemporaryDirectory()
        cls.out = Path(cls.tmp.name) / "detail"
        cls.written = cls.bd.build(str(cls.out), size=64)
        cls.images = {name: np.asarray(Image.open(cls.out / (name + ".png"))).astype(np.float64) for name in cls.bd.TILES}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_seven_tiles_in_engine_order(self):
        # vk_detail.h Detail_Tile_Name: the engine loads them by these names, in this order.
        self.assertEqual(self.bd.TILES, ("gravel", "rock", "sand", "snow", "ice", "concrete", "polished"))
        self.assertEqual(sorted(os.listdir(self.out)), sorted(n + ".png" for n in self.bd.TILES))
        self.assertEqual(len(self.written), 7)

    def test_polished_is_fainter_than_concrete_and_has_no_pores(self):
        # Polished floors (tiles, marble, terrazzo) get a fainter tile than the concrete grain, without its dark pores, at the
        # size the player's PC makes. Still some contrast, or the tile would change nothing.
        polished = self.bd.make("polished", self.bd.SIZE).astype(np.float64).mean(axis=2) / 255.0
        concrete = self.bd.make("concrete", self.bd.SIZE).astype(np.float64).mean(axis=2) / 255.0
        self.assertLess(polished.std(), 0.75 * concrete.std())
        self.assertGreater(polished.std(), 0.03)
        self.assertGreater(np.percentile(polished, 0.1), np.percentile(concrete, 0.1) + 0.05, "no dark pores")

    def test_size_and_format(self):
        for name in self.bd.TILES:
            with Image.open(self.out / (name + ".png")) as im:
                self.assertEqual(im.size, (64, 64), name)
                self.assertEqual(im.mode, "RGB", name)      # vk_png.h decodes 8-bit RGB / RGBA

    def test_seamless(self):
        # The step across the wrap (last column to first, last row to first) is no larger than the steps between
        # neighbouring columns or rows inside the tile: it repeats without a visible seam. A seam would stand out
        # far above all of them.
        for name, a in self.images.items():
            inner_x = np.abs(np.diff(a, axis=1)).mean(axis=(0, 2))      # one value per column step
            inner_y = np.abs(np.diff(a, axis=0)).mean(axis=(1, 2))
            wrap_x = np.abs(a[:, 0] - a[:, -1]).mean()
            wrap_y = np.abs(a[0, :] - a[-1, :]).mean()
            self.assertLessEqual(wrap_x, inner_x.max() + 1.0, name)
            self.assertLessEqual(wrap_y, inner_y.max() + 1.0, name)

    def test_seam_detected(self):
        # The check above does catch a picture that does not wrap: rock detail on a ramp across the tile.
        a = self.images["rock"] * 0.3 + np.linspace(0.0, 170.0, 64)[None, :, None]
        inner_x = np.abs(np.diff(a, axis=1)).mean(axis=(0, 2))
        wrap_x = np.abs(a[:, 0] - a[:, -1]).mean()
        self.assertGreater(wrap_x, inner_x.max() + 1.0)

    def test_neutral_mean_with_detail(self):
        # The shader multiplies by 2 x tile: an average near 0.5 keeps the picture's brightness, while the tile still holds
        # visible detail (contrast).
        for name, a in self.images.items():
            luma = a.mean(axis=2) / 255.0
            self.assertAlmostEqual(luma.mean(), 0.5, delta=0.04, msg=name)
            self.assertGreater(luma.std(), 0.03, name)

    def test_no_dominant_stripe(self):
        # A tile repeats every 2 m on the ground (and again finer and turned): a single strong frequency, such as straight
        # parallel ripples, reads as a regular grid on the beach. No one frequency (with its mirror) may carry more than
        # a third of a tile's contrast, at the size the player's PC makes.
        for name in self.bd.TILES:
            a = self.bd.make(name, self.bd.SIZE).astype(np.float64).mean(axis=2)
            power = np.abs(np.fft.fft2(a - a.mean())) ** 2
            power[0, 0] = 0.0
            self.assertLess(2.0 * power.max() / power.sum(), 0.33, name)

    def test_snow_and_ice_lean_blue_and_snow_sparkles(self):
        for name in ("snow", "ice"):
            a = self.images[name]
            self.assertGreater(a[..., 2].mean(), a[..., 0].mean() + 1.0, name)
        snow = self.images["snow"].mean(axis=2) / 255.0
        self.assertGreater((snow > 0.75).mean(), 0.0005, "sparkle: a few bright texels")
        self.assertLess((snow > 0.75).mean(), 0.05, "sparkle stays sparse")

    def test_deterministic(self):
        with tempfile.TemporaryDirectory() as t:
            self.bd.build(t, size=64)
            for name in self.bd.TILES:
                again = np.asarray(Image.open(Path(t) / (name + ".png"))).astype(np.float64)
                self.assertTrue(np.array_equal(again, self.images[name]), name)

    def test_up_to_date_skips(self):
        # A second run with the same version leaves the files alone.
        self.assertTrue(self.bd.is_current(str(self.out), size=64))
        self.assertFalse(self.bd.is_current(str(self.out), size=128))


if __name__ == "__main__":
    unittest.main()
