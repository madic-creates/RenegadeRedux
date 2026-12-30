#!/usr/bin/env python3
"""Unit tests for tools/linux/split_video.py (markers, scenes, filter graph; no game start, no OBS).

Run: python -I tests/linux/test_split_video.py
"""
import sys
import tempfile
import types
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/linux"))
import split_video as sv  # noqa: E402


class Markers(unittest.TestCase):
    def test_scene_between_markers(self):
        frames = [10] * 50 + [250] * 120 + [30] * 300 + [250] * 60 + [0] * 20
        self.assertEqual(sv.scene_range(frames, 60), (170, 470))

    def test_short_white_flash_is_scene(self):
        frames = [250] * 20 + [10] * 5 + [250] * 120 + [30] * 100 + [255] * 10 + [30] * 100 + [250] * 60
        self.assertEqual(sv.scene_range(frames, 60), (145, 355))

    def test_end_marker_cut_off_by_recording_end(self):
        self.assertEqual(sv.scene_range([240] * 120 + [5] * 60 + [240] * 40, 60), (120, 180))

    def test_missing_markers(self):
        with self.assertRaisesRegex(sv.SplitError, "start marker"):
            sv.scene_range([10] * 500, 60)
        with self.assertRaisesRegex(sv.SplitError, "end marker"):
            sv.scene_range([250] * 120 + [10] * 500, 60)

    def test_darkest_pixels(self):
        size = sv.PROBE_W * sv.PROBE_H
        self.assertEqual(sv.darkest_pixels(bytes([255] * size + [255] * (size - 1) + [7])), [255, 7])


class GamePicture(unittest.TestCase):
    def test_marker_sample_ignores_white_desktop(self):
        # 200 of 1000 cells are always white; a short flash; then the marker; then the scene
        counts = [200] * 5 + [600] * 2 + [200] * 3 + [620] * 8 + [210] * 20
        self.assertEqual(sv.marker_sample(counts, 1000), (10, 18))
        with self.assertRaises(sv.SplitError):
            sv.marker_sample([200] * 50, 1000)

    def test_white_rect_in_desktop(self):
        w, h = 40, 20
        def frame(value):
            f = bytearray([90]) * (w * h)
            for y in range(4, 13):
                f[y * w + 7:y * w + 23] = bytes([value]) * 16
            f[0:w] = bytes([255]) * w           # a white panel that stays
            f[6 * w + 9] = 0                    # the mouse
            return bytes(f)
        self.assertEqual(sv.white_rect(frame(250), frame(30), w), (7, 4, 16, 9))


class Scenes(unittest.TestCase):
    def test_views_exist(self):
        for name, (_, _, view, start, seconds, _) in sv.SCENES.items():
            self.assertGreater(seconds, 0, name)
            if view is not None:
                self.assertEqual([l.split()[0] for l in sv.views_text(view).splitlines()], list(view[1:]), name)

    def test_videos_name_scenes(self):
        for video, names in sv.VIDEOS.items():
            self.assertEqual([n for n in names if n not in sv.SCENES], [], video)
        self.assertEqual(sv.LIGHTMAPPED - set(sv.SCENES), set())

    def test_saved_scenes(self):
        self.assertEqual(set(sv.SAVED) - set(sv.SCENES), set())
        self.assertEqual([n for names in sv.VIDEOS.values() for n in names if n in sv.SAVED], [])   # need the player's file

    def test_stage_save_copies(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg = types.SimpleNamespace(game_dir=Path(tmp))
            (Path(tmp) / "Data/save").mkdir(parents=True)
            save = Path(tmp) / "Data/save/savegame30.sav"
            save.write_bytes(b"x")
            copy = sv.stage_save(cfg, save, "a_off")
            self.assertEqual((copy.name, copy.read_bytes()), ("rrtest_a_off.sav", b"x"))
            self.assertEqual((save.read_bytes(), copy.parent), (b"x", save.parent))

    def test_path_only_with_several_views(self):
        self.assertEqual(sv.scene_env("barracks", 60)["OPENW3D_CAPTURE_PATH"], "1")
        self.assertNotIn("OPENW3D_CAPTURE_PATH", sv.scene_env("rain", 60))

    def test_staged_ini_sets_prelit_mode(self):
        for text in ("[System]\nPrelitMode=0\nA=1\n", "[System]\nA=1\n", "[Options]\nB=1\n"):
            ini = sv.staged_ini(text, 1920, 1080, 2)
            self.assertEqual(ini.count("PrelitMode=2"), 1)
            self.assertNotIn("PrelitMode=0", ini)
            self.assertIn("Width=1920", ini)

    def test_env(self):
        self.assertEqual(sv.scene_env("intro", 60)["OPENW3D_CAPTURE_RECORD"], "0 73 60")

    def test_graph_cuts_both_at_their_marker(self):
        graph = sv.split_graph("A: b", 100, 160, 300, 60, (760, 181, 1920, 1080), (0, 0, 960, 540), (1920, 1080))
        self.assertIn("trim=start_frame=100:end_frame=400", graph)
        self.assertIn("trim=start_frame=160:end_frame=460", graph)
        self.assertIn("atrim=start=2.666667:end=7.666667", graph)
        self.assertIn(r"A\: b", graph)
        self.assertIn("crop=1920:1080:760:181,setsar", graph)
        self.assertIn("crop=960:540:0:0,scale=1920:1080", graph)


class Paths(unittest.TestCase):
    def test_record_dir(self):
        self.assertEqual(sv.record_dir_of('Record Directory: "/home/x/My Videos"\n'), Path("/home/x/My Videos"))
        with self.assertRaises(sv.SplitError):
            sv.record_dir_of("nothing")

    def test_video_settings(self):
        text = "Video Settings:\n  Base Resolution: 3440x1440\n  Output Resolution: 1720x720\n  FPS: 60/1\n"
        self.assertEqual(sv.video_settings_of(text), ((3440, 1440), (1720, 720), 60.0))
        with self.assertRaises(sv.SplitError):
            sv.video_settings_of("?")

    def test_screen_locked(self):
        self.assertTrue(sv.locked_of("b true\n"))
        self.assertFalse(sv.locked_of("b false\n"))
        self.assertFalse(sv.locked_of(""))          # no screen saver service: nothing to go by

    def test_outside_repo(self):
        self.assertFalse(sv.outside_repo(ROOT / "build/x.mp4", ROOT))
        self.assertTrue(sv.outside_repo(Path("/tmp/x.mp4"), ROOT))


if __name__ == "__main__":
    unittest.main()
