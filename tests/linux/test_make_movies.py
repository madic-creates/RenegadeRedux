#!/usr/bin/env python3
"""Tests for setup/hd/make_movies.py (HD cutscene movies) and the moviehd tool (Code/MovieHD).

No game data and no GPU: a synthetic movie made with the ffmpeg command line stands in for a Bink file, and a small
Python script stands in for the upscaler (it enlarges 4x with Pillow). The end-to-end test needs the moviehd program
(MOVIEHD=<path> or the first argument) and ffmpeg/ffprobe on the PATH; it is skipped without them.
Run: python -I tests/linux/test_make_movies.py [<moviehd>]
"""
import concurrent.futures
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
HD = ROOT / "setup" / "hd"
MOVIEHD = os.environ.get("MOVIEHD", "")
if __name__ == "__main__" and len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
    MOVIEHD = os.path.abspath(sys.argv.pop(1))

try:
    import numpy  # noqa: F401
    from PIL import Image  # noqa: F401
except ImportError:         # the HD generator's own dependencies (embedded in the setup)
    numpy = None

FAKE_ESRGAN = """#!{python} -I
# Stand-in for realesrgan-ncnn-vulkan: -i <dir or file> -o <dir or file> -s 4, -f <format>, other options ignored; enlarges with Pillow.
# FAKE_ESRGAN_BLACK=<n>: the picture <n> comes out black in folder runs of more than one picture.
# FAKE_ESRGAN_BREAK=<text>: fails for paths with that text.
# FAKE_ESRGAN_QUALITY=<q>: quality of the JPEGs (100).
import os, sys
from PIL import Image
a = sys.argv[1:]
i, o, s = a[a.index('-i') + 1], a[a.index('-o') + 1], int(a[a.index('-s') + 1])
if os.environ.get('FAKE_ESRGAN_FAIL') or os.environ.get('FAKE_ESRGAN_BREAK', '\\0') in i:
    sys.exit(3)
pairs = [(os.path.join(i, f), os.path.join(o, f)) for f in sorted(os.listdir(i))] if os.path.isdir(i) else [(i, o)]
for src, dst in pairs:
    if os.path.isdir(o):
        dst = os.path.splitext(dst)[0] + '.' + a[a.index('-f') + 1]
    with Image.open(src) as im:
        up = im.convert('RGB').resize((im.width * s, im.height * s), Image.BICUBIC)
        if len(pairs) > 1 and os.path.basename(src) == os.environ.get('FAKE_ESRGAN_BLACK', '') + '.png':
            up = Image.new('RGB', up.size)
        up.save(dst, quality=int(os.environ.get('FAKE_ESRGAN_QUALITY', '100')))
"""


def load():
    sys.path.insert(0, str(HD))
    for name in ("make_hd", "make_movies"):
        spec = importlib.util.spec_from_file_location(name, HD / f"{name}.py")
        mod = importlib.util.module_from_spec(spec)
        sys.modules[name] = mod
        spec.loader.exec_module(mod)
    return sys.modules["make_movies"]


def probe(path, entries, stream=None):
    cmd = ["ffprobe", "-v", "error"]
    if stream:
        cmd += ["-select_streams", stream]
    cmd += ["-show_entries", entries, "-of", "default=nw=1", str(path)]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    return dict(line.split("=", 1) for line in out.split())


