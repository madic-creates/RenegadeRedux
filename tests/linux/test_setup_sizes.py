#!/usr/bin/env python3
"""Tests for the disk sizes the setup shows (setup/sizes.json, setup/installer/tools/sizes.py) and their use in the setup.

No game data: small made-up files stand in for the generated ones.
Run: python -I tests/linux/test_setup_sizes.py
"""
import ast
import contextlib
import importlib.util
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SETUP = ROOT / "setup"

spec = importlib.util.spec_from_file_location("sizes", SETUP / "installer" / "tools" / "sizes.py")
sizes = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sizes)


def write(path, size=0, text=None):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode() if text is not None else b"x" * size)


class TableTests(unittest.TestCase):
    def test_every_option_has_a_measured_size(self):
        table = sizes.load()
        self.assertEqual(set(table), set(sizes.DEFINES))
        for option, entry in table.items():
            self.assertGreater(entry["mb"], 0, option)
            self.assertTrue(entry["version"], option)
        for option in ("hd", "movies"):
            self.assertGreater(table[option]["work_mb"], 0, option)

    def test_a_new_version_without_a_new_size_is_reported(self):
        now = sizes.current()
        table = {o: {"version": v, "mb": 1} for o, v in now.items()}
        self.assertEqual(sizes.outdated(table, now), [])
        now["hd"] += 1
        self.assertEqual(len(sizes.outdated(table, now)), 1)
        self.assertIn("hd was measured", sizes.outdated(table, now)[0])
        del table["fsr"]
        self.assertEqual(len(sizes.outdated(table, now)), 2)

    def test_defines(self):
        table = {o: {"version": 1, "mb": 7} for o in sizes.DEFINES}
        table["hd"]["work_mb"] = 9
        out = sizes.defines(table, 5 * sizes.MB + 1)
        self.assertIn("/DProgramMB=6", out)
        self.assertIn("/DHDMB=7", out)
        self.assertIn("/DHDWorkMB=9", out)
        self.assertIn("/DMeshesL2MB=7", out)


class ScriptTests(unittest.TestCase):
    def setUp(self):
        self.iss = (SETUP / "installer" / "OpenW3D.iss").read_text(encoding="utf-8-sig")
        self.msg = (SETUP / "installer" / "messages.iss").read_text(encoding="utf-8-sig")

    def test_the_script_uses_only_values_build_py_passes(self):
        used = set(re.findall(r"\{#(\w+MB)\}", self.iss)) - set(re.findall(r"^#define (\w+MB) ", self.iss, re.M))
        given = {a[2:].split("=")[0] for a in sizes.defines(sizes.load(), 1)}
        self.assertEqual(used, given)

    def test_every_option_shows_a_size(self):
        tasks = re.search(r"^\[Tasks\]\n(.*?)^\[", self.iss, re.M | re.S).group(1)
        found = re.findall(r'^Name: "([^"]+)"; Description: "([^"]+)"', tasks, re.M)
        self.assertGreater(len(found), 7)
        for name, text in found:
            if name == "meshes":        # its two levels have the sizes
                continue
            key = re.fullmatch(r"\{(?:code:TaskText\||cm:)(\w+)\}", text).group(1)
            if "TaskText" in text:
                self.assertIn(f"'{key}': MB := ", self.iss)
            for lang in ("en", "de"):
                line = re.search(rf"^{lang}\.{key}=(.*)$", self.msg, re.M).group(1)
                self.assertRegex(line, r"%1" if "TaskText" in text else r"less than 1 MB|weniger als 1 MB")

    def test_movie_generator_asks_for_enough_space(self):
        tree = ast.parse((SETUP / "hd" / "make_movies.py").read_text(encoding="utf-8"))
        need = next(n.value.value for n in tree.body if isinstance(n, ast.Assign) and n.targets[0].id == "NEED_MB")
        movies = sizes.load()["movies"]
        self.assertGreaterEqual(need, movies["mb"] + movies["work_mb"])


class MeasureTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.game = Path(tmp.name) / "game"
        self.setup = Path(tmp.name) / "setup"
        write(self.setup / "hd" / "hd_recipe.json", text=json.dumps({"hd": ["a"], "materials": ["a"], "hud": ["h"]}))
        self.now = {"hd": 3, "meshes1": 3, "meshes2": 3, "movies": 1, "dlss": "x", "fsr": "y"}
        hd = self.game / "Data" / "HD"
        write(hd / "a.dds", 1000)
        write(hd / "hud" / "h.dds", 200)
        write(hd / "materials" / "a_mat.png", 30)
        write(hd / "version.txt", text="3\n")
        write(hd / "meshes" / "meshes.json", text='{"version": 3, "level": 2}')
        write(hd / "movies" / "m.mkv", 5000)
        write(hd / "movies" / "version.txt", text="1\n")

    def measure(self):
        with contextlib.redirect_stdout(io.StringIO()):
            return sizes.measure(str(self.game), self.now, str(self.setup))

    def test_parts_are_counted_apart(self):
        self.assertEqual(self.measure(), {"hd": 1232, "meshes2": 26, "movies": 5002})

    def test_an_old_or_incomplete_set_is_left_out(self):
        (self.game / "Data" / "HD" / "hud" / "h.dds").unlink()
        self.now["movies"] = 2
        self.assertEqual(set(self.measure()), {"meshes2"})
        self.now["meshes2"] = self.now["hd"] = 4
        self.assertEqual(self.measure(), {})

    def test_work_files_come_from_a_watched_run_and_are_kept(self):
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(sizes.update({}, {"hd": 5}, self.now), {})
            table = sizes.update({}, {"hd": sizes.MB}, self.now, {"hd": 3 * sizes.MB, "movies": 0})
            self.assertEqual(table, {"hd": {"version": 3, "mb": 1, "work_mb": 2}})
            table = sizes.update(table, {"hd": 4 * sizes.MB}, {**self.now, "hd": 4})
        self.assertEqual(table, {"hd": {"version": 4, "mb": 4, "work_mb": 2}})

    def test_peak_of_a_run(self):
        code = ("import os, sys, time\nw = os.path.join(sys.argv[1], '_hd_work'); os.makedirs(w)\n"
                "open(os.path.join(w, 'f'), 'wb').write(b'x' * 100000); time.sleep(0.6); os.remove(os.path.join(w, 'f'))\n")
        old, sizes.SAMPLE_SECONDS = sizes.SAMPLE_SECONDS, 0.05
        self.addCleanup(setattr, sizes, "SAMPLE_SECONDS", old)
        rc, top = sizes.peaks(str(self.game), [sys.executable, "-I", "-c", code, str(self.game)])
        self.assertEqual((rc, top["hd"]), (0, 101232))


if __name__ == "__main__":
    unittest.main()
