#!/usr/bin/env python3
"""Unit tests for setup/hd/hd_height.py (the generated height and normal maps of the HD generator, Data/HD/normals).

Synthetic pictures only; no game data, no GPU. Run: python -I tests/linux/test_hd_height.py
"""
import importlib.util
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

try:
    import numpy as np
    from PIL import Image
except ImportError:         # the HD generator's own dependencies (embedded in the setup)
    np = None


def load():
    sys.path.insert(0, str(ROOT / "setup" / "hd"))
    spec = importlib.util.spec_from_file_location("hd_height", ROOT / "setup" / "hd" / "hd_height.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["hd_height"] = mod
    spec.loader.exec_module(mod)
    return mod


def grain(size, seed=1, amp=0.06, base=0.5):
    """A tiling grey noise picture (RGB 0..1): random texels, smoothed a little with wrap-around."""
    rng = np.random.default_rng(seed)
    n = rng.random((size, size)).astype(np.float32)
    n = (n + np.roll(n, 1, 0) + np.roll(n, 1, 1) + np.roll(np.roll(n, 1, 0), 1, 1)) / 4.0
    g = base + amp * (n - n.mean()) / max(1e-6, n.std())
    return np.repeat(g[..., None], 3, -1).clip(0, 1)


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class HeightTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.h = load()

    def test_flat_is_flat(self):
        rgb = np.full((128, 128, 3), 0.45, np.float32)
        h = self.h.height_field(rgb, "concrete")
        self.assertTrue(np.allclose(h, 0.5, atol=1e-4))
        n = self.h.normal_map(h, 4.0)
        self.assertTrue(np.allclose(n * 0.5 + 0.5, (0.5, 0.5, 1.0), atol=1e-4))

    def test_dark_line_is_groove(self):
        # grey concrete with a 2 px dark vertical line: the line is lower than its neighbours, and the normals on both
        # sides point away from it (dark lines in the paint become grooves, not ridges)
        rgb = grain(512, amp=0.02, base=0.55)
        rgb[:, 255:257] = 0.25
        h = self.h.height_field(rgb, "concrete")
        line = h[:, 255:257].mean()
        sides = np.concatenate([h[:, 245:250], h[:, 262:267]], 1).mean()
        self.assertLess(line, sides - 0.05)
        n = self.h.normal_map(h, 4.0)
        # left wall of the groove faces +u (away from the line, x > 0), right wall faces -u
        self.assertGreater(n[:, 252:255, 0].mean(), 0.05)
        self.assertLess(n[:, 257:260, 0].mean(), -0.05)

    def test_albedo_step_not_a_cliff(self):
        # half dark, half bright, no texture: painted colour areas are not plateaus, their border is no cliff
        rgb = np.full((256, 256, 3), 0.2, np.float32)
        rgb[:, 128:] = 0.8
        h = self.h.height_field(rgb, "concrete")
        self.assertLess(float(np.abs(np.diff(h, axis=1)).max()), 0.1)
        self.assertLess(abs(float(h[:, 20:100].mean() - h[:, 150:230].mean())), 0.05)

    def test_tiles_seamlessly(self):
        # the textures tile: the result of a picture shifted by a quarter is the shifted result (no seam at the wrap)
        rgb = grain(256, seed=3, amp=0.1)
        rgb[40:44, :] *= 0.6                  # a few lines and a blob so every filter has something to do
        rgb[:, 200:203] *= 0.5
        rgb[100:140, 10:60] = 0.8
        h = self.h.height_field(rgb, "rock")
        hs = self.h.height_field(np.roll(rgb, (64, 64), (0, 1)), "rock")
        self.assertLess(float(np.abs(np.roll(h, (64, 64), (0, 1)) - hs).max()), 1.0 / 255)
        n = self.h.normal_map(h, 4.0)
        ns = self.h.normal_map(hs, 4.0)
        self.assertLess(float(np.abs(np.roll(n, (64, 64), (0, 1)) - ns).max()) * 0.5, 1.0 / 255)

    def test_depth_zero_categories(self):
        rgb = grain(64)
        im = Image.fromarray((rgb * 255).astype(np.uint8), "RGB").convert("RGBA")
        for cat in ("painted", "character", "glass", "screen", "effect", "water", "grass", "skin"):
            self.assertEqual(self.h.DEPTH_CM[cat], 0.0, cat)
            arr, stats = self.h.analyse(im, "x", cat)
            self.assertIsNone(arr, cat)
            self.assertEqual(stats["depth_cm"], 0.0)
        arr, stats = self.h.analyse(im, "x", "concrete")
        self.assertEqual(arr.dtype, np.uint8)
        self.assertEqual(arr.shape[2], 4)
        self.assertEqual(stats["depth_cm"], self.h.DEPTH_CM["concrete"])
        self.assertGreater(stats["relief"], 0.0)
        self.assertEqual(self.h.DEPTH_CM["unknown"], 0.4)
        self.assertEqual(self.h.DEPTH_CM["rock"], 3.0)

    def test_output_size(self):
        # at most NRM_SIZE, never more than the source, aspect kept
        for size, want in (((64, 64), (64, 64)), ((2048, 1024), (512, 256)), ((512, 512), (512, 512))):
            im = Image.new("RGBA", size, (120, 110, 100, 255))
            im.putpixel((3, 3), (10, 10, 10, 255))
            arr, _ = self.h.analyse(im, "x", "concrete")
            self.assertEqual((arr.shape[1], arr.shape[0]), want)

    def test_normal_matches_runtime_convention(self):
        # vk_resources.cpp Texture::Get_Normal_Map: n = normalize(-dh/dx * k, -dh/dy * k, 1), x along +u (column), y along
        # +v (row), stored x * 0.5 + 0.5. A ramp rising along +u faces -u: x below 0.5 once stored; rising along +v: y < 0.5.
        x = np.linspace(0, 1, 64, dtype=np.float32)
        h = np.tile(x, (64, 1))
        n = self.h.normal_map(h, 8.0)
        mid = n[32, 32] * 0.5 + 0.5
        self.assertLess(mid[0], 0.5)
        self.assertAlmostEqual(float(mid[1]), 0.5, places=3)
        self.assertGreater(mid[2], 0.5)
        self.assertTrue(np.allclose(np.linalg.norm(n, axis=-1), 1.0, atol=1e-4))
        # slope: h rises by 1 over 63 texels, depth 8 texels -> dh/du = 8/63
        s = 8.0 / 63.0
        self.assertAlmostEqual(float(n[32, 32, 0]), -s / np.sqrt(1 + s * s), places=3)
        n = self.h.normal_map(h.T.copy(), 8.0)
        self.assertLess(float(n[32, 32, 1]), 0.0)


if __name__ == "__main__":
    unittest.main()
