#!/usr/bin/env python3
"""Unit tests for setup/hd/hd_materials.py (the generated roughness / metalness / AO maps) and its name rules.

Run: python -I tests/linux/test_hd_materials.py
"""
import importlib.util
import json
import re
import struct
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
VK_DETAIL = ROOT / "Code" / "ww3d2" / "rhi" / "vulkan" / "vk_detail.h"

try:
    import numpy as np
    from PIL import Image
except ImportError:         # the HD generator's own dependencies (embedded in the setup)
    np = None


def load():
    spec = importlib.util.spec_from_file_location("hd_materials", ROOT / "setup" / "hd" / "hd_materials.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["hd_materials"] = mod
    spec.loader.exec_module(mod)
    return mod


def detail_words():
    """{detail surface: [words]} of vk_detail.h Detail_Name_Class (the arrays plus the single Has / Has_Word_Start
    calls), parsed from the header so a word added there is seen here."""
    text = VK_DETAIL.read_text()
    body = text[text.index("inline int Detail_Name_Class"):]
    body = body[:body.index("\n}\n")]
    words = {}
    for name, items in re.findall(r"static const char \*const (\w+)\[\] = \{([^}]*)\}", body):
        words[name] = re.findall(r'"([^"]*)"', items)
    for word, surface in re.findall(r'Has(?:_Word_Start)?\(name, "(\w+)"\)\) return DETAIL_SURFACE_(\w+);', body):
        words.setdefault(surface.lower(), []).append(word)
    return words


# Which material categories fit a texture the detail table gives a tile of that surface.
DETAIL_TO_MATERIAL = {
    "snow": {"snow"},
    "ice": {"ice"},
    "sand": {"sand"},
    "concrete": {"concrete"},
    "dirt": {"dirt"},
    "mud": {"dirt"},
    "tiberium_field": {"dirt"},
    "rock": {"rock"},
    "grass": {"grass"},
    "wall": {"concrete", "polished", "roof", "floor"},     # walls, plaster, floors and shingle: the concrete tile
    "polished": {"polished", "wood"},              # polished floors (tiles, marble, the polished wood floor): the faint tile
}
# Words both tables know but class differently, on purpose.
DETAIL_EXCEPTIONS = {
    "road": "concrete",     # asphalt: smooth for the materials, gravel tile for the detail
}
# Words of vk_detail.h's "none" list that are no surface the materials class by itself (backdrops seen from afar).
DETAIL_NONE_FREE = {"bckdr", "djam", "cht_mount", "cc_bldg"}
# Ground-type words the materials know and the detail table does not, each a decision (no detail tile for it).
MATERIALS_ONLY = {
    "mud": "the detail table checks it on its own (Has(name, \"mud\"))",
    "earth": "no ground texture uses it in Renegade",
    "dust": "effects and props, not ground",
    "bush": "foliage: no ground tile",
    "tree": "foliage: no ground tile",
    "leaf": "foliage: no ground tile",
    "leav": "foliage: no ground tile",
    "foliage": "foliage: no ground tile",
    "plant": "foliage: no ground tile",
    "palm": "foliage: no ground tile",
    "fern": "foliage: no ground tile",
    "moss": "foliage: no ground tile",
    "pine": "foliage: no ground tile",
    "juniper": "foliage: no ground tile",
    "cactus": "foliage: no ground tile",
    "shrub": "foliage: no ground tile",
    "ivy": "foliage: no ground tile",
    "foxtail": "foliage: no ground tile",
    "stone": "walls and statues as often as ground: no tile",
    "stn": "stone walls and windows: no tile",
    "limestn": "stone walls: no tile",
    "brick": "walls: no tile",
    "brk": "walls: no tile",
    "mount": "backdrops seen from afar (cht_mount is in the detail none list)",
    "runway": "airstrips: smooth concrete, seen from a distance",
    "snowmts": "snowy backdrop mountains seen from afar",
    "grvl": "only lv8_grvl, an interior floor of level 8 (no ground tile wanted there)",
}
GROUND = {"snow", "ice", "sand", "concrete", "dirt", "rock", "grass"}


class NameRuleTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.hm = load()

    def cat(self, stem):
        return self.hm.classify_name(stem)[0]

    def test_examples_of_the_audit(self):
        for stem, cat in [
            ("v_gdi_medtnk", "painted"), ("v_nod_buggy_", "painted"), ("vdx_gdi_apc", "painted"), ("18v_tailgun", "painted"),
            ("w_rifl", "painted"), ("f_gm_rifl", "painted"),
            ("tpl_trim", "trim"), ("gdi_gold", "trim"), ("lv8_trim", "trim"),
            ("gdi_cmnt", "concrete"), ("ref_cemnt", "concrete"), ("hnd_cmnt", "concrete"),
            ("l02_ice", "ice"), ("d_bh_s_snow1", "snow"), ("cht_cornsnow", "snow"), ("l03_bchsnd", "sand"), ("snd", "sand"),
            ("v_treads", "metal"), ("18_v_treads", "metal"), ("v_nod_apc_whl", "rubber"), ("wheel3", "rubber"),
            ("smoke01", "effect"), ("expl-lg01", "effect"), ("w_muzzleflash1", "effect"), ("19_bmflare1", "effect"),
            ("v_reflect_01", "effect"), ("v_blurblade", "effect"),
            ("c_havoc", "character"), ("c_nod_en_body", "character"), ("f_hm_gdi_wrists", "character"),
            ("19_cptrscrn", "screen"), ("w_timescrn", "screen"), ("com-monitor01", "screen"),
            ("l05_stuc01", "concrete"), ("l01-shingle", "roof"), ("cht_rshingles", "roof"),
            ("grn_rck2", "rock"), ("l05_cbble01", "rock"), ("cc_lavarck", "rock"), ("l01-scree", "dirt"), ("grnd1", "dirt"),
            ("0201tarmak", "concrete"), ("stp_tarmak", "concrete"),
            ("pine_snow", "grass"), ("cactus", "grass"), ("l05_trunk", "wood"), ("0201wdbeams", "wood"),
            ("l05_bthtle01", "polished"), ("cht_terraflr", "polished"), ("l05_stnglss", "glass"), ("20watr01", "water"), ("l05_creek", "water"),
            ("shp_deck1", "metal"), ("shp_hull", "metal"), ("19_barel_fuel1", "metal"), ("dsp_metdrums", "metal"),
        ]:
            self.assertEqual(self.cat(stem), cat, stem)

    def test_floors_by_name(self):
        # tiles, marble and the named polished floors stay polished; other floors are floors (rough by their grain),
        # diamond plate floors metal, the floor-named flare an effect
        for stem in ("cht_tile", "com_tile01", "l05_bthtle01", "cht_terraflr", "l11_redflr", "l10_alienflr", "shp_sink"):
            self.assertEqual(self.cat(stem), "polished", stem)
        for stem in ("l02_wareflr", "lv8_flr", "lv8_xflr", "atr_floor", "cht_lfloor1", "gd_flor", "shp_engflr"):
            self.assertEqual(self.cat(stem), "floor", stem)
        for stem in ("hpad_floor1", "17_ramp_floor", "cht_cplateflr"):
            self.assertEqual(self.cat(stem), "metal", stem)
        self.assertEqual(self.cat("flrb0003"), "effect")

    def test_rubber_tyre_treads_are_not_metal(self):
        # buggy, APC and car tyre treads carry 'trd' like tank treads, but they are rubber
        for stem in ("v_nod_bgy_trd", "v_nod_apc_trd", "v_auto_trd"):
            self.assertEqual(self.cat(stem), "rubber", stem)
            self.assertEqual(self.hm.classify_name(stem)[2], 0.0, stem)
            self.assertEqual(self.hm.classify_name(stem)[1], (0.80, 0.95), stem)     # the tyre range

    def test_overrides_take_the_matching_or_general_rule(self):
        # an override to metal or plastic is not a tread or a tyre unless its name says so
        for stem in ("shp_beam", "cht_beamweb", "pwr_mtl_beam01", "nod_detail"):
            self.assertEqual(self.hm.classify_name(stem), ("metal", (0.25, 0.55), 0.85, "metal"), stem)
        self.assertEqual(self.hm.classify_name("dsp_plastdrum"), ("plastic", (0.45, 0.80), 0.0, None))
        # walked-on metal keeps its floor treatment
        for stem in ("walkway", "hpad_floor1", "17_ramp_floor"):
            self.assertEqual(self.hm.classify_name(stem), ("metal", (0.60, 0.85), 0.5, "metal"), stem)

    def test_logo_is_not_wood(self):
        for stem in ("ref_gdilogo", "ref_nodlogo", "v_nodlogo", "22_nodlogo"):
            self.assertNotEqual(self.cat(stem), "wood", stem)
        # 'log' at a word start still means a log.
        for stem in ("l05_log", "logs"):
            self.assertEqual(self.cat(stem), "wood", stem)

    def test_override_table(self):
        self.assertTrue(self.hm.OVERRIDES)
        for stem, cat in self.hm.OVERRIDES.items():
            self.assertEqual(stem, stem.lower())
            self.assertIn(cat, self.hm.CATEGORY_NAMES, stem)
            self.assertEqual(self.cat(stem), cat, stem)
        self.assertEqual(self.cat("shp_beam"), "metal")       # 'beam' is an effect word, this one is steel

    def test_unknown_share_of_the_recipe(self):
        recipe = json.loads((ROOT / "setup" / "hd" / "hd_recipe.json").read_text())
        stems = sorted(recipe["materials"])
        unknown = [s for s in stems if self.cat(s) == "unknown"]
        share = len(unknown) / len(stems)
        print(f"\nunknown material names: {len(unknown)} of {len(stems)} ({100 * share:.0f} %)", file=sys.stderr)
        self.assertLess(share, 0.40)

    def test_words_in_step_with_vk_detail(self):
        words = detail_words()
        self.assertIn("concrete", words)
        self.assertIn("ice", words)
        self.assertIn("polished", words)
        for surface, cats in DETAIL_TO_MATERIAL.items():
            for w in words.get(surface, []):
                got = self.cat("zz_" + w + "1")
                want = {DETAIL_EXCEPTIONS[w]} if w in DETAIL_EXCEPTIONS else cats
                self.assertIn(got, want, f"vk_detail.h {surface} word {w!r}: materials class it {got}")
        for w in words.get("none", []):
            if w in DETAIL_NONE_FREE:
                continue
            got = self.cat("zz_" + w + "1")
            self.assertNotIn(got, GROUND, f"vk_detail.h gives {w!r} no tile, the materials make it ground ({got})")
        # The other way: every ground word of the materials is either in the detail table or a listed decision.
        known = {w for ws in words.values() for w in ws}
        for cat, ws in self.hm.CATEGORY_WORDS.items():
            if cat not in GROUND:
                continue
            for w in ws:
                bare = w.lstrip("^<")
                self.assertTrue(bare in known or bare in MATERIALS_ONLY,
                                f"materials {cat} word {w!r} is not in vk_detail.h: add it there or to MATERIALS_ONLY")


def w3d_chunk(typ, body, sub=False):
    return struct.pack("<II", typ, len(body) | (0x80000000 if sub else 0)) + body


def w3d_mesh(*textures):
    """A W3D mesh chunk with a header and a TEXTURES chunk naming the textures (Code/ww3d2/w3d_file.h)."""
    texs = b"".join(w3d_chunk(0x31, w3d_chunk(0x32, t.encode("latin-1") + b"\0"), True) for t in textures)
    body = w3d_chunk(0x1F, bytes(116)) + (w3d_chunk(0x30, texs, True) if textures else b"")
    return w3d_chunk(0x00, body, True)


class NeighbourTests(unittest.TestCase):
    """Unknown and ambiguous names take the category of the other textures on their W3D meshes."""

    @classmethod
    def setUpClass(cls):
        cls.hm = load()

    def hints(self, meshes, stems=None):
        return self.hm.neighbour_hints([set(m) for m in meshes], stems)

    def test_mesh_textures_of_a_w3d_file(self):
        raw = w3d_mesh("Tex\\V_GDI_Tank.TGA", "zzq_hatch.dds") + w3d_mesh() + w3d_chunk(0x100, b"\0" * 8, True) + \
            w3d_mesh("ref_cemnt.tga")
        self.assertEqual(self.hm.mesh_textures(raw), [{"v_gdi_tank", "zzq_hatch"}, {"ref_cemnt"}])
        self.assertEqual(self.hm.mesh_textures(raw[:-3]), [{"v_gdi_tank", "zzq_hatch"}])     # cut short: no crash

    def test_unknown_takes_the_category_of_its_neighbours(self):
        self.assertEqual(self.hm.classify_name("zzq_hatch")[0], "unknown")
        h = self.hints([("zzq_hatch", "v_gdi_tank"), ("zzq_hatch", "v_gdi_tank", "v_gdi_tank_d")])
        self.assertEqual(h, {"zzq_hatch": "painted"})
        # only the wanted stems
        self.assertEqual(self.hints([("zzq_hatch", "v_gdi_tank")], stems=["v_gdi_tank"]), {})
        # alone on its meshes: nothing to go by
        self.assertEqual(self.hints([("zzq_hatch",), ("v_gdi_tank",)]), {})

    def test_unknown_names_follow_each_other(self):
        # zzq_b only shares meshes with zzq_a; zzq_a is decided first, then zzq_b by it
        h = self.hints([("zzq_a", "shp_deck1", "shp_grate"), ("zzq_a", "zzq_b")])
        self.assertEqual(h, {"zzq_a": "metal", "zzq_b": "metal"})

    def test_no_clear_majority_stays_unknown(self):
        self.assertEqual(self.hints([("zzq_a", "ref_cemnt", "gd_metl")]), {})
        h = self.hints([("zzq_a", "ref_cemnt", "stp_tarmak", "gd_metl")])       # 2 of 3 is 0.67
        self.assertEqual(h, {"zzq_a": "concrete"})

    def test_only_surfaces_spread(self):
        # a schematic among screens stays unknown: screens count against the one metal neighbour, and do not spread
        self.assertEqual(self.hints([("zzq_scem", "shp_scrn1", "shp_scrn2", "shp_scrn3", "com_pipeing")]), {})
        for other in ("glass_01", "c_stealth", "l01_face", "metal_rust", "tpl_trim", "water_01", "e_smoke1"):
            self.assertEqual(self.hints([("zzq_a", other)]), {}, other)

    def test_ui_pictures_do_not_vote(self):
        self.assertEqual(self.hm.classify_name("nod_logolock_red")[0], "wood")    # '<log': a UI picture, not a log
        self.assertEqual(self.hints([("zzq_dr", "nod_logolock_red", "nod_logolock_green", "ref_pipe")]),
                         {"zzq_dr": "metal"})

    def test_overrides_keep_their_category(self):
        self.assertEqual(self.hints([("star", "ref_cemnt"), ("hpad_floor1", "ref_cemnt", "stp_tarmak")]), {})
        self.assertEqual(self.hm.classify_name("star", "concrete")[0], "effect")

    def test_ambiguous_name_by_its_neighbours(self):
        # 'stnwall' matches concrete ('wall', first) and rock ('stn'); rock neighbours on two meshes decide for rock
        self.assertEqual(self.hm.name_categories("zz_stnwall"), ["concrete", "rock"])
        h = self.hints([("zz_stnwall", "l05_rock01"), ("zz_stnwall", "cliff_02", "stp_tarmak", "l05_rock01")])
        self.assertEqual(h, {"zz_stnwall": "rock"})
        # one vote is not enough to overturn the name, and the repeated meshes of a model count once
        self.assertEqual(self.hints([("zz_stnwall", "l05_rock01")] * 3), {})
        # only the categories the name matches: metal neighbours do not make a stone wall metal
        self.assertEqual(self.hints([("zz_stnwall", "gd_metl"), ("zz_stnwall", "atr_metal02")]), {})
        # a name whose first match is not a plain surface keeps it (rust stays rust)
        self.assertEqual(self.hints([("metal_rust", "gd_metl"), ("metal_rust", "atr_metal02")]), {})

    def test_hint_replaces_the_name_category(self):
        self.assertEqual(self.hm.classify_name("zzq_hatch", "painted")[0], "painted")
        self.assertEqual(self.hm.classify_name("zzq_hatch", "metal")[2], 0.85)
        self.assertEqual(self.hm.classify_name("zzq_hatch")[0], "unknown")
        # the category's general rule, not its first (treads are metal: their own range)
        self.assertEqual(self.hm.classify_name("zzq_hatch", "metal")[1], (0.25, 0.55))
        self.assertEqual(self.hm.classify_name("zzq_hatch", "plastic")[1], (0.45, 0.80))
        for cat in self.hm.SURFACE:
            self.assertEqual(self.hm.classify_name("zzq_hatch", cat)[0], cat)

    @unittest.skipIf(np is None, "numpy and Pillow not installed")
    def test_analyse_with_hint(self):
        a = np.full((64, 64, 4), 255, np.uint8)
        a[..., :3] = 128
        im = Image.fromarray(a, "RGBA")
        _, plain = self.hm.analyse(im, "zzq_hatch")
        _, hinted = self.hm.analyse(im, "zzq_hatch", "metal")
        self.assertEqual(plain["category"], "unknown")
        self.assertNotIn("category_from", plain)
        self.assertEqual(hinted["category"], "metal")
        self.assertEqual(hinted["category_from"], "neighbours")
        self.assertGreater(hinted["metalness"], plain["metalness"] + 0.3)


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class AnalyseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.hm = load()

    @staticmethod
    def noise(size, amp, seed=1):
        rng = np.random.default_rng(seed)
        return rng.normal(0.0, amp, (size, size))

    def picture(self, rgb, size=128, amp=4.0, seed=1):
        a = np.ones((size, size, 3)) * np.array(rgb, np.float64)
        a += self.noise(size, amp, seed)[..., None]
        rgba = np.dstack([np.clip(a, 0, 255), np.full((size, size), 255.0)]).astype(np.uint8)
        return Image.fromarray(rgba, "RGBA")

    def test_ice_is_glossy(self):
        out, stats = self.hm.analyse(self.picture((150, 185, 195), amp=10), "l02_ice")
        self.assertEqual(stats["category"], "ice")
        self.assertLessEqual(stats["roughness"], 0.35)
        self.assertLess(stats["metalness"], 0.01)

    def atlas(self, coat, parts, size=256):
        """A vehicle atlas: coat colours in vertical bands (the paint, most of the picture), plus small square parts
        [(rgb, x, y)] of 40 x 40 texels each (guns, pipes, hatches)."""
        a = np.zeros((size, size, 4), np.uint8)
        band = size // len(coat)
        for i, rgb in enumerate(coat):
            a[:, i * band:(i + 1) * band if i < len(coat) - 1 else size] = \
                np.asarray(self.picture(rgb, size, seed=10 + i))[:, i * band:(i + 1) * band if i < len(coat) - 1 else size]
        for j, (rgb, x, y) in enumerate(parts):
            a[y:y + 40, x:x + 40] = np.asarray(self.picture(rgb, size, seed=20 + j))[y:y + 40, x:x + 40]
        return Image.fromarray(a, "RGBA")

    def test_painted_metal_only_where_unpainted(self):
        # tan paint has no metal; the small grey parts of other greys do
        parts = [((120, 122, 125), 30, 30), ((95, 96, 99), 150, 60), ((140, 141, 144), 60, 170)]
        out, stats = self.hm.analyse(self.atlas([(170, 145, 85)], parts), "v_gdi_medtnk")
        self.assertEqual(stats["category"], "painted")
        metal = out[..., 1]
        self.assertLess(metal[100:140, 100:140].mean(), 0.05)
        for _, x, y in parts:
            self.assertGreater(metal[y + 8:y + 32, x + 8:x + 32].mean(), 0.4, (x, y))

    def test_grey_paint_of_a_vehicle_is_no_metal(self):
        # Nod's grey: the colours that cover most of a vehicle's atlas are its paint (here a two-tone grey camouflage),
        # however grey; only the small parts of other greys are bare metal
        parts = [((150, 151, 154), 30, 30), ((55, 56, 58), 150, 150)]
        out, stats = self.hm.analyse(self.atlas([(95, 96, 98), (120, 121, 124)], parts), "v_nod_cargo_pln")
        metal = out[..., 1]
        self.assertLess(metal[90:130, 20:110].mean(), 0.05)
        self.assertLess(metal[90:130, 150:236].mean(), 0.05)
        for _, x, y in parts:
            self.assertGreater(metal[y + 8:y + 32, x + 8:x + 32].mean(), 0.3, (x, y))
        # and the paint is matte, not glossy
        self.assertGreater(out[..., 0][90:130, 20:110].mean(), 0.5)

    def test_weapons_keep_their_gunmetal_however_much_of_it(self):
        out, stats = self.hm.analyse(self.atlas([(95, 96, 98)], []), "f_gm_rifl")
        self.assertGreater(stats["metalness"], 0.4)

    def test_paint_on_metal_has_no_metal(self):
        # a red door and a yellow ladder: paint on metal is not metal (formerly a quarter of the metal stayed)
        for rgb, stem in (((170, 30, 25), "sec_door01"), ((200, 170, 30), "ladder")):
            self.assertLess(self.hm.analyse(self.picture(rgb, amp=3), stem)[1]["metalness"], 0.02, stem)
        # bare grey metal keeps it, also with the blue tint of steel
        for rgb in ((130, 132, 135), (125, 135, 148)):
            self.assertGreater(self.hm.analyse(self.picture(rgb, amp=3), "cht_steel_1")[1]["metalness"], 0.5, rgb)

    def test_white_is_not_metal(self):
        # a white sheet with black lines (grid) is white paint or a light, not chrome
        out, stats = self.hm.analyse(self.picture((252, 252, 252), amp=1), "grid")
        self.assertEqual(stats["category"], "metal")
        self.assertLess(stats["metalness"], 0.05)

    def test_decks_and_hulls_are_worn_rough_metal(self):
        for stem in ("shp_deck5", "shp_hull", "walkway", "hpad_floor1", "17_ramp_floor"):
            cat, (lo, hi), base, mode = self.hm.classify_name(stem)
            self.assertEqual(cat, "metal", stem)
            self.assertGreaterEqual(lo, 0.5, stem)
            out, stats = self.hm.analyse(self.picture((130, 132, 135), amp=2), stem)
            self.assertGreater(stats["roughness"], 0.6, stem)
            self.assertLess(stats["metalness"], 0.5, stem)      # no metal mirror in the ray traced reflections

    def test_painted_dark_rubber_has_no_metal(self):
        # a tyre in a vehicle atlas: near-black, unsaturated rubber next to the paint is not bare metal
        size = 128
        tan = np.asarray(self.picture((170, 145, 85), size)).copy()
        rubber = np.asarray(self.picture((30, 29, 28), size, amp=8, seed=3))
        tan[:, size // 2:] = rubber[:, size // 2:]
        out, stats = self.hm.analyse(Image.fromarray(tan, "RGBA"), "v_gdi_humvee")
        self.assertEqual(stats["category"], "painted")
        metal = out[..., 1]
        inner = slice(16, size - 16)
        self.assertLess(metal[inner, size // 2 + 16:size - 16].mean(), 0.05)
        # and it is matte, not the glossy paint range
        self.assertGreater(out[..., 0][inner, size // 2 + 16:size - 16].mean(), 0.8)

    def test_rubber_region_of_an_atlas_is_matte_and_not_metal(self):
        # the humvee's tyre tread block (top left of its atlas) is mid-grey like bare metal: a listed region makes it rubber
        # (on tan paint: grey parts over the tread block, around the wheel and elsewhere)
        size = 256
        (_, x0, y0, x1, y1), (_, cx, cy, r0, r1) = self.hm.RUBBER_REGIONS["v_gdi_humvee"]
        a = np.asarray(self.picture((170, 145, 85), size)).copy()
        grey = np.asarray(self.picture((120, 122, 125), size, seed=4))
        w = int((r1 + 0.008) * size)
        for ys, xs in ((slice(0, int(y1 * size) + 2), slice(0, int(x1 * size) + 2)),
                       (slice(int(cy * size) - w, int(cy * size) + w), slice(max(0, int(cx * size) - w), int(cx * size) + w)),
                       (slice(170, 210), slice(170, 210))):
            a[ys, xs] = grey[ys, xs]
        out, _ = self.hm.analyse(Image.fromarray(a, "RGBA"), "v_gdi_humvee")
        tread = (slice(int(y0 * size) + 2, int(y1 * size) - 2), slice(int(x0 * size) + 2, int(x1 * size) - 2))
        self.assertLess(out[..., 1][tread].mean(), 0.02)
        self.assertGreater(out[..., 0][tread].mean(), 0.85)
        # the tyre ring around the wheel rim, not the rim inside it
        shoulder = out[int((cy - (r0 + r1) / 2) * size), int(cx * size)]
        self.assertLess(shoulder[1], 0.02)
        self.assertGreater(shoulder[0], 0.85)
        self.assertGreater(out[int(cy * size), int(cx * size), 1], 0.3)
        self.assertGreater(out[..., 1][178:202, 178:202].mean(), 0.4)      # grey outside it stays bare metal
        self.assertEqual(self.hm.RUBBER_REGIONS["vdx_gdi_humvee"], self.hm.RUBBER_REGIONS["v_gdi_humvee"])

    def test_dark_gunmetal_on_weapons_stays_metal(self):
        # weapons have no tyres: their dark grey gunmetal keeps the metal
        out, stats = self.hm.analyse(self.picture((40, 41, 43), amp=3), "w_rifl")
        self.assertEqual(stats["category"], "painted")
        self.assertGreater(stats["metalness"], 0.4)

    def test_brass_trim_is_metal(self):
        out, stats = self.hm.analyse(self.picture((190, 150, 60)), "tpl_trim")
        self.assertEqual(stats["category"], "trim")
        self.assertGreater(stats["metalness"], 0.5)

    def test_classified_cement_has_no_metal(self):
        out, stats = self.hm.analyse(self.picture((200, 200, 198), amp=3), "ref_cemnt")
        self.assertEqual(stats["category"], "concrete")
        self.assertEqual(stats["metalness"], 0.0)

    # Glass (alpha channel of the map outside the skin pictures, game option Materials): glass by name, and the windows
    # painted into vehicle atlases (GLASS_REGIONS), smooth and not metal.
    def test_glass_region_of_an_atlas_is_glass(self):
        size = 256
        mode, x0, y0, x1, y1 = self.hm.GLASS_REGIONS["v_gdi_transport"][0]
        a = np.asarray(self.picture((150, 135, 100), size)).copy()                 # tan paint
        window = np.asarray(self.picture((20, 45, 55), size, seed=3))               # dark teal cockpit window
        ys, xs = slice(int(y0 * size) + 1, int(y1 * size) - 1), slice(int(x0 * size) + 1, int(x1 * size) - 1)
        a[ys, xs] = window[ys, xs]
        a[200:230, 200:230] = window[200:230, 200:230]                              # a dark panel outside every region
        out, stats = self.hm.analyse(Image.fromarray(a, "RGBA"), "v_gdi_transport")
        inner = (slice(int(y0 * size) + 3, int(y1 * size) - 3), slice(int(x0 * size) + 3, int(x1 * size) - 3))
        self.assertGreater(out[..., 3][inner].mean(), 0.9)
        self.assertLess(out[..., 0][inner].mean(), 0.12)
        self.assertLess(out[..., 1][inner].max(), 0.01)
        self.assertLess(out[..., 3][205:225, 205:225].max(), 0.01)
        self.assertLess(out[..., 3][150:190, 150:190].max(), 0.01)                  # the paint
        self.assertGreater(stats["glass"], 0.0)
        self.assertLess(stats["glass"], 0.1)
        self.assertEqual(stats["skin"], 0.0)

    def test_paint_inside_a_glass_region_is_not_glass(self):
        # the frame of a window (the vehicle's paint) inside its box stays paint
        size = 256
        mode, x0, y0, x1, y1 = self.hm.GLASS_REGIONS["v_nod_truck"][0]
        out, stats = self.hm.analyse(self.picture((150, 20, 18), size), "v_nod_truck")        # red paint only
        self.assertLess(out[..., 3].max(), 0.01)
        self.assertEqual(stats["glass"], 0.0)

    def test_glass_by_name_is_glass_everywhere(self):
        out, stats = self.hm.analyse(self.picture((3, 5, 8), amp=1), "windows")
        self.assertEqual(stats["category"], "glass")
        self.assertGreater(float(out[..., 3].min()), 0.99)
        self.assertGreater(stats["glass"], 0.99)
        self.assertEqual(stats["skin"], 0.0)

    def test_other_pictures_have_no_glass(self):
        for stem in ("v_gdi_medtnk", "beach_sand", "civ1_head"):
            out, stats = self.hm.analyse(self.picture((20, 45, 55)), stem)
            self.assertEqual(stats["glass"], 0.0)
            if stem != "civ1_head":
                self.assertEqual(float(out[..., 3].max()), 0.0)

    # Skin (alpha channel of the map, game option SkinShading): skin-coloured, coherent areas of character pictures.
    def test_face_of_a_character_is_skin_and_its_uniform_is_not(self):
        size = 128
        face = np.asarray(self.picture((200, 140, 110), size)).copy()           # light skin
        cloth = np.asarray(self.picture((80, 95, 60), size, seed=2))            # olive uniform
        face[:, size // 2:] = cloth[:, size // 2:]
        out, stats = self.hm.analyse(Image.fromarray(face, "RGBA"), "c_gdi_en_head")
        skin = out[..., 3]
        inner = slice(16, size - 16)
        self.assertGreater(skin[inner, 16:size // 2 - 16].mean(), 0.9)
        self.assertLess(skin[inner, size // 2 + 16:size - 16].mean(), 0.02)
        self.assertGreater(stats["skin"], 0.35)
        self.assertLess(stats["skin"], 0.6)

    def test_dark_skin_is_skin(self):
        out, stats = self.hm.analyse(self.picture((110, 70, 50), amp=3), "c_gunner")
        self.assertGreater(stats["skin"], 0.9)

    def test_leather_camouflage_and_visor_are_not_skin(self):
        # dark brown leather (too dark), a speckled tan and brown camouflage (skin-coloured specks, no coherent area) and an
        # orange visor (too saturated)
        self.assertLess(self.hm.analyse(self.picture((45, 32, 16), amp=3), "c_havoc")[1]["skin"], 0.05)
        size = 128
        rng = np.random.default_rng(7)
        specks = rng.random((size, size)) < 0.3
        camo = np.where(specks[..., None], np.array([150, 100, 75]), np.array([85, 80, 55])).astype(np.float64)
        rgba = np.dstack([camo, np.full((size, size), 255.0)]).astype(np.uint8)
        self.assertLess(self.hm.analyse(Image.fromarray(rgba, "RGBA"), "c_gdi_mgo")[1]["skin"], 0.05)
        self.assertLess(self.hm.analyse(self.picture((240, 120, 10), amp=3), "c_gdi_rkt")[1]["skin"], 0.05)

    def test_only_character_pictures_have_skin(self):
        # a sand or wood picture of skin colour is no skin: only the character and skin names get the channel
        for stem in ("beach_sand", "l01_wood"):
            out, stats = self.hm.analyse(self.picture((200, 140, 110)), stem)
            self.assertEqual(stats["skin"], 0.0)
            self.assertEqual(float(out[..., 3].max()), 0.0)
        self.assertGreater(self.hm.analyse(self.picture((200, 140, 110)), "civ1_head")[1]["skin"], 0.9)

    # The seven classes of the surface detail plan (docs/plans/2026-12-29-surface-detail.md Task 6): (stem, category,
    # roughness range of the class, a picture of the class (rgb, noise amplitude)).
    CLASSES = [
        ("ref_cemnt", "concrete", (0.75, 0.95), ((150, 148, 142), 10)),
        ("ref_red", "paintmetal", (0.40, 0.70), ((170, 30, 25), 4)),
        ("ref_side", "paintmetal", (0.40, 0.70), ((120, 121, 124), 5)),
        ("ref_pipe", "metal", (0.25, 0.55), ((130, 132, 135), 3)),
        ("wheel3", "rubber", (0.80, 0.95), ((30, 29, 28), 6)),
        ("v_nod_apc_whl", "rubber", (0.80, 0.95), ((35, 34, 33), 6)),
        ("snd", "sand", (0.85, 1.00), ((210, 190, 140), 12)),
        ("grn_rck2", "rock", (0.70, 0.95), ((110, 105, 95), 14)),
    ]

    def test_material_classes_and_their_ranges(self):
        for stem, cat, (lo, hi), (rgb, amp) in self.CLASSES:
            name_cat, rng, _, _ = self.hm.classify_name(stem)
            self.assertEqual(name_cat, cat, stem)
            self.assertEqual(rng, (lo, hi), stem)
            _, stats = self.hm.analyse(self.picture(rgb, amp=amp), stem)
            self.assertEqual(stats["category"], cat, stem)
            self.assertGreaterEqual(stats["roughness"], lo, stem)
            self.assertLessEqual(stats["roughness"], hi, stem)
        # glass keeps its smooth range (no relief, no height term)
        self.assertEqual(self.hm.classify_name("l05_stnglss")[1], (0.05, 0.20))
        _, stats = self.hm.analyse(self.picture((90, 110, 120), amp=4), "l05_stnglss")
        self.assertEqual(stats["category"], "glass")
        self.assertLessEqual(stats["roughness"], 0.20)

    def test_classes_are_ordered(self):
        # bare metal is the glossiest, painted panels between it and concrete, rubber, sand and rock the mattest
        r = {stem: self.hm.analyse(self.picture(rgb, amp=amp), stem)[1]["roughness"]
             for stem, _, _, (rgb, amp) in self.CLASSES}
        self.assertLess(r["ref_pipe"], r["ref_red"])
        self.assertLess(r["ref_red"], r["ref_cemnt"])
        self.assertLess(r["ref_cemnt"], r["snd"])

    def test_building_paint_is_no_metal(self):
        # painted building panels: the paint (the colour that covers the picture, grey or red) has no metal, and dark
        # panel lines are not the rubber of a vehicle atlas
        for rgb, stem in (((170, 30, 25), "ref_red"), ((120, 121, 124), "ref_side")):
            out, stats = self.hm.analyse(self.picture(rgb, amp=4), stem)
            self.assertLess(stats["metalness"], 0.05, stem)
        a = np.asarray(self.picture((120, 121, 124), 128, amp=4)).copy()
        a[:, 60:64, :3] = 30
        out, _ = self.hm.analyse(Image.fromarray(a, "RGBA"), "ref_side")
        self.assertLess(out[..., 0][16:112, 61:63].mean(), 0.80)

    # Grey sheet and door panels of the buildings (the WF and AGT walls, the hazard-striped doors; gdi_trim, the WF's scratched
    # sheet between gold rails, is no brass trim despite its name): painted metal, not bare or tinted metal, so a wall does not turn into a broad metallic sheen in sun and lamp light; pipes, beams and fittings stay metal
    BUILDING_PANELS = ("gd_metl", "atr_metal", "atr_metal02", "nod_tridoor1", "nod_dr", "gdi_trim")
    BUILDING_FITTINGS = ("ref_pipe", "hnd_cable", "hnd_elev", "pwr_mtl_beam01")

    def test_building_panels_are_painted_metal(self):
        for stem in self.BUILDING_PANELS:
            self.assertEqual(self.hm.classify_name(stem)[0], "paintmetal", stem)
            # a neighbour hint (metal by the other textures of the building) does not take them back to bare metal
            self.assertEqual(self.hm.classify_name(stem, "metal")[0], "paintmetal", stem)
            out, stats = self.hm.analyse(self.picture((130, 132, 135), amp=3), stem)
            self.assertLess(stats["metalness"], 0.05, stem)
            self.assertGreaterEqual(stats["roughness"], 0.40, stem)
        for stem in self.BUILDING_FITTINGS:
            self.assertEqual(self.hm.classify_name(stem)[0], "metal", stem)
        # the Advanced Guard Tower's stained and bolted wall is concrete (as painted metal its light stains read as bare metal)
        self.assertEqual(self.hm.classify_name("gd_top2", "metal")[0], "concrete")

    def groove_picture(self, line, size=256):
        a = np.asarray(self.picture((150, 148, 142), size, amp=3)).copy()
        for x in range(32, size, 64):
            a[:, x:x + 4, :3] = line
        return Image.fromarray(a, "RGBA")

    def test_cavity_rougher(self):
        # concrete with grooves (dark lines, cavities of the generated height): rougher in the groove than without the
        # height term, by at most ROUGH_CAVITY_GAIN; the flat concrete between them about unchanged
        im = self.groove_picture(80)
        with_h, _ = self.hm.analyse(im, "ref_cemnt")
        with mock.patch.object(self.hm, "ROUGH_CAVITY_GAIN", 0.0), mock.patch.object(self.hm, "ROUGH_CREST_GAIN", 0.0):
            without, _ = self.hm.analyse(im, "ref_cemnt")
        groove = (slice(16, 240), slice(33, 35))
        flat = (slice(16, 240), slice(48, 80))
        rise = float(with_h[..., 0][groove].mean() - without[..., 0][groove].mean())
        self.assertGreater(rise, 0.03)
        self.assertLessEqual(rise, self.hm.ROUGH_CAVITY_GAIN + 1e-6)
        self.assertLess(abs(float(with_h[..., 0][flat].mean() - without[..., 0][flat].mean())), 0.03)
        self.assertGreater(with_h[..., 0][groove].mean(), with_h[..., 0][flat].mean())

    def test_worn_crests_smoother(self):
        # a raised bright line (a crest of the height) on rock is a little smoother than without the height term
        im = self.groove_picture(220)
        with_h, _ = self.hm.analyse(im, "grn_rck2")
        with mock.patch.object(self.hm, "ROUGH_CAVITY_GAIN", 0.0), mock.patch.object(self.hm, "ROUGH_CREST_GAIN", 0.0):
            without, _ = self.hm.analyse(im, "grn_rck2")
        crest = (slice(16, 240), slice(33, 35))
        fall = float(without[..., 0][crest].mean() - with_h[..., 0][crest].mean())
        self.assertGreater(fall, 0.01)
        self.assertLessEqual(fall, self.hm.ROUGH_CREST_GAIN + 1e-6)

    def test_height_made_once_gives_the_same_map(self):
        # make_hd.material makes the height field once for the roughness and the normal map
        im = self.groove_picture(80)
        hh = self.hm.hd_height
        alone, _ = self.hm.analyse(im, "ref_cemnt")
        shared, _ = self.hm.analyse(im, "ref_cemnt", None, hh.picture_height(im, "concrete"))
        self.assertTrue(np.array_equal(alone, shared))

    def test_downscaled_map_keeps_its_channels_where_alpha_is_zero(self):
        # the map's alpha is the glass or skin flag, 0 on most pictures: a downscale (maps larger than MAX_SIZE) must not
        # premultiply by it (Pillow does for RGBA), or roughness, metalness and AO all come out 0
        arr = np.zeros((512, 512, 4), np.float32)
        arr[..., 0], arr[..., 1], arr[..., 2] = 0.8, 0.3, 0.9
        arr[:256, :, 3] = 1.0
        with tempfile.TemporaryDirectory() as d:
            path = str(Path(d) / "x_mat.png")
            self.assertEqual(self.hm.write_png(arr, self.hm.MAX_SIZE, path), (256, 256))
            out = np.asarray(Image.open(path).convert("RGBA")).astype(np.int32)
        for c, v in ((0, 0.8), (1, 0.3), (2, 0.9)):
            self.assertLessEqual(int(np.abs(out[..., c] - round(v * 255)).max()), 1, c)
        self.assertEqual(int(out[:120, :, 3].min()), 255)
        self.assertEqual(int(out[136:, :, 3].max()), 0)

    def test_flat_categories_have_no_height_term(self):
        # vehicles, glass, characters: no relief (hd_height.DEPTH_CM 0), so no height term in their roughness
        im = self.groove_picture(80)
        for stem in ("v_gdi_medtnk", "l05_stnglss", "c_havoc"):
            with_h, _ = self.hm.analyse(im, stem)
            with mock.patch.object(self.hm, "ROUGH_CAVITY_GAIN", 0.0), mock.patch.object(self.hm, "ROUGH_CREST_GAIN", 0.0):
                without, _ = self.hm.analyse(im, stem)
            self.assertTrue(np.array_equal(with_h, without), stem)


class MaterialsIndexTests(unittest.TestCase):
    """materials.txt: the skin share is a sixth column, after the category (older games read the first five), the glass share
    a seventh (HD version 22)."""

    @unittest.skipIf(np is None, "numpy and Pillow not installed")
    def test_skin_column(self):
        mh = load_make_hd()
        with tempfile.TemporaryDirectory() as tmp:
            manifest = {"c_havoc": {"roughness": 0.7, "metalness": 0.0, "ao": 0.9, "category": "character", "skin": 0.1294},
                        "old_entry": {"roughness": 0.9, "metalness": 0.0, "ao": 1.0, "category": "unknown"},
                        "windows": {"roughness": 0.13, "metalness": 0.0, "ao": 0.99, "category": "glass", "skin": 0.0,
                                    "glass": 1.0}}
            mh.write_materials_index(tmp, manifest)
            lines = dict(l.split("\t", 1) for l in (Path(tmp) / "materials.txt").read_text().splitlines()[1:])
            self.assertEqual(lines["c_havoc"], "0.700\t0.000\t0.900\tcharacter\t0.129\t0.000")
            self.assertEqual(lines["old_entry"], "0.900\t0.000\t1.000\tunknown\t0.000\t0.000")
            self.assertEqual(lines["windows"], "0.130\t0.000\t0.990\tglass\t0.000\t1.000")


def load_make_hd():
    spec = importlib.util.spec_from_file_location("make_hd", ROOT / "setup" / "hd" / "make_hd.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["make_hd"] = mod
    spec.loader.exec_module(mod)
    return mod


@unittest.skipIf(np is None, "numpy and Pillow not installed")
class RemakeMaterialsTests(unittest.TestCase):
    """A set whose textures are current but whose maps are older: the update makes only the maps again."""

    @classmethod
    def setUpClass(cls):
        cls.mh = load_make_hd()

    def make_set(self, root, version=5):
        hd = Path(root) / "game" / "Data" / "HD"
        (hd / "materials").mkdir(parents=True)
        rgba = np.zeros((64, 64, 4), np.uint8)
        rgba[..., :3] = (120, 122, 125)
        rgba[..., 3] = 255
        # make_hd reads the installed .dds with Pillow, which goes by the content: a PNG stands in for it here
        Image.fromarray(rgba, "RGBA").save(hd / "v_gdi_medtnk.dds", format="PNG")
        (hd / "gdi_trim.dds").write_bytes(b"not a picture")
        recipe = {"hd": {"v_gdi_medtnk": "pack", "gdi_trim": "pack"}, "materials": {"v_gdi_medtnk": "hd", "gdi_trim": "hd"}}
        old = {s: {"roughness": 0.9, "metalness": 0.0, "ao": 1.0, "category": "unknown"} for s in recipe["materials"]}
        for s in recipe["materials"]:
            (hd / "materials" / (s + "_mat.png")).write_bytes(b"PNG old")
        (hd / "materials" / "materials.json").write_text(json.dumps(old))
        (hd / "materials" / "materials.txt").write_text("old")
        (hd / "version.txt").write_text(f"{version}\n")
        return hd, recipe

    def test_version_needs_new_maps(self):
        self.assertGreaterEqual(self.mh.VERSION, self.mh.MATERIALS_SAME_FROM)
        self.assertGreater(self.mh.MATERIALS_SAME_FROM, 5)

    def test_remake_keeps_what_it_cannot_make(self):
        with tempfile.TemporaryDirectory() as tmp:
            hd, recipe = self.make_set(tmp)
            self.assertFalse(self.mh.materials_current(str(hd), recipe))
            made, failed = self.mh.remake_materials(str(hd), recipe, self.mh.Progress(None))
            self.assertEqual((made, failed), (1, ["gdi_trim"]))
            self.assertNotEqual((hd / "materials" / "v_gdi_medtnk_mat.png").read_bytes(), b"PNG old")
            self.assertEqual((hd / "materials" / "gdi_trim_mat.png").read_bytes(), b"PNG old")
            lines = dict(l.split("\t", 1) for l in (hd / "materials" / "materials.txt").read_text().splitlines()[1:])
            self.assertTrue(lines["v_gdi_medtnk"].endswith("\tpainted\t0.000\t0.000"))
            self.assertTrue(lines["gdi_trim"].endswith("\tunknown\t0.000\t0.000"))      # the old entry, kept
            self.assertFalse((hd / "_materials").exists())

    def test_repair_of_a_set_with_current_textures_makes_the_maps_and_stamps(self):
        # A later version that changes only the maps (as version 6 did over version 5): textures current, maps old.
        with tempfile.TemporaryDirectory() as tmp, \
                mock.patch.object(self.mh, "TEXTURES_SAME_FROM", self.mh.VERSION - 1), \
                mock.patch.object(self.mh, "MATERIALS_SAME_FROM", self.mh.VERSION):
            hd, recipe = self.make_set(tmp, self.mh.VERSION - 1)
            self.assertTrue(self.mh.textures_current(str(hd), recipe))
            rc = self.mh.repair_set(str(hd), recipe, True, self.mh.Progress(None))
            self.assertEqual(rc, 0)
            self.assertNotEqual((hd / "materials" / "v_gdi_medtnk_mat.png").read_bytes(), b"PNG old")
            self.assertEqual(int((hd / "version.txt").read_text()), self.mh.VERSION)
            # A current set is left alone.
            stamp = (hd / "materials" / "v_gdi_medtnk_mat.png").stat().st_mtime_ns
            self.assertTrue(self.mh.materials_current(str(hd), recipe))
            self.assertEqual(self.mh.repair_set(str(hd), recipe, True, self.mh.Progress(None)), 0)
            self.assertEqual((hd / "materials" / "v_gdi_medtnk_mat.png").stat().st_mtime_ns, stamp)

    def test_maps_are_not_remade_over_old_textures(self):
        # Version 7 changed the textures: a version 5 or 6 set is made again in full, never given new maps over old
        # textures. The setup does not repair it (HDRepairFrom = REPAIR_FROM), and a repair run by hand without texconv
        # stops before the maps and the stamp. (MATERIALS_SAME_FROM may be newer than TEXTURES_SAME_FROM, as in version
        # 10: the remake then runs only over current textures, which this checks.)
        self.assertLessEqual(self.mh.TEXTURES_SAME_FROM, self.mh.VERSION)
        self.assertGreater(self.mh.REPAIR_FROM, 6)
        for version in (5, 6):
            with tempfile.TemporaryDirectory() as tmp, mock.patch.object(self.mh, "TEXCONV", None):
                hd, recipe = self.make_set(tmp, version)
                self.assertFalse(self.mh.textures_current(str(hd), recipe))
                self.assertEqual(self.mh.repair_set(str(hd), recipe, True, self.mh.Progress(None)), 1)
                self.assertEqual((hd / "materials" / "v_gdi_medtnk_mat.png").read_bytes(), b"PNG old")
                self.assertEqual(int((hd / "version.txt").read_text()), version)

if __name__ == "__main__":
    unittest.main()