@unittest.skipIf(numpy is None, "numpy and Pillow are missing")
class Helpers(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def test_version_file(self):
        self.assertEqual(self.m.VERSION, 2)

    def test_in_order_keeps_the_order_and_a_bounded_window(self):
        started, taken = [], 0
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            for got in self.m.in_order(pool, lambda i: started.append(i) or i * 2, range(50), 5):
                self.assertEqual(got, taken * 2)
                taken += 1
                self.assertLessEqual(len(started), taken + 5)
        self.assertEqual(taken, 50)
        self.assertEqual(sorted(started), list(range(50)))

    def test_finds_only_the_game_movies_in_order(self):
        with tempfile.TemporaryDirectory() as d:
            mv = Path(d) / "Data" / "Movies"
            mv.mkdir(parents=True)
            for f in ("R_L02.BIK", "r_intro.bik", "EA_WW.BIK", "Other.BIK", "R_L01.txt"):
                (mv / f).write_bytes(b"x")
            found = self.m.find_movies(d, set())
            self.assertEqual([m for m, _ in found], ["EA_WW", "R_Intro", "R_L02"])
            self.assertEqual(Path(found[1][1]).name, "r_intro.bik")
            self.assertEqual([m for m, _ in self.m.find_movies(d, {"r_l02"})], ["R_L02"])

    def test_state_of_another_version_counts_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "state.json")
            self.assertEqual(self.m.read_state(p), set())
            self.m.write_json(p, {"version": self.m.VERSION, "done": ["R_L01"]})
            self.assertEqual(self.m.read_state(p), {"R_L01"})
            self.m.write_json(p, {"version": self.m.VERSION + 1, "done": ["R_L01"]})
            self.assertEqual(self.m.read_state(p), set())


