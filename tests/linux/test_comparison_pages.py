#!/usr/bin/env python3
"""docs/COMPARISON.md and docs/comparison.html: same shot list, every picture there, none left over; capture settings.

Run: python -I tests/linux/test_comparison_pages.py
"""
import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/linux"))
import comparison_pages as cp  # noqa: E402


class Pages(unittest.TestCase):
    def test_pages_and_pictures(self):
        self.assertEqual(cp.problems(), [])

    def test_same_shots_in_both_pages(self):
        page = (ROOT / "docs/comparison.html").read_text()
        rows = json.loads("[" + re.search(r"const shots = \[\n(.*?),\n\];", page, re.S)[1] + "]")
        md = (ROOT / "docs/COMPARISON.md").read_text()
        self.assertEqual([r[2] for r in rows if r[2]], re.findall(r"images/comparison/(\w+)_before\.jpg", md))

    def test_views_exist_in_the_sets(self):
        sets = ROOT / "tests/render/visual_set"
        views = {}
        for name in ("visual_set.json", "comparison_set.json"):
            for e in json.loads((sets / name).read_text())["entries"]:
                lines = (sets / e["views"]).read_text().splitlines()
                sequence = e.get("env", {}).get("OPENW3D_CAPTURE_SEQUENCE")
                views[e["key"]] = None if sequence else {l.split()[0] for l in lines if l.strip() and l[0] != "#"}
        for _, shots in cp.SHOTS:
            for _, view, _ in shots:
                key, name = view.split("/")
                self.assertIn(key, views)
                self.assertTrue(name.startswith("seq_") if views[key] is None else name in views[key], view)


@unittest.skipIf(sys.platform == "win32", "rrtest.py is Linux only")
class Capture(unittest.TestCase):
    def test_settings_do_not_come_from_the_player(self):
        import comparison_capture as cc
        for side, value in (("before", "off"), ("after", "on")):
            args = cc.game_args(side)
            self.assertIn("--visual-defaults", args)
            self.assertEqual(args[args.index("--relit-world") + 1], value)
            self.assertEqual(args[args.index("--hd-textures") + 1], value)
        text = cc.ini_text(cc.BASE_INI.read_text(), 2)
        self.assertIn("PrelitMode=2\n", text)
        self.assertIn("FPS=0\n", text)
        self.assertEqual(text.count("[System]"), 1)


if __name__ == "__main__":
    unittest.main()
