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
from unittest import mock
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

    def test_esrgan_command_names_the_output_format(self):
        cmd = self.m.esrgan_cmd("in", "out", "4xLSDIRCompactC3", [])
        self.assertEqual(cmd[cmd.index("-f") + 1], "png")
        cmd = self.m.esrgan_cmd("in", "out", "4xLSDIRCompactC3", [], "jpg")
        self.assertEqual(cmd[cmd.index("-f") + 1], "jpg")

    def test_esrgan_command_names_the_network(self):
        cmd = self.m.esrgan_cmd("in", "out", "4xLSDIRCompactC3", ["-j", "1:1:1"])
        self.assertEqual(cmd[cmd.index("-n") + 1], "4xLSDIRCompactC3")
        self.assertEqual(cmd[-2:], ["-j", "1:1:1"])
        cmd = self.m.esrgan_cmd("in", "out", "realesrgan-x4plus", [])
        self.assertEqual(cmd[cmd.index("-n") + 1], "realesrgan-x4plus")

    def test_missing_models(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(len(self.m.missing_models(d)), 6)
            for n in ("realesrgan-x4plus", "4xLSDIRCompactC3", "realesrgan-x4plus-anime"):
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
        # version 14 added only the HUD pictures (Data/HD/hud, make_hud): textures and maps of version 13 stay current
        # version 15 changed only the material maps (paint, tints and floors): they are made again, the textures stay
        # version 16 changed only the meshes (campaign buildings): textures and maps of version 15 stay current
        # version 17 changed only the meshes (terrain files as overlays): textures and maps of version 15 stay current
        # version 18 changed only the meshes (hole fills of the bevel take one mapping): textures and maps of 15 stay current
        # version 19 changed only the material maps (unknown names by neighbouring usage): they are made again
        # version 20 changed only the meshes (a vertex per mapping at moved bevel corners): textures and maps stay current
        # version 21 changed only the material maps (overrides take the matching or general rule): they are made again
        # version 22 changed only the material maps (the glass flag in the alpha, a glass column): they are made again
        # version 23 added the height and normal maps (Data/HD/normals, hd_height.py), made with the material maps: they
        # are made again by the CPU-only remake, the textures stay
        # version 24 changed only the meshes (kinked bevel corners, footprints kept at bottom rims): textures and maps stay current
        # version 25 changed only the material maps and normals (roughness per material class, cavities rougher): they are
        # made again by the CPU-only remake, the textures stay
        # version 26 changed only the material maps (the grey sheet and door panels of the buildings painted metal, not
        # bare metal): they are made again by the CPU-only remake, the textures stay
        # version 27 changed only the normals and roughness of concrete, snow and ice: they
        # are made again by the CPU-only remake, the textures stay
        self.assertEqual(self.m.VERSION, 27)
        self.assertEqual(self.m.TEXTURES_SAME_FROM, 9)
        self.assertEqual(self.m.MATERIALS_SAME_FROM, 27)
        self.assertEqual(self.m.REPAIR_FROM, 9)


def write_mix(path, entries):
    """A MIX1 archive (Code/wwlib/mixfile.cpp) of {name: bytes}."""
    import struct
    names = list(entries)
    data, table, off = b"", b"", 12
    for n in names:
        table += struct.pack("<III", 0, off + len(data), len(entries[n]))
        data += entries[n]
    hoff = off + len(data)
    noff = hoff + 4 + len(table)
    nt = b"".join(bytes([len(n) + 1]) + n.encode("latin-1") + b"\0" for n in names)
    Path(path).write_bytes(struct.pack("<4sII", b"MIX1", hoff, noff) + data + struct.pack("<I", len(names)) + table +
                           struct.pack("<I", len(names)) + nt)


def w3d_mesh(*textures):
    import struct

    def ch(t, b):
        return struct.pack("<II", t, len(b) | 0x80000000) + b
    texs = b"".join(ch(0x31, ch(0x32, t.encode() + b"\0")) for t in textures)
    return ch(0x00, ch(0x1F, bytes(116)) + ch(0x30, texs))


class MaterialHints(unittest.TestCase):
    """material_hints: the meshes of every .w3d in the game's archives give the unknown names a category."""

    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def test_hints_from_the_archives(self):
        with tempfile.TemporaryDirectory() as tmp:
            write_mix(os.path.join(tmp, "always.dat"), {"v_gdi_tank.w3d": w3d_mesh("v_gdi_tank.tga", "zzq_hatch.tga"),
                                                       "v_gdi_tank.tga": b"not a mesh"})
            write_mix(os.path.join(tmp, "C&C_Field.mix"), {"field.w3d": w3d_mesh("ref_cemnt.tga", "stp_tarmak.tga",
                                                                                 "zzq_side.tga")})
            Path(tmp, "broken.mix").write_bytes(b"XXXX")
            h = self.m.material_hints(tmp, {"zzq_hatch", "zzq_side", "v_gdi_tank"})
        self.assertEqual(h, {"zzq_hatch": "painted", "zzq_side": "concrete"})

    def test_no_archives_no_hints(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(self.m.material_hints(tmp, {"zzq_hatch"}), {})
            self.assertEqual(self.m.material_hints(os.path.join(tmp, "missing"), {"zzq_hatch"}), {})


class RecipeHud(unittest.TestCase):
    """hud: the 2D pictures of the HUD and the purchase screen (game option HD HUD), names only."""

    def test_hud_list(self):
        r = recipe()
        hud = r["hud"]
        self.assertEqual(hud, sorted(set(hud)))
        for s in ("hud_main", "hud_chatpbox", "hud_radar", "hud_health", "hud_autoguns", "hud_chainguns", "hud_armor1",
                  "hud_keycard_red", "hud_obje_arrow", "hud_star", "hud_target brackets", "hd_reticle", "hd_reticle_hit",
                  "hud_cnc_g_apc", "hud_driverseat"):
            self.assertIn(s, hud)
        for s in hud:
            self.assertTrue(s.startswith(("hud_", "hd_reticle")), s)
            self.assertEqual(s, s.lower())
            # not also a world texture: the game looks in Data/HD first, so a stem in both would never reach hud/
            self.assertNotIn(s, r["hd"])
            self.assertNotIn(s, r["materials"])


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class HudPictures(unittest.TestCase):
    """make_hud: edge padding (UI art does not tile), alpha upscaled by the same network, exactly 4x the original."""

    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def test_model_and_folder(self):
        self.assertEqual(self.m.UI_NET, "realesrgan-x4plus-anime")
        self.assertIn("realesrgan-x4plus-anime.bin", self.m.missing_models("/nonexistent"))
        self.assertEqual(self.m.hud_path("/x/HD", "hud_main"), os.path.join("/x/HD", "hud", "hud_main.dds"))

    def test_prepare_pads_with_the_edge_not_the_opposite_side(self):
        m = self.m
        src = np.zeros((16, 16, 4), np.uint8)
        src[:, :8, :3] = 255            # left half white, right half black
        src[..., 3] = 255
        src[4:12, 4:12, 3] = 100        # a translucent middle
        with tempfile.TemporaryDirectory() as d:
            m.hud_prepare("t", src, d)
            rgb = np.asarray(Image.open(os.path.join(d, "t.png")))
            al = np.asarray(Image.open(os.path.join(d, "t_alpha.png")))
        p = m.hud_pad(16, 16)
        self.assertGreaterEqual(rgb.shape[0], m.MIN_IN)
        self.assertEqual(rgb.shape[:2], (16 + 2 * p, 16 + 2 * p))
        self.assertEqual(int(rgb[p, 0, 0]), 255)            # left pad = left edge (white); wrap would give black
        self.assertEqual(int(rgb[p, -1, 0]), 0)
        self.assertEqual(al.shape[:2], rgb.shape[:2])
        self.assertEqual(int(al[p + 8, p + 8, 0]), 100)     # alpha as a grey picture

    def run_finish(self, rgb_up, alpha_up, src):
        m = self.m
        with tempfile.TemporaryDirectory() as d:
            Image.fromarray(rgb_up).save(os.path.join(d, "t.png"))
            if alpha_up is not None:
                Image.fromarray(alpha_up).save(os.path.join(d, "t_alpha.png"))
            img = m.hud_finish("t", src, d)
            return None if img is None else np.asarray(img)

    def test_finish_crops_keeps_tone_and_takes_the_network_alpha(self):
        m = self.m
        src = np.zeros((16, 16, 4), np.uint8)
        src[..., :3] = 90
        src[..., 3] = 255
        src[:, 8:, 3] = 0
        p = m.hud_pad(16, 16) * m.SCALE
        n = 16 * m.SCALE + 2 * p
        up = np.full((n, n, 3), 110, np.uint8)              # the network brightened it: the tone match takes it back
        a = np.zeros((n, n, 3), np.uint8)
        a[:, :p + 32] = 255                                 # sharp edge exactly at the middle (4 x 8 = 32)
        out = self.run_finish(up, a, src)
        self.assertEqual(out.shape, (64, 64, 4))
        self.assertLessEqual(abs(float(out[..., :3].mean()) - 90), 2)
        self.assertEqual(int(out[10, 31, 3]), 255)
        self.assertEqual(int(out[10, 32, 3]), 0)            # no bicubic blur across the edge

    def test_opaque_stays_opaque_and_missing_upscale_fails(self):
        m = self.m
        src = np.full((8, 8, 4), 200, np.uint8)
        src[..., 3] = 255
        p = m.hud_pad(8, 8) * m.SCALE
        n = 8 * m.SCALE + 2 * p
        out = self.run_finish(np.full((n, n, 3), 200, np.uint8), np.zeros((n, n, 3), np.uint8), src)
        self.assertEqual(out.shape, (32, 32, 4))
        self.assertEqual(int(out[..., 3].min()), 255)       # the alpha picture is not even read for opaque art
        self.assertIsNone(self.run_finish(np.full((n, n, 3), 200, np.uint8), None, np.dstack([src[..., :3], src[..., 3] // 2])))

    def test_done_and_complete_need_the_hud_pictures(self):
        m = self.m
        r = {"hd": {"a": "pack"}, "materials": {}, "hud": ["hud_x"]}
        with tempfile.TemporaryDirectory() as d:
            self.assertFalse(m.hud_done(d, r))
            os.makedirs(os.path.join(d, "hud"))
            open(os.path.join(d, "hud", "hud_x.dds"), "wb").close()
            self.assertTrue(m.hud_done(d, r))
            self.assertTrue(m.hud_done(d, {"hd": {}, "materials": {}}))     # an older recipe without the list


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class NormalMaps(unittest.TestCase):
    """Data/HD/normals: height and normal maps (hd_height.py) made with the material maps, also by the CPU-only remake."""

    @classmethod
    def setUpClass(cls):
        cls.m = load()

    @staticmethod
    def concrete(size=64, seed=2):
        rng = np.random.default_rng(seed)
        a = np.full((size, size, 4), 255, np.uint8)
        a[..., :3] = (120 + rng.integers(-20, 20, (size, size, 1))).astype(np.uint8)
        a[:, size // 2, :3] = 40
        return Image.fromarray(a, "RGBA")

    def test_normals_written_atomically(self):
        m = self.m
        with tempfile.TemporaryDirectory() as d:
            nrm, stat = os.path.join(d, "normals"), os.path.join(d, "mat_nrm")
            with mock.patch.object(m.os, "replace", wraps=os.replace) as rep:
                m.normal(self.concrete(), "cc_conc1", nrm, stat, "concrete")
                m.write_normals_index(nrm, m.collect_stats(stat))
            targets = [os.path.basename(c.args[1]) for c in rep.call_args_list]
            self.assertIn("cc_conc1_nrm.png", targets)
            self.assertIn("normals.txt", targets)
            for c in rep.call_args_list:
                self.assertIn(".tmp", os.path.basename(c.args[0]))
            self.assertEqual(sorted(os.listdir(nrm)), ["cc_conc1_nrm.png", "normals.txt"])
            im = Image.open(os.path.join(nrm, "cc_conc1_nrm.png"))
            self.assertEqual((im.mode, im.size), ("RGBA", (64, 64)))
            lines = (Path(nrm) / "normals.txt").read_text().splitlines()
            self.assertTrue(lines[0].startswith("#"))
            stem, depth, relief = lines[1].split("\t")
            self.assertEqual((stem, depth), ("cc_conc1", "0.800"))
            self.assertGreater(float(relief), 0.0)

    def test_flat_category_has_no_map_and_no_line(self):
        m = self.m
        with tempfile.TemporaryDirectory() as d:
            nrm, stat = os.path.join(d, "normals"), os.path.join(d, "mat_nrm")
            os.makedirs(nrm)
            Path(nrm, "v_tank_nrm.png").write_bytes(b"stale")         # a map of an older category goes away
            m.normal(self.concrete(), "v_tank", nrm, stat, "painted")
            m.write_normals_index(nrm, m.collect_stats(stat))
            self.assertEqual(os.listdir(nrm), ["normals.txt"])
            self.assertEqual(len((Path(nrm) / "normals.txt").read_text().splitlines()), 1)

    def test_missing_normals_fallback(self):
        # the normal step failing for one texture costs only its normal map: both material maps and their stats are made
        m = self.m
        real = m.hd_height.analyse

        def flaky(im, stem, cat, hf=None):
            if stem == "cc_conc2":
                raise ValueError("broken")
            return real(im, stem, cat, hf)
        with tempfile.TemporaryDirectory() as d:
            mat, stat = os.path.join(d, "materials"), os.path.join(d, "mat")
            os.makedirs(mat)
            os.makedirs(stat)
            with mock.patch.object(m.hd_height, "analyse", side_effect=flaky):
                for s in ("cc_conc1", "cc_conc2"):
                    m.material(self.concrete(), s, mat, stat, "original", "test")
            self.assertEqual(sorted(m.collect_stats(stat)), ["cc_conc1", "cc_conc2"])
            nrm = os.path.join(d, "normals")
            m.write_normals_index(nrm, m.collect_stats(stat + "_nrm"))
            lines = (Path(nrm) / "normals.txt").read_text().splitlines()[1:]
            self.assertEqual([l.split("\t")[0] for l in lines], ["cc_conc1"])
            self.assertFalse(os.path.exists(os.path.join(nrm, "cc_conc2_nrm.png")))

    def test_height_made_once_and_its_failure_costs_only_the_maps_term(self):
        # make_hd.material makes the height field once for the roughness and the normal map; a failing one leaves the
        # material map (without the height term) and costs the normal map only
        m = self.m
        real = m.hd_height.picture_height
        calls = []

        def counted(im, cat):
            calls.append(cat)
            return real(im, cat)
        with tempfile.TemporaryDirectory() as d:
            mat, stat = os.path.join(d, "materials"), os.path.join(d, "mat")
            os.makedirs(mat)
            os.makedirs(stat)
            with mock.patch.object(m.hd_height, "picture_height", side_effect=counted):
                m.material(self.concrete(), "cc_conc1", mat, stat, "original", "test")
            self.assertEqual(calls, ["concrete"])
            with mock.patch.object(m.hd_height, "picture_height", side_effect=ValueError("broken")):
                m.material(self.concrete(), "cc_conc2", mat, stat, "original", "test")
            self.assertEqual(sorted(m.collect_stats(stat)), ["cc_conc1", "cc_conc2"])
            self.assertTrue(os.path.exists(os.path.join(mat, "cc_conc2_mat.png")))
            self.assertFalse(os.path.exists(os.path.join(d, "normals", "cc_conc2_nrm.png")))

    def make_set(self, root, version):
        hd = Path(root) / "game" / "Data" / "HD"
        (hd / "materials").mkdir(parents=True)
        # make_hd reads the installed .dds with Pillow, which goes by the content: a PNG stands in for it here
        self.concrete().save(hd / "cc_conc1.dds", format="PNG")
        recipe = {"hd": {"cc_conc1": "pack"}, "materials": {"cc_conc1": "hd"}}
        (hd / "materials" / "cc_conc1_mat.png").write_bytes(b"PNG old")
        (hd / "materials" / "materials.json").write_text(json.dumps(
            {"cc_conc1": {"roughness": 0.9, "metalness": 0.0, "ao": 1.0, "category": "concrete"}}))
        (hd / "materials" / "materials.txt").write_text("old")
        (hd / "version.txt").write_text(f"{version}\n")
        return hd, recipe

    def test_remake_adds_normals(self):
        # a set from before the normal maps (older than MATERIALS_SAME_FROM) with current textures gets normals/ from the
        # CPU-only remake, never the upscaler
        m = self.m
        with tempfile.TemporaryDirectory() as tmp, \
                mock.patch.object(m, "esrgan", side_effect=AssertionError("upscaler called")), \
                mock.patch.object(m, "TEXCONV", None):
            hd, recipe = self.make_set(tmp, m.MATERIALS_SAME_FROM - 1)
            self.assertTrue(m.textures_current(str(hd), recipe))
            self.assertFalse(m.materials_current(str(hd), recipe))
            self.assertEqual(m.repair_set(str(hd), recipe, True, m.Progress(None)), 0)
            self.assertTrue((hd / "normals" / "cc_conc1_nrm.png").exists())
            lines = (hd / "normals" / "normals.txt").read_text().splitlines()[1:]
            self.assertEqual([l.split("\t")[0] for l in lines], ["cc_conc1"])
            self.assertEqual(int((hd / "version.txt").read_text()), m.VERSION)
            self.assertFalse((hd / "_materials").exists())

    def test_is_complete_needs_normals(self):
        m = self.m
        with tempfile.TemporaryDirectory() as d:
            recipe = {"hd": {"a": "pack"}, "materials": {"a": "hd"}}
            for f in ["a.dds", "materials/a_mat.png", "materials/materials.txt", "materials/materials.json"] + \
                    [f"detail/{n}.png" for n in m.build_detail.TILES]:
                os.makedirs(os.path.dirname(os.path.join(d, f)), exist_ok=True)
                open(os.path.join(d, f), "wb").close()
            self.assertFalse(m.is_complete(d, recipe))
            self.assertTrue(m.is_complete(d, recipe, normals=False))
            os.makedirs(os.path.join(d, "normals"))
            open(os.path.join(d, "normals", "normals.txt"), "w").close()
            self.assertTrue(m.is_complete(d, recipe))


if __name__ == "__main__":
    unittest.main()