@unittest.skipIf(numpy is None, "numpy and Pillow are missing")
@unittest.skipUnless(MOVIEHD and os.path.isfile(MOVIEHD), "moviehd not given")
@unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("ffprobe"), "ffmpeg command line missing")
class EndToEnd(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.m = load()

    def make_game(self, d):
        mv = Path(d) / "game" / "Data" / "Movies"
        mv.mkdir(parents=True)
        # 2 s at 15 pictures a second, 64 x 48, stereo sound; Matroska in a file named like the game's Bink movies.
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc=size=64x48:rate=15:duration=2",
                        "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=44100:duration=2", "-ac", "2",
                        "-c:v", "mpeg4", "-c:a", "flac", "-f", "matroska", str(mv / "R_L01.BIK")], check=True)
        tools = Path(d) / "tools"
        (tools / "models").mkdir(parents=True)
        (tools / "models" / "realesrgan-x4plus.bin").write_bytes(b"")
        esr = tools / "realesrgan"
        esr.write_text(FAKE_ESRGAN.format(python=sys.executable))
        esr.chmod(0o755)
        return Path(d) / "game", esr

    def run_tool(self, game, esr, env=None):
        cmd = [sys.executable, "-I", str(HD / "make_movies.py"), "--game", str(game), "--moviehd", MOVIEHD,
               "--esrgan", str(esr)]
        return subprocess.run(cmd, capture_output=True, text=True, env={**os.environ, **(env or {})})

    def test_movie_upscaled_with_its_sound_and_length(self):
        with tempfile.TemporaryDirectory() as d:
            game, esr = self.make_game(d)
            r = self.run_tool(game, esr)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            out = game / "Data" / "HD" / "movies"
            mkv = out / "R_L01.mkv"
            self.assertTrue(mkv.is_file())
            v = probe(mkv, "stream=codec_name,width,height,avg_frame_rate", "v")
            self.assertEqual((v["codec_name"], v["width"], v["height"], v["avg_frame_rate"]), ("mpeg4", "128", "96", "15/1"))
            a = probe(mkv, "stream=codec_name,sample_rate,channels", "a")
            self.assertEqual((a["codec_name"], a["sample_rate"], a["channels"]), ("flac", "44100", "2"))
            frames = subprocess.run(["ffprobe", "-v", "error", "-count_frames", "-select_streams", "v", "-show_entries",
                                     "stream=nb_read_frames", "-of", "csv=p=0", str(mkv)],
                                    capture_output=True, text=True, check=True).stdout.strip()
            self.assertEqual(frames, "30")
            # The game counts pictures from the file's length: the sound must not make it longer than the pictures.
            duration = float(probe(mkv, "format=duration")["duration"])
            self.assertLessEqual(duration, 30 / 15 + 0.002)
            self.assertGreater(duration, 30 / 15 - 0.07)
            self.assertEqual(json.loads((out / "movies.json").read_text()), ["R_L01.mkv"])
            self.assertEqual((out / "version.txt").read_text().split()[0], "2")
            self.assertFalse((game / "_movies_work").exists())
            self.assertEqual(list(out.glob("*.part")), [])

            # A second run finds the movie current and does not start the upscaler.
            stamp = mkv.stat().st_mtime_ns
            r = self.run_tool(game, esr, {"FAKE_ESRGAN_FAIL": "1"})
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual(mkv.stat().st_mtime_ns, stamp)

    def test_jpeg_only_with_full_quality(self):
        with tempfile.TemporaryDirectory() as d:
            game, esr = self.make_game(d)
            for env, fmt in (({}, "jpg"), ({"FAKE_ESRGAN_QUALITY": "75"}, "png")):
                shutil.rmtree(game / "Data" / "HD", ignore_errors=True)
                r = self.run_tool(game, esr, env)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn(f"upscaled pictures as {fmt}\n", r.stdout)
                self.assertTrue((game / "Data" / "HD" / "movies" / "R_L01.mkv").is_file())
                self.assertFalse((game / "_movies_work").exists())

    def upscale(self, d, name, chunk, env=None):
        """One movie through upscale_movie in this process, with chunk pictures per upscaler run; returns its pictures."""
        game, esr = self.make_game(os.path.join(d, name))
        work = os.path.join(d, name, "work")
        os.makedirs(work)
        out, ticks = os.path.join(d, name + ".mkv"), []
        with mock.patch.object(self.m, "CHUNK", {"jpg": chunk}), mock.patch.object(self.m.make_hd, "ESRGAN", str(esr)), \
                mock.patch.dict(os.environ, env or {}):
            self.m.upscale_movie("R_L01", str(game / "Data" / "Movies" / "R_L01.BIK"), out, work, MOVIEHD, 2, 2,
                                 lambda name, step: ticks.append(step), os.path.join(work, "movies.log"))
        self.assertEqual(sum(ticks), 30)
        self.assertEqual(os.listdir(work), ["movies.log"])      # no pictures left behind
        return subprocess.run(["ffmpeg", "-v", "error", "-i", out, "-an", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                              capture_output=True, check=True).stdout

    def test_chunk_size_and_a_black_picture_do_not_change_the_movie(self):
        with tempfile.TemporaryDirectory() as d:
            whole = self.upscale(d, "whole", 100)
            self.assertEqual(len(whole), 30 * 128 * 96 * 3)
            self.assertEqual(self.upscale(d, "chunks", 8), whole)
            self.assertEqual(self.upscale(d, "black", 8, {"FAKE_ESRGAN_BLACK": "0003"}), whole)

    def test_goes_on_after_an_interrupted_run(self):
        with tempfile.TemporaryDirectory() as d:
            game, esr = self.make_game(d)
            mv = game / "Data" / "Movies"
            subprocess.run(["ffmpeg", "-v", "error", "-i", str(mv / "R_L01.BIK"), "-t", "0.2", "-c:v", "mpeg4", "-c:a", "flac",
                            "-f", "matroska", str(mv / "R_L02.BIK")], check=True)
            r = self.run_tool(game, esr, {"FAKE_ESRGAN_BREAK": "R_L02"})
            self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
            out = game / "Data" / "HD" / "movies"
            self.assertFalse((out / "R_L02.mkv").exists())
            self.assertFalse((out / "version.txt").exists())
            self.assertNotEqual(list((game / "_movies_work").glob("R_L02_*")), [])     # left behind, as by a cancel
            stamp = (out / "R_L01.mkv").stat().st_mtime_ns

            r = self.run_tool(game, esr, {"FAKE_ESRGAN_BREAK": "R_L01"})
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual((out / "R_L01.mkv").stat().st_mtime_ns, stamp)
            self.assertEqual(json.loads((out / "movies.json").read_text()), ["R_L01.mkv", "R_L02.mkv"])
            self.assertFalse((game / "_movies_work").exists())
            self.assertEqual(list(out.glob("*.part")), [])

    def test_no_gpu_writes_nothing(self):
        with tempfile.TemporaryDirectory() as d:
            game, esr = self.make_game(d)
            r = self.run_tool(game, esr, {"FAKE_ESRGAN_FAIL": "1"})
            self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
            self.assertEqual(list((game / "Data" / "HD" / "movies").glob("*.mkv")), [])


if __name__ == "__main__":
    unittest.main()
