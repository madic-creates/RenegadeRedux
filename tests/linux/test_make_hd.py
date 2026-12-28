#!/usr/bin/env python3
"""Unit tests for setup/hd/make_hd.py: the upscaler model per texture class (hd_recipe.json lsdir / lsdir_blend) and the
compression per class (hd_recipe.json bc7: BC7 for painted textures).

Synthetic pictures only; no game data, no GPU. Run: python -I tests/linux/test_make_hd.py
"""
import importlib.util
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HD = ROOT / "setup" / "hd"

try:
    import numpy as np
    from PIL import Image
except ImportError:         # the HD generator's own dependencies (embedded in the setup)
    np = None


def load():
    sys.path.insert(0, str(HD))
    spec = importlib.util.spec_from_file_location("make_hd", HD / "make_hd.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["make_hd"] = mod
    spec.loader.exec_module(mod)
    return mod


def recipe():
    with open(HD / "hd_recipe.json", encoding="utf-8") as f:
        return json.load(f)


class RecipeClasses(unittest.TestCase):
    """The class lists are names only and name textures the upscaler makes."""

    def test_lists_are_sorted_unique_and_disjoint(self):
        r = recipe()
        for key in ("lsdir", "lsdir_blend"):
            self.assertEqual(r[key], sorted(set(r[key])), key)
        self.assertFalse(set(r["lsdir"]) & set(r["lsdir_blend"]))

    def test_every_listed_stem_is_an_upscaled_texture(self):
        r = recipe()
        for s in r["lsdir"] + r["lsdir_blend"]:
            self.assertIn(r["hd"].get(s), ("pack", "redo", "extra"), s)

    def test_painted_and_alpha_classes_keep_the_shipped_model(self):
        r = recipe()
        listed = set(r["lsdir"]) | set(r["lsdir_blend"])
        for s in listed:
            self.assertFalse(s.startswith(("v_", "vdx_", "c_", "w_", "f_", "p_", "hud_")), s)
        for s in ("cc_rdsign", "ref_gdilogo", "dsp_signs", "v_gdi_apc", "c_gdi_en_head", "bush1", "l11_kanerock"):
            self.assertNotIn(s, listed)
        for s in ("cc_grass1", "l01-rock2", "l02_ice", "l02_snow", "l05_gravel"):
            self.assertIn(s, r["lsdir"])
        for s in ("gdi_wall", "cc_conc1", "l01-brick"):
            self.assertIn(s, r["lsdir_blend"])


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class ModelChoice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def test_model_for(self):
        r = {"lsdir": ["rock"], "lsdir_blend": ["wall"]}
        self.assertEqual(self.m.model_for(r, "rock"), "lsdir")
        self.assertEqual(self.m.model_for(r, "wall"), "blend")
        self.assertEqual(self.m.model_for(r, "sign"), "x4plus")
        self.assertEqual(self.m.model_for({}, "rock"), "x4plus")

    def test_networks_per_model(self):
        self.assertEqual(self.m.MODELS["x4plus"], ("realesrgan-x4plus",))
        self.assertEqual(self.m.MODELS["lsdir"], ("4xLSDIRCompactC3",))
        self.assertEqual(self.m.MODELS["blend"], ("realesrgan-x4plus", "4xLSDIRCompactC3"))

    def test_chunks_never_mix_models(self):
        r = {"lsdir": ["b", "d"], "lsdir_blend": ["e"], "tile128": ["d"]}
        todo = [("pack", s) for s in "abcde"] + [("redo", "f")]
        chunks = self.m.plan_chunks(todo, r, {})
        got = sorted((kind, t128, model, tuple(stems)) for kind, t128, model, stems in chunks)
        self.assertEqual(got, [("pack", False, "blend", ("e",)), ("pack", False, "lsdir", ("b",)),
                               ("pack", False, "x4plus", ("a", "c")), ("pack", True, "lsdir", ("d",)),
                               ("redo", False, "x4plus", ("f",))])

    def test_chunk_size_and_cutouts_first(self):
        todo = [("pack", f"s{i:03d}") for i in range(self.m.CHUNK + 5)]
        chunks = self.m.plan_chunks(todo, {}, {"s100": "cutout"})
        self.assertEqual([len(c[3]) for c in chunks], [self.m.CHUNK, 5])
        self.assertEqual(chunks[0][3][0], "s100")

    def test_esrgan_command_names_the_network(self):
        cmd = self.m.esrgan_cmd("in", "out", "4xLSDIRCompactC3", ["-j", "1:1:1"])
        self.assertEqual(cmd[cmd.index("-n") + 1], "4xLSDIRCompactC3")
        self.assertEqual(cmd[-2:], ["-j", "1:1:1"])
        cmd = self.m.esrgan_cmd("in", "out", "realesrgan-x4plus", [])
        self.assertEqual(cmd[cmd.index("-n") + 1], "realesrgan-x4plus")

    def test_missing_models(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(len(self.m.missing_models(d)), 4)
            for n in ("realesrgan-x4plus", "4xLSDIRCompactC3"):
                for ext in (".param", ".bin"):
                    open(os.path.join(d, n + ext), "wb").close()
            self.assertEqual(self.m.missing_models(d), [])


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class BlendFinish(unittest.TestCase):
    """The blend class averages the two networks' pictures per pixel before the tone match."""

    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def run_finish(self, a, b):
        m = self.m
        src = np.full((32, 32, 4), 255, np.uint8)
        src[..., :3] = 128
        py, px = (p * m.SCALE for p in m.pads("pack", 32, 32))
        oh, ow = 32 * m.SCALE + 2 * py, 32 * m.SCALE + 2 * px
        with tempfile.TemporaryDirectory() as d:
            u1, u2 = os.path.join(d, "u1"), os.path.join(d, "u2")
            os.makedirs(u1)
            os.makedirs(u2)
            Image.fromarray(a(oh, ow)).save(os.path.join(u1, "t.png"))
            if b:
                Image.fromarray(b(oh, ow)).save(os.path.join(u2, "t.png"))
            img = m.finish("pack", "t", src, u1, None, u2)
            return None if img is None else np.asarray(img)[..., :3].astype(np.int32)

    def test_average_of_both_networks(self):
        # a checker of +-40 in one picture and flat grey in the other: the blend keeps half the contrast
        def checker(h, w):
            y, x = np.mgrid[0:h, 0:w]
            return np.dstack([np.where((x + y) % 2, 168, 88).astype(np.uint8)] * 3)
        flat = lambda h, w: np.full((h, w, 3), 128, np.uint8)
        out = self.run_finish(checker, flat)
        self.assertLessEqual(abs(int(out.max()) - 148), 2)
        self.assertLessEqual(abs(int(out.min()) - 108), 2)
        self.assertLessEqual(abs(out.mean() - 128), 1)

    def test_missing_second_picture_fails_the_texture(self):
        flat = lambda h, w: np.full((h, w, 3), 128, np.uint8)
        self.assertIsNone(self.run_finish(flat, None))


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class RecipeBc7(unittest.TestCase):
    """bc7: the opaque vehicle, character, weapon and logo textures, by the material name rules (hd_materials.py)."""

    @classmethod
    def setUpClass(cls):
        sys.path.insert(0, str(HD))
        import hd_materials
        cls.classify = staticmethod(hd_materials.classify_name)

    def wanted(self, r):
        return sorted(s for s, kind in r["hd"].items() if kind in ("pack", "redo", "extra")
                      and (self.classify(s)[0] in ("painted", "character") or "logo" in s))

    def test_list_is_sorted_and_unique(self):
        r = recipe()
        self.assertEqual(r["bc7"], sorted(set(r["bc7"])))

    def test_list_is_the_painted_classes(self):
        r = recipe()
        self.assertEqual(r["bc7"], self.wanted(r))
        for s in ("v_gdi_apc", "v_nodtank", "c_gdi_en_head", "ref_gdilogo", "ref_nodlogo"):
            self.assertIn(s, r["bc7"])
        for s in ("cc_grass1", "l01-rock2", "gdi_wall", "cc_rdsign", "bush1"):
            self.assertNotIn(s, r["bc7"])
        self.assertFalse(set(r["bc7"]) & (set(r["lsdir"]) | set(r["lsdir_blend"])))


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class CompressionChoice(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def test_format_per_texture(self):
        r = {"bc7": ["v_tank"]}
        self.assertEqual(self.m.compress_format(r, "v_tank", 0), "BC7_UNORM")
        self.assertEqual(self.m.compress_format(r, "grass", 0), "BC1_UNORM")
        self.assertEqual(self.m.compress_format({}, "v_tank", 0), "BC1_UNORM")
        # textures with an alpha channel (levels made by hd_mips) stay BC3, also in the bc7 class
        self.assertEqual(self.m.compress_format(r, "v_tank", 9), "BC3_UNORM")

    def test_texconv_command(self):
        m, calls = self.m, []

        class Done:
            returncode = 0
            stderr = b""
        old = m.run
        m.run = lambda cmd, **kw: calls.append(cmd) or Done()
        try:
            m.texconv(["a.png"], "out", 0, "BC7_UNORM")
            m.texconv(["b.png"], "out", 0)
        finally:
            m.run = old
        bc7, bc1 = calls
        self.assertEqual(bc7[bc7.index("-f") + 1], "BC7_UNORM")
        self.assertIn("-dx10", bc7)             # BC7 has no DX9 FourCC
        self.assertNotIn("-dx9", bc7)
        self.assertEqual(bc1[bc1.index("-f") + 1], "BC1_UNORM")
        self.assertIn("-dx9", bc1)
        self.assertEqual(bc7[-2:], ["--", "a.png"])

    def test_version_9_remakes_older_textures(self):
        # version 10 changed only the material maps: version 9 textures stay current; version 11 added only the
        # character meshes; version 12 added the skin channel to the maps: they are made again, the textures stay
        # version 13 added only the bevelled buildings to the meshes
        self.assertEqual(self.m.VERSION, 13)
        self.assertEqual(self.m.TEXTURES_SAME_FROM, 9)
        self.assertEqual(self.m.MATERIALS_SAME_FROM, 12)
        self.assertEqual(self.m.REPAIR_FROM, 9)


if __name__ == "__main__":
    unittest.main()
