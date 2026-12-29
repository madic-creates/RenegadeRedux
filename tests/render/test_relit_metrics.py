#!/usr/bin/env python3
"""Unit tests for tests/render/relit_metrics.py. Run: python -I tests/render/test_relit_metrics.py"""
import importlib.util
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("relit_metrics", HERE / "relit_metrics.py")
relit_metrics = importlib.util.module_from_spec(spec)
spec.loader.exec_module(relit_metrics)


def write_tga(path: Path, width: int, height: int, rgb: bytes):
    header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, width, height, 24, 0x20)
    bgr = bytearray()
    for i in range(0, len(rgb), 3):
        bgr += bytes((rgb[i + 2], rgb[i + 1], rgb[i]))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + bytes(bgr))


def image(width, height, fill, boxes):
    """RGB bytes: background fill, then each (x, y, w, h, rgb) box painted over it."""
    px = [list(fill) for _ in range(width * height)]
    for x0, y0, w, h, rgb in boxes:
        for y in range(y0, y0 + h):
            for x in range(x0, x0 + w):
                px[y * width + x] = list(rgb)
    return bytes(c for p in px for c in p)


# An 8x4 frame: left half a dark band (20), right half the wall beside it (100); a unit (bright) in the bottom row.
REGIONS = {
    "views": {
        "v_band": {"regions": [
            {"name": "band", "kind": "band", "rect": "4x2+0+0"},
            {"name": "wall", "kind": "band_ref", "rect": "4x2+4+0"},
            {"name": "unit", "kind": "unit", "rect": "2x2+0+2"},
            {"name": "around", "kind": "unit_surround", "rect": "2x2+2+2"},
        ]},
        "v_shade": {"regions": [
            {"name": "shade_l", "kind": "shade", "rect": "2x2+0+0", "group": "l"},
            {"name": "sun", "kind": "sun", "rect": "2x2+4+0", "group": "l"},
            {"name": "shade_r", "kind": "shade", "rect": "2x2+2+0", "group": "r"},
            {"name": "sun_r", "kind": "sun", "rect": "2x2+4+0", "group": "r"},
        ]},
        "v_missing": {"regions": [{"name": "wall", "kind": "wall", "rect": "1x1+0+0"}]},
    }
}


def band_frame(band, wall, unit, around):
    return image(8, 4, (wall, wall, wall), [
        (0, 0, 4, 2, (band, band, band)),
        (0, 2, 2, 2, (unit, unit, unit)),
        (2, 2, 2, 2, (around, around, around)),
        (4, 2, 4, 2, (wall, wall, wall)),
    ])


class RelitMetricsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.regions = self.root / "regions.json"
        self.regions.write_text(json.dumps(REGIONS))
        self.set_a = self.root / "a"
        self.set_b = self.root / "b"
        write_tga(self.set_a / "entry1" / "v_band.tga", 8, 4, band_frame(20, 100, 200, 50))
        write_tga(self.set_b / "entry1" / "v_band.tga", 8, 4, band_frame(90, 100, 200, 100))
        shade = image(8, 4, (200, 200, 200), [(0, 0, 2, 2, (50, 50, 50)), (2, 0, 2, 2, (100, 100, 100))])
        write_tga(self.set_a / "entry2" / "v_shade.tga", 8, 4, shade)

    def tearDown(self):
        self.tmp.cleanup()

    def test_rect_parse(self):
        self.assertEqual(relit_metrics.parse_rect("1100x140+400+1220"), (400, 1220, 1100, 140))
        with self.assertRaises(ValueError):
            relit_metrics.parse_rect("10x10")

    def test_region_means_and_ratios(self):
        rows = relit_metrics.measure_set(self.set_a, relit_metrics.load_regions(self.regions))
        band = rows["v_band"]
        self.assertEqual(band["status"], "ok")
        self.assertAlmostEqual(band["regions"]["band"], 20.0)
        self.assertAlmostEqual(band["regions"]["wall"], 100.0)
        self.assertAlmostEqual(band["ratios"]["band/band_ref"], 0.2)
        # unit contrast = |unit - surround| / surround (luma)
        self.assertAlmostEqual(band["ratios"]["unit_contrast"], 3.0)
        # frame mean: 8 px band 20, 4 unit 200, 4 around 50, 16 wall 100 over 32 px
        self.assertAlmostEqual(band["frame"], (8 * 20 + 4 * 200 + 4 * 50 + 16 * 100) / 32)
        shade = rows["v_shade"]
        self.assertAlmostEqual(shade["ratios"]["shade/sun l"], 0.25)
        self.assertAlmostEqual(shade["ratios"]["shade/sun r"], 0.5)

    def test_missing_view_reported_not_crashed(self):
        rows = relit_metrics.measure_set(self.set_a, relit_metrics.load_regions(self.regions))
        self.assertEqual(rows["v_missing"]["status"], "missing")

    def test_two_sets_give_on_off_ratios(self):
        regions = relit_metrics.load_regions(self.regions)
        a = relit_metrics.measure_set(self.set_a, regions)
        b = relit_metrics.measure_set(self.set_b, regions)
        cmp = relit_metrics.compare(a, b)
        self.assertAlmostEqual(cmp["v_band"]["regions"]["band"], 4.5)
        self.assertAlmostEqual(cmp["v_band"]["regions"]["wall"], 1.0)
        self.assertIn("missing", cmp["v_shade"]["status"])

    def test_command_line_table(self):
        out = subprocess.run([sys.executable, "-I", str(HERE / "relit_metrics.py"), "--regions", str(self.regions),
                              str(self.set_a), str(self.set_b)], capture_output=True, text=True)
        self.assertEqual(out.returncode, 0, out.stderr)
        self.assertIn("v_band", out.stdout)
        self.assertIn("band/band_ref", out.stdout)
        self.assertIn("missing", out.stdout)
        self.assertIn("on/off", out.stdout)

    def test_region_outside_frame_is_an_error_row(self):
        bad = {"views": {"v_band": {"regions": [{"name": "x", "kind": "wall", "rect": "9x1+0+0"}]}}}
        self.regions.write_text(json.dumps(bad))
        rows = relit_metrics.measure_set(self.set_a, relit_metrics.load_regions(self.regions))
        self.assertTrue(rows["v_band"]["status"].startswith("error"))

    def test_unknown_kind_refused(self):
        bad = {"views": {"v": {"regions": [{"name": "x", "kind": "nonsense", "rect": "1x1+0+0"}]}}}
        self.regions.write_text(json.dumps(bad))
        with self.assertRaises(ValueError):
            relit_metrics.load_regions(self.regions)

    def test_shipped_region_file_loads(self):
        regions = relit_metrics.load_regions(HERE / "relit_regions.json")
        for view in ("int_ref_mct", "int_hon_mct", "islands_nod_ref", "rd_day_soldier_shade"):
            self.assertIn(view, regions)

    def test_night_tank_surround_is_the_wall_at_the_hull(self):
        # The surround must be the wall the hull stands against (td-6760c0): a patch on the buttress far left of the
        # hull followed the moon and sky there, not the tank's backdrop, and swung 0.77x..2.19x of off.
        regs = relit_metrics.load_regions(HERE / "relit_regions.json")["rd_night_tank_shade"]
        tx, ty, tw, th = next(r["rect"] for r in regs if r["kind"] == "unit")
        walls = [r["rect"] for r in regs if r["kind"] == "unit_surround"]
        self.assertGreaterEqual(len(walls), 2)  # both sides of the hull
        for x, y, w, h in walls:
            gap_x = max(tx - (x + w), x - (tx + tw), 0)
            gap_y = max(ty - (y + h), y - (ty + th), 0)
            self.assertLessEqual(max(gap_x, gap_y), 120, (x, y, w, h))
        self.assertTrue(any(x + w <= tx for x, y, w, h in walls))
        self.assertTrue(any(x >= tx + tw for x, y, w, h in walls))


if __name__ == "__main__":
    unittest.main()
