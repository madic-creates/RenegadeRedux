#!/usr/bin/env python3
"""Unit tests for tools/linux/rrtest.py (parsing and safety checks, no game start).

Run: python -I tests/linux/test_rrtest.py
"""
import fcntl
import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def load(name, rel):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


rr = load("rrtest", "tools/linux/rrtest.py")


def play_line(i, frame_s, focus=1, combat=1):
    return f"{i * frame_s:.4f} {i * frame_s:.4f} {frame_s:.4f} {focus} {combat} {1000 + i}"


VULKAN_LOG = """Vulkan device: NVIDIA GeForce RTX 5060 Ti (API 1.4.357)
Swapchain 3440x1440, present mode 0 (0 immediate, 1 mailbox, 2 fifo)
World pass targets: 2293x960 (render scale 0.667 of 3440x1440)
World pass targets: 3440x1440 (render scale 1.000 of 3440x1440)
RT profile (ms): lights 9.00, scene 9.00, total 18.00 (3440x1440)
perf: frame 16.00 ms, waits: fence 1.00 acquire 0.01 submit 0.02 present 0.17
RT profile (ms): lights 2.00, scene 0.20, total 2.20 (3440x1440)
perf: frame 8.00 ms, waits: fence 5.00 acquire 0.01 submit 0.02 present 0.13
RT profile (ms): lights 2.50, scene 0.30, total 2.80 (3440x1440)
perf: frame 9.00 ms, waits: fence 6.00 acquire 0.01 submit 0.02 present 0.12
"""


class PlayLogTests(unittest.TestCase):
    def test_parse_skips_blank_and_malformed_lines(self):
        rows = rr.parse_play_log("0.1 0.1 0.0100 1 1 5\n\nbad line\n0.2 0.2 0.0200 0 1 6\n")
        self.assertEqual(rows, [(0.1, 0.1, 0.01, 1, 1), (0.2, 0.2, 0.02, 0, 1)])

    def test_stats_use_in_game_frames_after_skip(self):
        lines = [play_line(i, 0.003, focus=1, combat=0) for i in range(10)]  # menu/loading
        lines += [play_line(i, 0.050) for i in range(60)]                     # skipped warm-up
        lines += [play_line(i, 0.008) for i in range(98)]
        lines += [play_line(i, 0.010) for i in range(2)]
        stats = rr.play_stats(rr.parse_play_log("\n".join(lines)), skip=60)
        self.assertEqual(stats["frames"], 100)
        self.assertAlmostEqual(stats["avg_ms"], 8.04, places=3)
        self.assertAlmostEqual(stats["p50_ms"], 8.0, places=3)
        self.assertAlmostEqual(stats["p99_ms"], 10.0, places=3)
        self.assertAlmostEqual(stats["fps"], 1000 / 8.04, places=2)
        self.assertFalse(stats["focus_lost"])

    def test_focus_loss_after_combat_start_is_detected(self):
        lines = [play_line(i, 0.003, combat=0) for i in range(5)]
        lines += [play_line(i, 0.008) for i in range(100)]
        lines += [play_line(i, 0.002, focus=0, combat=0) for i in range(20)]
        lines += [play_line(i, 0.008) for i in range(100)]
        self.assertTrue(rr.focus_lost(rr.parse_play_log("\n".join(lines))))

    def test_no_focus_loss_for_menu_before_combat(self):
        lines = [play_line(i, 0.003, focus=0, combat=0) for i in range(5)]
        lines += [play_line(i, 0.008) for i in range(100)]
        self.assertFalse(rr.focus_lost(rr.parse_play_log("\n".join(lines))))

    def test_stats_without_in_game_frames(self):
        stats = rr.play_stats(rr.parse_play_log(play_line(1, 0.003, combat=0)), skip=60)
        self.assertEqual(stats["frames"], 0)
        self.assertIsNone(stats["avg_ms"])


class VulkanLogTests(unittest.TestCase):
    def test_last_two_thirds_of_perf_and_rt_profile(self):
        s = rr.parse_vulkan_log(VULKAN_LOG)
        self.assertAlmostEqual(s["perf_frame_ms"], 8.5)
        self.assertAlmostEqual(s["fence_ms"], 5.5)
        self.assertAlmostEqual(s["rt_passes"]["lights"], 2.25)
        self.assertAlmostEqual(s["rt_passes"]["scene"], 0.25)
        self.assertAlmostEqual(s["rt_total_ms"], 2.5)
        self.assertEqual(s["render_resolution"], "3440x1440")
        self.assertAlmostEqual(s["render_scale"], 1.0)
        self.assertEqual(s["output_resolution"], "3440x1440")
        self.assertEqual(s["perf_samples"], 2)
        self.assertEqual(s["rt_samples"], 2)

    def test_menu_perf_lines_before_the_world_are_ignored(self):
        # release 0.2.0 logs perf: lines in the uncapped menu before the world starts.
        menu = "perf: frame 0.90 ms, waits: fence 0.10 acquire 0.01 submit 0.02 present 0.10\n" * 30
        world = ("World pass targets: 2293x960 (render scale 0.670 of 3440x1440)\n"
                 + "perf: frame 16.00 ms, waits: fence 9.00 acquire 0.01\n"
                 + "perf: frame 6.00 ms, waits: fence 3.00 acquire 0.01\n" * 2)
        s = rr.parse_vulkan_log("Swapchain 3440x1440, present mode 0\n" + menu + world)
        self.assertEqual(s["perf_samples"], 2)
        self.assertAlmostEqual(s["perf_frame_ms"], 6.0)
        self.assertAlmostEqual(s["fence_ms"], 3.0)

    def test_ring_and_staging_columns_sum_flushes_and_keep_the_peak_over_all_play_lines(self):
        # vk_device.cpp appends the frame ring / staging peak (MB) and the mid-frame flushes they caused.
        tail = ", ring peak {r:.1f} MB flushes {rf}, staging peak {s:.1f} MB flushes {sf}\n"
        line = "perf: frame 6.00 ms, waits: fence 3.00 acquire 0.01 submit 0.02 present 0.10"
        menu = line + tail.format(r=50.0, rf=9, s=60.0, sf=9)
        world = ("World pass targets: 3440x1440 (render scale 1.000 of 3440x1440)\n"
                 + line + tail.format(r=12.5, rf=1, s=40.0, sf=2)
                 + line + tail.format(r=20.0, rf=0, s=1.5, sf=0)
                 + line + tail.format(r=8.0, rf=0, s=0.5, sf=0))
        s = rr.parse_vulkan_log(menu + world)
        # The first play line (level start) is outside the averaging window but still counts here.
        self.assertEqual(s["perf_samples"], 2)
        self.assertAlmostEqual(s["ring_peak_mb"], 20.0)
        self.assertEqual(s["ring_flushes"], 1)
        self.assertAlmostEqual(s["staging_peak_mb"], 40.0)
        self.assertEqual(s["staging_flushes"], 2)

    def test_perf_lines_without_ring_columns_leave_them_empty(self):
        s = rr.parse_vulkan_log("perf: frame 3.00 ms, waits: fence 1.00\n" * 3)
        self.assertIsNone(s["ring_peak_mb"])
        self.assertIsNone(s["ring_flushes"])
        self.assertIsNone(s["staging_peak_mb"])
        self.assertIsNone(s["staging_flushes"])

    def test_draw_columns_average_like_the_frame_time(self):
        # vk_device.cpp appends per frame: draws that copy into the ring, MB copied and CPU ms in DrawIndexedPrimitive.
        tail = ", ring peak 1.0 MB flushes 0, staging peak 0.1 MB flushes 0, draws {d} copied {mb:.2f} MB cpu {ms:.3f} ms\n"
        line = "perf: frame 6.00 ms, waits: fence 3.00 acquire 0.01 submit 0.02 present 0.10"
        log = (line + tail.format(d=9000, mb=50.0, ms=9.0)
               + line + tail.format(d=1000, mb=0.50, ms=0.250)
               + line + tail.format(d=3000, mb=1.50, ms=0.750))
        s = rr.parse_vulkan_log(log)
        self.assertAlmostEqual(s["draws_per_frame"], 2000.0)
        self.assertAlmostEqual(s["copied_mb_per_frame"], 1.0)
        self.assertAlmostEqual(s["draw_cpu_ms"], 0.5)
        self.assertIsNone(s["draw_copy_ms"])

    def test_draw_copy_column_averages_too(self):
        line = ("perf: frame 6.00 ms, waits: fence 3.00, ring peak 1.0 MB flushes 0, staging peak 0.1 MB flushes 0, "
                "draws 250 copied 0.80 MB cpu 2.000 ms copy {c:.3f} ms\n")
        s = rr.parse_vulkan_log(line.format(c=5.0) + line.format(c=0.1) + line.format(c=0.3))
        self.assertAlmostEqual(s["draw_cpu_ms"], 2.0)
        self.assertAlmostEqual(s["draw_copy_ms"], 0.2)

    def test_weld_columns_average_like_the_frame_time(self):
        # Smooth silhouettes: welded-normal rebuilds per frame, vertices welded, CPU ms (Get_Welded_Normals).
        line = ("perf: frame 6.00 ms, waits: fence 3.00, ring peak 1.0 MB flushes 0, staging peak 0.1 MB flushes 0, "
                "draws 250 copied 0.80 MB cpu 2.000 ms copy 0.100 ms, welds {w:.1f} verts {v:.0f} weld {ms:.3f} ms\n")
        s = rr.parse_vulkan_log(line.format(w=90.0, v=9e5, ms=9.0) + line.format(w=10.0, v=5000, ms=0.2)
                                + line.format(w=30.0, v=15000, ms=0.4))
        self.assertAlmostEqual(s["draw_copy_ms"], 0.1)
        self.assertAlmostEqual(s["welds_per_frame"], 20.0)
        self.assertAlmostEqual(s["weld_vertices_per_frame"], 10000.0)
        self.assertAlmostEqual(s["weld_ms"], 0.3)

    def test_triangle_columns_average_like_the_frame_time(self):
        # vk_device.cpp appends world-pass triangles per frame and PN-tessellated draws per frame after the copy time.
        line = ("perf: frame 6.00 ms, waits: fence 3.00, ring peak 1.0 MB flushes 0, staging peak 0.1 MB flushes 0, "
                "draws 250 copied 0.80 MB cpu 2.000 ms copy 0.100 ms tris {t} pn {p}\n")
        s = rr.parse_vulkan_log(line.format(t=9000000, p=99) + line.format(t=400000, p=10) + line.format(t=600000, p=20))
        self.assertAlmostEqual(s["triangles_per_frame"], 500000.0)
        self.assertAlmostEqual(s["tess_draws_per_frame"], 15.0)
        self.assertAlmostEqual(s["draw_copy_ms"], 0.1)

    def test_triangle_and_weld_columns_in_one_line(self):
        # The order vk_device.cpp writes them: copy time, then tris / pn, then the weld columns.
        line = ("perf: frame 6.00 ms, waits: fence 3.00, ring peak 1.0 MB flushes 0, staging peak 0.1 MB flushes 0, "
                "draws 250 copied 0.80 MB cpu 2.000 ms copy 0.100 ms tris 4281 pn 3, welds 1.5 verts 200 weld 0.020 ms\n")
        s = rr.parse_vulkan_log(line * 3)
        self.assertAlmostEqual(s["triangles_per_frame"], 4281.0)
        self.assertAlmostEqual(s["tess_draws_per_frame"], 3.0)
        self.assertAlmostEqual(s["welds_per_frame"], 1.5)
        self.assertAlmostEqual(s["weld_ms"], 0.02)

    def test_triangles_in_the_bench_comparison(self):
        def summary(name, tris):
            return {"name": name, "play": {"frames": 100}, "vulkan": {"render_resolution": "1x1", "draws_per_frame": 10.0,
                                                                       "triangles_per_frame": tris}}
        text = rr.format_compare(summary("a", 1000.0), summary("b", 1500.0))
        self.assertIn("| triangles/frame | 1000", text)

    def test_perf_lines_without_draw_columns_leave_them_empty(self):
        s = rr.parse_vulkan_log("perf: frame 3.00 ms, waits: fence 1.00\n" * 3)
        self.assertIsNone(s["draws_per_frame"])
        self.assertIsNone(s["copied_mb_per_frame"])
        self.assertIsNone(s["draw_cpu_ms"])
        self.assertIsNone(s["draw_copy_ms"])
        self.assertIsNone(s["welds_per_frame"])
        self.assertIsNone(s["weld_ms"])
        self.assertIsNone(s["triangles_per_frame"])
        self.assertIsNone(s["tess_draws_per_frame"])

    def test_perf_lines_without_world_line_are_all_used(self):
        log = "perf: frame 3.00 ms, waits: fence 1.00\n" * 3
        s = rr.parse_vulkan_log(log)
        self.assertEqual(s["perf_samples"], 2)
        self.assertAlmostEqual(s["perf_frame_ms"], 3.0)

    def test_world_raster_after_total_is_a_pass_not_in_the_total(self):
        # vk_profile.cpp appends the world raster time after the total.
        log = "RT profile (ms): lights 0.50, scene 0.20, total 0.70, world raster 0.90 (2293x960)\n" * 3
        s = rr.parse_vulkan_log(log)
        self.assertAlmostEqual(s["rt_passes"]["world raster"], 0.90)
        self.assertAlmostEqual(s["rt_total_ms"], 0.70)
        self.assertEqual(s["render_resolution"], "2293x960")

    def test_empty_log(self):
        s = rr.parse_vulkan_log("")
        self.assertIsNone(s["fence_ms"])
        self.assertEqual(s["rt_passes"], {})
        self.assertIsNone(s["render_resolution"])


class HelperTests(unittest.TestCase):
    def test_percentile_nearest_rank(self):
        self.assertEqual(rr.percentile([1, 2, 3, 4], 50), 2)
        self.assertEqual(rr.percentile(list(range(1, 101)), 99), 99)
        self.assertEqual(rr.percentile([5], 99), 5)

    def test_proton_from_config_info(self):
        text = ("11.0-100\n/usr/share/steam/compatibilitytools.d/proton-x/files/share/fonts/\n"
                "/usr/share/steam/compatibilitytools.d/proton-x/files/lib/\n")
        self.assertEqual(rr.proton_from_config_info(text), Path("/usr/share/steam/compatibilitytools.d/proton-x/proton"))
        self.assertIsNone(rr.proton_from_config_info("11.0-100\n"))

    def test_parse_env(self):
        self.assertEqual(rr.parse_env(["A=1", "B=x=y"]), {"A": "1", "B": "x=y"})
        with self.assertRaises(rr.ToolError):
            rr.parse_env(["NOEQUALS"])

    def test_game_command(self):
        exe = Path("/g/renegade.exe")
        self.assertEqual(rr.game_command("/p/proton", exe, ["--a", "{out}"], "rrtest_x"),
                         ["/p/proton", "run", "/g/renegade.exe", "--a", "rrtest_x"])
        self.assertEqual(rr.game_command("/p/proton", exe, ["--a"], "o", wrapper="'/w dir/bgmod' -v"),
                         ["/w dir/bgmod", "-v", "/p/proton", "run", "/g/renegade.exe", "--a"])
        self.assertEqual(rr.game_command("/p/proton", exe, [], "o", wrapper=""), ["/p/proton", "run", "/g/renegade.exe"])

    def test_split_game_args(self):
        self.assertEqual(rr.split_game_args(["bench", "a", "--", "--upscaler", "none"]),
                         (["bench", "a"], ["--upscaler", "none"]))
        self.assertEqual(rr.split_game_args(["bench", "a"]), (["bench", "a"], []))

    def test_exe_name_for_tree(self):
        main = Path("/repo")
        self.assertEqual(rr.exe_name_for_tree(main, main), "renegade_xwin.exe")
        self.assertEqual(rr.exe_name_for_tree(main, Path("/repo/.worktrees/td-ab12")), "renegade_td-ab12.exe")
        self.assertEqual(rr.exe_name_for_tree(main, Path("/x/we ird&name")), "renegade_we_ird_name.exe")

    def test_protected_exe_names_are_refused(self):
        for name in ("renegade.exe", "RENEGADE.EXE", "scripts.dll", "bandtest.dll", "openw3d.ini", "../x.exe", "sub/x.exe"):
            with self.assertRaises(rr.ToolError, msg=name):
                rr.check_deploy_name(name)
        rr.check_deploy_name("renegade_xwin.exe")
        with self.assertRaises(rr.ToolError):
            rr.check_deploy_name("renegade_xwin.dll")

    def test_check_run_name(self):
        rr.check_run_name("td-ab12_bench_new")
        for bad in ("", "a/b", "..", "a b"):
            with self.assertRaises(rr.ToolError, msg=bad):
                rr.check_run_name(bad)

    def test_compare_table_lists_both_and_delta(self):
        a = {"name": "a", "play": {"avg_ms": 10.0, "p50_ms": 9.9, "p99_ms": 11.0, "fps": 100.0, "frames": 1000},
             "vulkan": {"fence_ms": 7.0, "rt_total_ms": 6.0, "rt_passes": {"lights": 4.0}, "render_resolution": "3440x1440"}}
        b = {"name": "b", "play": {"avg_ms": 8.0, "p50_ms": 8.0, "p99_ms": 9.0, "fps": 125.0, "frames": 1000},
             "vulkan": {"fence_ms": 5.0, "rt_total_ms": 4.0, "rt_passes": {"lights": 2.0, "fog": 0.1, "weather": 0.0}, "render_resolution": "3440x1440"}}
        table = rr.format_compare(a, b)
        self.assertIn("| frame avg ms | 10.00 | 8.00 | -2.00 | -20.0% |", table)
        self.assertIn("| lights | 4.00 | 2.00 | -2.00 | -50.0% |", table)
        self.assertIn("| fog | - | 0.10 | | |", table)
        self.assertIn("3440x1440", table)
        self.assertNotIn("weather", table)


class DefaultManifestTests(unittest.TestCase):
    H = "OpenW3D pipeline manifest 1"

    def test_merge_drops_duplicates_and_puts_entries_of_more_runs_first(self):
        a = f"{self.H}\nffp 1 2\ntraces 3\n"
        b = f"{self.H}\r\ntraces 3\r\ngrass 4\r\n\r\n"
        self.assertEqual(rr.merge_manifests([a, b]), f"{self.H}\ntraces 3\nffp 1 2\ngrass 4\n")
        c = f"{self.H}\nfire 5\nffp 1 2\n"
        # ffp and traces in two runs each (first seen order), then grass, fire.
        self.assertEqual(rr.merge_manifests([a, b, c]), f"{self.H}\nffp 1 2\ntraces 3\ngrass 4\nfire 5\n")

    def test_merge_refuses_mixed_or_missing_versions(self):
        with self.assertRaises(rr.ToolError):
            rr.merge_manifests([f"{self.H}\nffp 1\n", "OpenW3D pipeline manifest 2\nffp 1\n"])
        with self.assertRaises(rr.ToolError):
            rr.merge_manifests(["garbage\nffp 1\n"])
        with self.assertRaises(rr.ToolError):
            rr.merge_manifests([])

    def test_merge_tags_each_entry_with_the_maps_that_built_it(self):
        a = f"{self.H}\nffp 1 2\ntraces 3\n"
        b = f"{self.H}\ntraces 3\ngrass 4\n"
        c = f"{self.H}\nffp 1 2\n"
        out = rr.merge_manifests([a, b, c], ["X.mix", "A.mix", "X.mix"])
        # Order by run count is kept; maps sorted, each once, with the earliest place in that map's build order.
        self.assertEqual(out, f"{self.H}\nffp 1 2 @ X.mix:0\ntraces 3 @ A.mix:0 X.mix:1\ngrass 4 @ A.mix:1\n")

    def test_merge_without_map_leaves_entries_untagged_and_reads_tags_back(self):
        a = f"{self.H}\nffp 1\n"
        b = f"{self.H}\nffp 1 @ B.mix:4\ngrass 2 @ C.mix A.mix:7\n"
        self.assertEqual(rr.merge_manifests([a, b], [None, None]),
                         f"{self.H}\nffp 1 @ B.mix:4\ngrass 2 @ A.mix:7 C.mix\n")
        self.assertEqual(rr.merge_manifests([a, b], ["D.mix", None]),
                         f"{self.H}\nffp 1 @ B.mix:4 D.mix:0\ngrass 2 @ A.mix:7 C.mix\n")
        # Two runs of one map: the earlier place wins.
        c = f"{self.H}\ngrass 2\nfire 9\nffp 1\n"
        self.assertEqual(rr.merge_manifests([b, c], [None, "B.mix"]),
                         f"{self.H}\nffp 1 @ B.mix:2\ngrass 2 @ A.mix:7 B.mix:0 C.mix\nfire 9 @ B.mix:1\n")
        with self.assertRaises(rr.ToolError):
            rr.merge_manifests([a, b], ["D.mix"])

    def test_manifest_run_tag_prefers_the_tag_file_then_the_run_plan(self):
        runs = rr.manifest_runs(["C&C_A.mix", "C&C_B.mix"], ["", "HDR=0"], ["C&C_A.mix"], play=0)
        with tempfile.TemporaryDirectory() as d:
            known, combo, written, cleared, unknown = (Path(d, runs[1]["key"]), Path(d, runs[2]["key"]),
                                                       Path(d, "07_other"), Path(d, runs[0]["key"]), Path(d, "08_lost"))
            for p in (known, combo, written, cleared, unknown):
                p.mkdir()
            (written / "tag.txt").write_text("C&C_Z.mix\n")
            (cleared / "tag.txt").write_text("\n")
            self.assertEqual(rr.manifest_run_tag(known, runs), "C&C_B.mix")
            self.assertIsNone(rr.manifest_run_tag(combo, runs))
            self.assertEqual(rr.manifest_run_tag(written, runs), "C&C_Z.mix")
            self.assertIsNone(rr.manifest_run_tag(cleared, runs))
            self.assertIsNone(rr.manifest_run_tag(unknown, runs))

    def test_merge_caps_at_max_entries(self):
        text = self.H + "\n" + "".join(f"ffp {i:x}\n" for i in range(rr.MANIFEST_MAX_ENTRIES + 5))
        self.assertEqual(len(rr.merge_manifests([text]).splitlines()), rr.MANIFEST_MAX_ENTRIES + 1)

    def test_manifest_ini_overrides_and_adds_keys(self):
        base = "[Options]\r\nHDR=1\r\nUpscaler=1\r\nGrass=1\r\n"
        out = rr.manifest_ini(base, {"HDR": "0", "Water": "0"})
        self.assertIn("HDR=0", out)
        self.assertNotIn("HDR=1", out)
        self.assertIn("Upscaler=1", out)
        self.assertIn("Water=0", out)
        self.assertTrue(out.startswith("[Options]"))

    def test_manifest_ini_sets_keys_of_other_sections(self):
        # "Section/Key" (the section may hold a slash itself), a bare key is an [Options] one.
        base = "[Options]\r\nHDR=1\r\n[System]\r\nPrelitMode=0\r\nHDR=5\r\n"
        self.assertEqual(rr.manifest_ini(base, {"System/PrelitMode": "2", "HDR": "0"}).split(),
                         ["[Options]", "HDR=0", "[System]", "PrelitMode=2", "HDR=5"])
        self.assertEqual(rr.manifest_ini("[Options]\r\nHDR=1\r\n", {"System/PrelitMode": "2", "Water": "0", "A/B/C": "1"}).split(),
                         ["[Options]", "HDR=1", "Water=0", "[System]", "PrelitMode=2", "[A/B]", "C=1"])

    def test_default_combos_draw_lightmapped_surfaces(self):
        # The setup's INI has no PrelitMode (multi-pass then); the menu and WWConfig set 2: with RT, with the RT options off
        # and on a GPU without ray queries.
        lightmapped = [c for c in map(rr.parse_combo, rr.MANIFEST_COMBOS) if c.get("System/PrelitMode") == "2"]
        self.assertEqual(sorted((c.get("RayTracedRelight", "1"), c.get("OPENW3D_RT", "1")) for c in lightmapped),
                         [("0", "1"), ("1", "0"), ("1", "1")])

    def test_extend_manifest_keeps_the_old_list_and_appends_new_entries(self):
        old = f"{self.H}\ntraces 9\nffp 1 @ A.mix:0\n"
        new = f"{self.H}\nffp 2\nffp 1 @ A.mix:4 B.mix:1\n"
        self.assertEqual(rr.extend_manifest(old, new), f"{self.H}\ntraces 9\nffp 1 @ A.mix:0\nffp 2\n")
        with self.assertRaises(rr.ToolError):
            rr.extend_manifest(old, "OpenW3D pipeline manifest 2\nffp 1\n")

    def test_split_combo_sends_openw3d_names_to_the_environment(self):
        self.assertEqual(rr.split_combo({"HDR": "0", "OPENW3D_RT": "0"}), ({"HDR": "0"}, {"OPENW3D_RT": "0"}))
        self.assertEqual(rr.split_combo({}), ({}, {}))
        # The default combos cover a GPU without ray queries (Relit world's probe pipelines).
        self.assertIn({"OPENW3D_RT": "0"}, [rr.split_combo(rr.parse_combo(c))[1] for c in rr.MANIFEST_COMBOS])

    def test_parse_combo(self):
        self.assertEqual(rr.parse_combo(""), {})
        self.assertEqual(rr.parse_combo("HDR=0,Upscaler=0"), {"HDR": "0", "Upscaler": "0"})
        with self.assertRaises(rr.ToolError):
            rr.parse_combo("HDR")

    def test_manifest_runs_cover_every_map_and_combos_on_their_maps(self):
        runs = rr.manifest_runs(["A.mix", "B.mix", "C.mix"], ["", "HDR=0"], ["B.mix"], play=0)
        self.assertEqual([(r["map"], r["options"], r["play"]) for r in runs],
                         [("A.mix", {}, 0), ("B.mix", {}, 0), ("C.mix", {}, 0), ("B.mix", {"HDR": "0"}, 0)])
        self.assertEqual([r["tag"] for r in runs], ["A.mix", "B.mix", "C.mix", None])
        self.assertEqual(len({r["key"] for r in runs}), 4)
        for r in runs:
            rr.check_run_name(r["key"])

    def test_manifest_runs_add_a_play_run_per_map_with_the_first_combo(self):
        runs = rr.manifest_runs(["A.mix", "B.mix"], ["", "HDR=0"], ["B.mix"], play=15)
        self.assertEqual([(r["map"], r["options"], r["play"]) for r in runs],
                         [("A.mix", {}, 0), ("A.mix", {}, 15), ("B.mix", {}, 0), ("B.mix", {}, 15),
                          ("B.mix", {"HDR": "0"}, 0)])
        self.assertEqual([r["tag"] for r in runs], ["A.mix", "A.mix", "B.mix", "B.mix", None])
        self.assertEqual(len({r["key"] for r in runs}), 5)
        self.assertEqual(rr.manifest_game_args({"play": 15}), ["--capture-play", "15"])
        self.assertEqual(rr.manifest_game_args({"play": 0}), [])


class LockTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "x.lock"

    def tearDown(self):
        self.tmp.cleanup()

    def capture(self, owner="capture"):
        return rr.GameLock(self.path, owner, slots=2)

    def bench(self, owner="bench"):
        return rr.GameLock(self.path, owner)

    def test_lock_is_exclusive_and_reports_holder(self):
        with self.bench("first"):
            self.assertFalse(self.bench("second").try_acquire())
            self.assertIn("first", self.path.read_text())
            self.assertIn("first", self.bench("second").holder())
        second = self.bench("second")
        self.assertTrue(second.try_acquire())
        second.release()

    def test_two_captures_share_and_a_third_waits(self):
        with self.capture("a") as a, self.capture("b") as b:
            self.assertEqual((a.slot, b.slot), (0, 1))
            third = self.capture("c")
            self.assertFalse(third.try_acquire())
            self.assertIn("a", third.holder())
            self.assertIn("b", third.holder())
            a.release()
            self.assertTrue(third.try_acquire())
            self.assertEqual(third.slot, 0)
            third.release()

    def test_exclusive_waits_for_captures_and_keeps_them_out(self):
        with self.capture():
            self.assertFalse(self.bench().try_acquire())
        with self.bench():
            self.assertFalse(self.capture().try_acquire())
        # The failed tries left nothing locked.
        with self.capture() as a, self.capture() as b:
            self.assertEqual({a.slot, b.slot}, {0, 1})

    def test_plain_flock_on_the_file_is_exclusive(self):
        with open(self.path, "w") as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            self.assertFalse(self.capture().try_acquire())
            fcntl.flock(f, fcntl.LOCK_UN)
            with self.capture():
                with self.assertRaises(BlockingIOError):
                    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)

    def spawn(self, body):
        code = (f"import sys, time, fcntl; from pathlib import Path; sys.path.insert(0, {str(ROOT / 'tools/linux')!r})\n"
                f"import rrtest as rr\npath = Path({str(self.path)!r}); log = open({str(self.path) + '.log'!r}, 'a')\n"
                "def say(x):\n    log.write(x + '\\n'); log.flush()\n" + body)
        return subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.DEVNULL)

    def events(self):
        p = Path(str(self.path) + ".log")
        return p.read_text().split("\n")[:-1] if p.exists() else []

    def wait_for(self, check, seconds=15):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if check():
                return
            time.sleep(0.02)
        self.fail(f"timed out, events: {self.events()}")

    RUN = "with rr.GameLock(path, {name!r}, slots={slots}):\n    say('start {name}'); time.sleep({hold}); say('end {name}')\n"

    def test_fake_runs_bench_alone_captures_together(self):
        """Fake game runs in processes: two captures overlap; the bench that waits behind them starts after both ended,
        and the capture that comes after the bench starts after it."""
        procs = [self.spawn(self.RUN.format(name=n, slots=2, hold=1.5)) for n in ("c1", "c2")]
        self.wait_for(lambda: len(self.events()) == 2)
        self.assertEqual({e.split()[0] for e in self.events()}, {"start"})
        procs.append(self.spawn(self.RUN.format(name="bench", slots=None, hold=0.5)))
        self.wait_for(lambda: rr.flock_has_waiter(self.path))
        procs.append(self.spawn(self.RUN.format(name="c3", slots=2, hold=0.1)))
        for p in procs:
            self.assertEqual(p.wait(timeout=30), 0)
        ev = self.events()
        self.assertEqual(set(ev[2:4]), {"end c1", "end c2"})
        self.assertEqual(ev[4:], ["start bench", "end bench", "start c3", "end c3"])

    def test_plain_flock_waiter_is_not_starved(self):
        """A free slot is not taken while another capture runs and a plain `flock` command waits for the file."""
        with self.capture() as first:
            waiter = self.spawn("f = open(path, 'a'); fcntl.flock(f, fcntl.LOCK_EX); say('flock')\n")
            try:
                self.wait_for(lambda: rr.flock_has_waiter(self.path))
                self.assertFalse(self.capture().try_acquire())
                first.release()
                self.assertEqual(waiter.wait(timeout=15), 0)
            finally:
                waiter.kill()
                waiter.wait()
        self.assertEqual(self.events(), ["flock"])

    def test_killed_holder_frees_its_slot(self):
        for slots in (2, None):
            p = self.spawn(f"with rr.GameLock(path, 'dead', slots={slots}):\n    say('up'); time.sleep(60)\n")
            self.wait_for(lambda: "up" in self.events())
            p.kill()
            p.wait()
            Path(str(self.path) + ".log").unlink()
            with self.capture() as a, self.capture() as b:
                self.assertEqual((a.slot, b.slot), (0, 1))
            with self.bench():
                pass

    def test_error_in_the_run_frees_the_slot(self):
        with self.assertRaises(ValueError):
            with self.capture():
                raise ValueError
        with self.bench():
            pass

    def test_what_runs_alone(self):
        self.assertFalse(rr.measures_time({"OPENW3D_RT": "0"}, ["--capture-preroll", "90"]))
        self.assertFalse(rr.measures_time({"OPENW3D_PERF_LOG": "0", "OPENW3D_RT_PROFILE": ""}, []))
        self.assertTrue(rr.measures_time({"OPENW3D_PERF_LOG": "1"}, []))
        self.assertTrue(rr.measures_time({"OPENW3D_RT_PROFILE": "2"}, []))
        self.assertTrue(rr.measures_time({"OPENW3D_CAPTURE_RECORD": "0 10 60"}, []))
        self.assertTrue(rr.measures_time({}, ["--capture-play", "15"]))


class SlotFolderTests(unittest.TestCase):
    """The second slot's prefix and game folder, made from a small stand-in of the installed one."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        self.compat = root / "compatdata/1"
        self.game = self.compat / "pfx/drive_c/Programs/Game"
        files = {"renegade_a.exe": "a", "renegade_b.exe": "b", "lib.dll": "dll", "openw3d.ini": "[Options]\nA=1\n",
                 "own.ini": "x", "_vulkan.log": "other run", "sysinfo.txt": "s", "rrtest_views_z.txt": "z",
                 "rrtest_ini_z.ini": "staged ini", "rrtest_other/a.tga": "t", "fonts/f.ttf": "f",
                 "Data/always.dat": "dat", "Data/M01.mix": "mix", "Data/svrcfg.ini": "cfg", "Data/HD/t.dds": "dds",
                 "Data/Cache/relit/m.probes": "p", "Data/config/CONFIG.DAT": "c", "Data/save/savegame01.sav": "sav", "GameRes.dat": "written by the game"}
        for name, text in files.items():
            p = self.game / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(text)
            os.utime(p, (1e9, 1e9))
        (self.compat / "version").write_text("v")
        (self.compat / "pfx/system.reg").write_text("reg")
        nrm = self.compat / "pfx/drive_c/Local/OpenW3D/nrm"
        nrm.mkdir(parents=True)
        (nrm / "1.bin").write_text("n")
        (self.compat / "pfx/dosdevices").mkdir()
        (self.compat / "pfx/dosdevices/c:").symlink_to("../drive_c")
        self.cfg = rr.argparse.Namespace(compat_data=self.compat, game_dir=self.game, slot_dir=root / "slots", tree=ROOT)

    def tearDown(self):
        self.tmp.cleanup()

    def slot(self, n=1, exe="renegade_a.exe"):
        return rr.slot_config(self.cfg, n, exe)

    def test_slot_0_is_the_installed_game(self):
        self.assertIs(self.slot(0), self.cfg)
        self.assertFalse(self.cfg.slot_dir.exists())

    def test_slot_1_is_its_own_prefix_and_folder(self):
        s = self.slot()
        self.assertNotEqual(s.compat_data, self.compat)
        self.assertEqual(s.game_dir.relative_to(s.compat_data), self.game.relative_to(self.compat))
        self.assertEqual(os.readlink(s.compat_data / "pfx/dosdevices/c:"), "../drive_c")
        self.assertEqual((s.compat_data / "pfx/system.reg").read_text(), "reg")
        names = sorted(p.name for p in s.game_dir.iterdir())
        self.assertEqual(names, ["Data", "GameRes.dat", "fonts", "lib.dll", "openw3d.ini", "own.ini", "renegade_a.exe",
                                 "rrtest_ini_z.ini", "sysinfo.txt"])
        self.assertEqual((s.game_dir / "Data/HD/t.dds").read_text(), "dds")
        self.assertEqual((s.game_dir / "Data/save/savegame01.sav").read_text(), "sav")
        self.assertTrue(os.path.samefile(s.game_dir / "Data/always.dat", self.game / "Data/always.dat"))

    def test_nothing_the_game_writes_is_shared(self):
        s = self.slot()
        before = {p: p.read_text() for p in self.compat.rglob("*") if p.is_file()}
        for rel in ("openw3d.ini", "own.ini", "GameRes.dat", "sysinfo.txt", "Data/svrcfg.ini", "Data/config/CONFIG.DAT",
                    "Data/save/savegame01.sav", "Data/Cache/relit/m.probes", "_vulkan.log", "Data/save/new.sav",
                    "Data/Cache/relit/new.probes"):
            (s.game_dir / rel).write_text("slot 1 wrote this")
        (s.compat_data / "pfx/system.reg").write_text("slot 1 wrote this")
        self.assertEqual(before, {p: p.read_text() for p in self.compat.rglob("*") if p.is_file()})

    def test_next_run_starts_from_the_installed_state(self):
        s = self.slot()
        (s.game_dir / "openw3d.ini").write_text("changed by a run")
        (s.game_dir / "_vulkan.log").write_text("left")
        (s.game_dir / "Data/left.w3d").write_text("left")
        (s.game_dir / "Data/save/left.sav").write_text("left")
        (s.game_dir / "Data/Cache/relit/own.probes").write_text("baked here")
        (s.game_dir / "rrtest_crashed").mkdir()
        (s.game_dir / "rrtest_crashed/a.tga").write_text("left")
        (self.game / "new.exe.tmp").write_text("exe v2")
        os.replace(self.game / "new.exe.tmp", self.game / "renegade_b.exe")   # as deploy does
        (self.game / "own.ini").unlink()
        s = self.slot(exe="renegade_b.exe")
        self.assertEqual((s.game_dir / "openw3d.ini").read_text(), "[Options]\nA=1\n")
        self.assertEqual((s.game_dir / "renegade_b.exe").read_text(), "exe v2")
        for gone in ("_vulkan.log", "Data/left.w3d", "Data/save/left.sav", "rrtest_crashed", "own.ini", "renegade_a.exe"):
            self.assertFalse((s.game_dir / gone).exists(), gone)
        self.assertTrue((s.game_dir / "Data/Cache/relit/own.probes").exists())   # its own cache stays warm
        self.assertEqual((self.game / "Data/HD/t.dds").read_text(), "dds")   # links are removed, never followed

    def test_files_another_run_staged_are_left_out(self):
        src = Path(self.tmp.name) / "stage"
        src.mkdir()
        (src / "rock.w3d").write_text("staged")
        staged = rr.stage_data_files(self.cfg, src)
        s = self.slot()
        self.assertFalse((s.game_dir / "Data/rock.w3d").exists())
        rr.unstage_data_files(staged)
        self.assertEqual([p.name for p in self.game.rglob("*") if "rock" in p.name or "staged" in p.name], [])

    def test_a_folder_the_tool_did_not_make_is_refused(self):
        folder = self.cfg.slot_dir / "1-1"
        folder.mkdir(parents=True)
        (folder / "mine.txt").write_text("mine")
        with self.assertRaises(rr.ToolError):
            self.slot()
        self.assertEqual([p.name for p in folder.iterdir()], ["mine.txt"])

    def test_copy_waits_for_a_file_that_is_being_written(self):
        src, dst = Path(self.tmp.name) / "live.ini", Path(self.tmp.name) / "copy.ini"
        src.write_text("")    # truncated by the other instance, content follows

        def finish():
            time.sleep(0.3)
            src.write_text("complete\n")
        t = threading.Thread(target=finish)
        t.start()
        rr.copy_settled(src, dst)
        t.join()
        self.assertEqual(dst.read_text(), "complete\n")

    def test_logs_and_new_files_of_a_run_are_stored(self):
        (self.game / "_old.log").write_text("old")
        os.utime(self.game / "_old.log", (1e9, 1e9))
        before = {p.name for p in self.game.iterdir()}
        start = time.time()
        (self.game / "_relit_probes.log").write_text("new")
        (self.game / "dump.pgm").write_text("d")
        (self.game / "openw3d.ini").write_text("rewritten")
        out = Path(self.tmp.name) / "out"
        rr.store_game_files(self.game, before, start, out)
        self.assertEqual(sorted(p.name for p in (out / "game_files").iterdir()), ["_relit_probes.log", "dump.pgm"])


def _gone(pid, wait_s=5.0):
    """True once pid no longer runs (absent or a zombie), polling up to wait_s."""
    deadline = time.monotonic() + wait_s
    while time.monotonic() < deadline:
        try:
            state = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0]
        except (FileNotFoundError, ProcessLookupError):
            return True
        if state in ("Z", "X"):
            return True
        time.sleep(0.05)
    return False


class GameProcessTests(unittest.TestCase):
    def _fake_proton(self, d, sub="files"):
        """A proton dir whose wineserver records its arguments and WINEPREFIX."""
        proton = Path(d) / "proton-x" / "proton"
        bin_dir = proton.parent / sub / "bin"
        bin_dir.mkdir(parents=True)
        log = Path(d) / "wineserver.log"
        ws = bin_dir / "wineserver"
        ws.write_text(f'#!/bin/sh\necho "$* $WINEPREFIX" >> "{log}"\n')
        ws.chmod(0o755)
        return proton, log

    def test_wineserver_for(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertIsNone(rr.wineserver_for(Path(d) / "proton"))
            proton, _ = self._fake_proton(d, sub="dist")
            self.assertEqual(rr.wineserver_for(proton), proton.parent / "dist" / "bin" / "wineserver")
            proton2, _ = self._fake_proton(Path(d) / "b")
            self.assertEqual(rr.wineserver_for(proton2), proton2.parent / "files" / "bin" / "wineserver")

    def test_exit_code_of_a_game_that_exits(self):
        with tempfile.TemporaryDirectory() as d:
            proton, log = self._fake_proton(d)
            code = rr.run_game_process(["sh", "-c", "exit 3"], d, dict(os.environ), 30, proton, Path(d) / "compat")
            self.assertEqual(code, 3)
            self.assertFalse(log.exists())

    def test_timeout_ends_the_launcher_its_children_and_the_prefix(self):
        with tempfile.TemporaryDirectory() as d:
            proton, log = self._fake_proton(d)
            pids = Path(d) / "pids"
            # The launcher starts a child that ignores SIGTERM, like a Wine process that does not quit.
            script = f"sh -c 'trap \"\" TERM; echo $$ > {pids}; while :; do sleep 0.1; done' & wait"
            start = time.monotonic()
            with self.assertRaises(rr.ToolError) as ctx:
                rr.run_game_process(["sh", "-c", script], d, dict(os.environ), 1, proton, Path(d) / "compat",
                                    grace=0.5)
            self.assertIn("did not exit within 1 s", str(ctx.exception))
            self.assertLess(time.monotonic() - start, 15)
            child = int(pids.read_text())
            self.assertTrue(_gone(child), "the launcher's child still runs")
            self.assertEqual(log.read_text().split(), ["-k", str(Path(d) / "compat" / "pfx")])

    def test_interrupt_ends_the_game_too(self):
        with tempfile.TemporaryDirectory() as d:
            proton, log = self._fake_proton(d)
            real_wait = subprocess.Popen.wait
            calls = []

            def interrupted_wait(self, timeout=None):
                if not calls:
                    calls.append(self.pid)
                    raise KeyboardInterrupt
                return real_wait(self, timeout)

            subprocess.Popen.wait = interrupted_wait
            try:
                with self.assertRaises(KeyboardInterrupt):
                    rr.run_game_process(["sleep", "60"], d, dict(os.environ), 30, proton, Path(d) / "compat",
                                        grace=0.5)
            finally:
                subprocess.Popen.wait = real_wait
            self.assertTrue(_gone(calls[0]))
            self.assertTrue(log.exists())


class DeployTests(unittest.TestCase):
    def test_deploy_copies_exe_and_stubs_but_never_renegade_exe(self):
        with tempfile.TemporaryDirectory() as d:
            build = Path(d) / "build"
            game = Path(d) / "game"
            build.mkdir()
            game.mkdir()
            (build / "renegade.exe").write_bytes(b"new")
            (build / "binkw32.dll").write_bytes(b"bink")
            (build / "mss32.dll").write_bytes(b"mss")
            (build / "scripts.dll").write_bytes(b"scripts-new")
            (game / "renegade.exe").write_bytes(b"installed")
            (game / "scripts.dll").write_bytes(b"scripts-installed")
            rr.deploy_files(build, game, "renegade_xwin.exe")
            self.assertEqual((game / "renegade_xwin.exe").read_bytes(), b"new")
            self.assertEqual((game / "binkw32.dll").read_bytes(), b"bink")
            self.assertEqual((game / "mss32.dll").read_bytes(), b"mss")
            self.assertEqual((game / "renegade.exe").read_bytes(), b"installed")
            self.assertEqual((game / "scripts.dll").read_bytes(), b"scripts-installed")
            with self.assertRaises(rr.ToolError):
                rr.deploy_files(build, game, "renegade.exe")

    def test_deploy_adds_vendor_dlls_only_when_missing(self):
        with tempfile.TemporaryDirectory() as d:
            build, game, sdk = Path(d) / "build", Path(d) / "game", Path(d) / "sdk"
            for p in (build, game, sdk):
                p.mkdir()
            (build / "renegade.exe").write_bytes(b"new")
            (sdk / "amd_fidelityfx_loader_vk.dll").write_bytes(b"loader")
            (sdk / "amd_fidelityfx_upscaler_vk.dll").write_bytes(b"upscaler")
            (game / "amd_fidelityfx_upscaler_vk.dll").write_bytes(b"player's own")
            written = rr.deploy_files(build, game, "renegade_xwin.exe",
                                      [sdk / "amd_fidelityfx_loader_vk.dll", sdk / "amd_fidelityfx_upscaler_vk.dll"])
            self.assertIn("amd_fidelityfx_loader_vk.dll", written)
            self.assertNotIn("amd_fidelityfx_upscaler_vk.dll", written)
            self.assertEqual((game / "amd_fidelityfx_loader_vk.dll").read_bytes(), b"loader")
            self.assertEqual((game / "amd_fidelityfx_upscaler_vk.dll").read_bytes(), b"player's own")
            (build / "scripts.dll").write_bytes(b"x")
            with self.assertRaises(rr.ToolError):
                rr.deploy_files(build, game, "renegade_xwin.exe", [build / "scripts.dll"])

    def test_deploy_adds_the_hud_font(self):
        with tempfile.TemporaryDirectory() as d:
            build, game, fonts = Path(d) / "build", Path(d) / "game", Path(d) / "fonts"
            for p in (build, game, fonts):
                p.mkdir()
            (build / "renegade.exe").write_bytes(b"new")
            (fonts / "ShareTechMono-Regular.ttf").write_bytes(b"ttf")
            written = rr.deploy_files(build, game, "renegade_xwin.exe", font_dir=fonts)
            self.assertIn("fonts/ShareTechMono-Regular.ttf", written)
            self.assertEqual((game / "fonts" / "ShareTechMono-Regular.ttf").read_bytes(), b"ttf")
            # Same content: not written again.
            written = rr.deploy_files(build, game, "renegade_xwin.exe", font_dir=fonts)
            self.assertNotIn("fonts/ShareTechMono-Regular.ttf", written)


EXPORTS_TEXT = """File: x/swresample-7.dll
Format: COFF-x86-64
Export {
  Ordinal: 1
  Name: swr_alloc
  RVA: 0xAEF0
}
Export {
  Ordinal: 2
  Name: some_table
  RVA: 0x19010
}
"""

SECTIONS_TEXT = """Sections [
  Section {
    Number: 1
    Name: .text (2E 74 65 78 74 00 00 00)
    VirtualSize: 0x17178
    VirtualAddress: 0x1000
    Characteristics [ (0x60000020)
      IMAGE_SCN_CNT_CODE (0x20)
      IMAGE_SCN_MEM_EXECUTE (0x20000000)
      IMAGE_SCN_MEM_READ (0x40000000)
    ]
  }
  Section {
    Number: 2
    Name: .rdata (2E 72 64 61 74 61 00 00)
    VirtualSize: 0x6F00
    VirtualAddress: 0x19000
    Characteristics [ (0x40000040)
      IMAGE_SCN_CNT_INITIALIZED_DATA (0x40)
      IMAGE_SCN_MEM_READ (0x40000000)
    ]
  }
]
"""


class MediaSdkTests(unittest.TestCase):
    def test_parse_exports_and_executable_sections(self):
        self.assertEqual(rr.parse_coff_exports(EXPORTS_TEXT), [("swr_alloc", 0xAEF0), ("some_table", 0x19010)])
        self.assertEqual(rr.parse_exec_ranges(SECTIONS_TEXT), [(0x1000, 0x1000 + 0x17178)])

    def test_def_file_marks_data_exports(self):
        text = rr.make_def("swresample-7.dll", rr.parse_coff_exports(EXPORTS_TEXT), rr.parse_exec_ranges(SECTIONS_TEXT))
        self.assertEqual(text, "LIBRARY swresample-7.dll\nEXPORTS\n    swr_alloc\n    some_table DATA\n")

    def test_media_dlls_match_the_release(self):
        self.assertEqual(sorted(rr.MEDIA_DLLS.values()), sorted(
            ["avcodec-63.dll", "avformat-63.dll", "avutil-61.dll", "swresample-7.dll", "swscale-10.dll", "OpenAL32.dll"]))

    def test_cache_script_points_every_component_at_the_sdk(self):
        sdk = Path("/sdk")
        text = rr.media_cache_script(sdk)
        for comp, lib in (("AVCODEC", "avcodec"), ("AVFORMAT", "avformat"), ("AVUTIL", "avutil"),
                          ("SWSCALE", "swscale"), ("SWRESAMPLE", "swresample")):
            self.assertIn(f'set(FFmpeg_{comp}_INCLUDE_DIRS "/sdk/include" CACHE PATH "" FORCE)', text)
            self.assertIn(f'set(FFmpeg_{comp}_LIBRARY "/sdk/lib/{lib}.lib" CACHE FILEPATH "" FORCE)', text)
        self.assertIn('set(OPENAL_INCLUDE_DIR "/sdk/include" CACHE PATH "" FORCE)', text)
        self.assertIn('set(OPENAL_LIBRARY "/sdk/lib/OpenAL32.lib" CACHE FILEPATH "" FORCE)', text)
        self.assertIn('set(FFMPEG_USE_PKG_CONFIG OFF CACHE BOOL "" FORCE)', text)

    def test_configure_command_switches_media_options(self):
        tree, build, tc, inst = Path("/t"), Path("/t/b"), Path("/v/vcpkg.cmake"), Path("/i")
        plain = rr.configure_command(tree, build, tc, inst, None)
        self.assertIn("-DW3D_BUILD_OPTION_FFMPEG=OFF", plain)
        self.assertNotIn("-C", plain)
        media = rr.configure_command(tree, build, tc, inst, Path("/sdk"))
        self.assertNotIn("-DW3D_BUILD_OPTION_FFMPEG=OFF", media)
        for opt in ("-DW3D_BUILD_OPTION_FFMPEG=ON", "-DW3D_BUILD_OPTION_OPENAL=ON", "-DW3D_BUILD_OPTION_MILES=OFF"):
            self.assertIn(opt, media)
        self.assertEqual(media[media.index("-C") + 1], "/sdk/media-sdk.cmake")
        self.assertLess(media.index("-C"), media.index("-S"))

    def test_configure_command_switches_streamline(self):
        tree, build, tc, inst = Path("/t"), Path("/t/b"), Path("/v/vcpkg.cmake"), Path("/i")
        self.assertIn("-DW3D_STREAMLINE_DIR=", rr.configure_command(tree, build, tc, inst, None))
        self.assertIn("-DW3D_STREAMLINE_DIR=/sl", rr.configure_command(tree, build, tc, inst, None, Path("/sl")))

    def test_configure_command_switches_fidelityfx(self):
        tree, build, tc, inst = Path("/t"), Path("/t/b"), Path("/v/vcpkg.cmake"), Path("/i")
        self.assertIn("-DW3D_FIDELITYFX_DIR=", rr.configure_command(tree, build, tc, inst, None))
        cmd = rr.configure_command(tree, build, tc, inst, None, None, Path("/ffx"))
        self.assertIn("-DW3D_FIDELITYFX_DIR=/ffx", cmd)
        self.assertIn("-DW3D_STREAMLINE_DIR=", cmd)

    def test_cached_media_mode(self):
        self.assertIsNone(rr.cached_media_mode(None))
        self.assertTrue(rr.cached_media_mode("X:BOOL=1\nW3D_BUILD_OPTION_FFMPEG:BOOL=ON\n"))
        self.assertFalse(rr.cached_media_mode("W3D_BUILD_OPTION_FFMPEG:BOOL=OFF\n"))

    def test_generated_ffmpeg_headers(self):
        self.assertIn("#define AV_HAVE_BIGENDIAN 0", rr.AVCONFIG_H)
        self.assertIn("#define AV_HAVE_FAST_UNALIGNED 1", rr.AVCONFIG_H)
        self.assertIn('#define FFMPEG_VERSION "n9.1"', rr.ffversion_h("n9.1"))


def make_tar(path, files):
    """files: {member name: bytes}; written as a gzip tarball like GitHub's tag archives."""
    import io
    import tarfile
    with tarfile.open(path, "w:gz") as tar:
        for name, data in files.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))


class RunExeTests(unittest.TestCase):
    def test_installed_release_may_be_started_but_not_deployed(self):
        rr.check_run_exe("renegade.exe")
        rr.check_run_exe("renegade_xwin.exe")
        for bad in ("scripts.dll", "launcher.exe", "../renegade.exe", "game.exe"):
            with self.assertRaises(rr.ToolError):
                rr.check_run_exe(bad)
        with self.assertRaises(rr.ToolError):
            rr.check_deploy_name("renegade.exe")


class StreamlineTests(unittest.TestCase):
    def test_cmake_args_only_when_headers_present(self):
        with tempfile.TemporaryDirectory() as d:
            sdk = Path(d) / "sl"
            self.assertEqual(rr.streamline_cmake_args(sdk), [])
            (sdk / "include").mkdir(parents=True)
            (sdk / "include" / "sl.h").write_text("")
            self.assertEqual(rr.streamline_cmake_args(sdk), [f"-DW3D_STREAMLINE_DIR={sdk}"])

    def test_cmake_cache_value(self):
        text = "// comment\nW3D_STREAMLINE_DIR:PATH=/x/sl\nW3D_FIDELITYFX_DIR:PATH=\nOTHER:BOOL=ON\n"
        self.assertEqual(rr.cmake_cache_value(text, "W3D_STREAMLINE_DIR"), "/x/sl")
        self.assertEqual(rr.cmake_cache_value(text, "W3D_FIDELITYFX_DIR"), "")
        self.assertIsNone(rr.cmake_cache_value(text, "MISSING"))

    def test_extract_keeps_headers_and_licenses_only(self):
        with tempfile.TemporaryDirectory() as d:
            tgz = Path(d) / "sl.tgz"
            make_tar(tgz, {
                "Streamline-2.14.16/include/sl.h": b"sl",
                "Streamline-2.14.16/include/sl_dlss.h": b"dlss",
                "Streamline-2.14.16/license.txt": b"lic",
                "Streamline-2.14.16/3rd-party-licenses.md": b"3rd",
                "Streamline-2.14.16/source/core/big.cpp": b"src",
            })
            dest = Path(d) / "out"
            rr.extract_streamline(tgz, dest)
            self.assertEqual((dest / "include" / "sl.h").read_bytes(), b"sl")
            self.assertEqual((dest / "include" / "sl_dlss.h").read_bytes(), b"dlss")
            self.assertEqual((dest / "license.txt").read_bytes(), b"lic")
            self.assertTrue((dest / "3rd-party-licenses.md").exists())
            self.assertFalse((dest / "source").exists())

    def test_extract_refuses_path_traversal(self):
        with tempfile.TemporaryDirectory() as d:
            tgz = Path(d) / "bad.tgz"
            make_tar(tgz, {"Streamline-2.14.16/include/../../../evil.h": b"x",
                           "Streamline-2.14.16/include/sl.h": b"sl"})
            with self.assertRaises(rr.ToolError):
                rr.extract_streamline(tgz, Path(d) / "out")
            self.assertFalse((Path(d) / "evil.h").exists())

    def test_extract_without_sl_h_fails(self):
        with tempfile.TemporaryDirectory() as d:
            tgz = Path(d) / "empty.tgz"
            make_tar(tgz, {"Streamline-2.14.16/README.md": b"x"})
            with self.assertRaises(rr.ToolError):
                rr.extract_streamline(tgz, Path(d) / "out")



class FidelityFXTests(unittest.TestCase):
    def test_cmake_args_only_when_headers_present(self):
        with tempfile.TemporaryDirectory() as d:
            sdk = Path(d) / "ffx"
            self.assertEqual(rr.fidelityfx_cmake_args(sdk), [])
            inc = sdk / "Kits/FidelityFX/api/include"
            inc.mkdir(parents=True)
            (inc / "ffx_api.h").write_text("")
            self.assertEqual(rr.fidelityfx_cmake_args(sdk), [f"-DW3D_FIDELITYFX_DIR={sdk}"])

    def test_pinned_files_cover_what_vk_fsr_includes(self):
        rels = {rel for rel, _ in rr.FIDELITYFX_FILES}
        for rel in ("Kits/FidelityFX/api/include/ffx_api.h", "Kits/FidelityFX/api/include/ffx_api_loader.h",
                    "Kits/FidelityFX/api/include/ffx_api_types.h", "Kits/FidelityFX/api/include/vk/ffx_api_vk.h",
                    "Kits/FidelityFX/upscalers/include/ffx_upscale.h", "Kits/FidelityFX/docs/license.md"):
            self.assertIn(rel, rels)
        self.assertEqual(set(rr.FIDELITYFX_DLLS), {"amd_fidelityfx_loader_vk.dll", "amd_fidelityfx_upscaler_vk.dll"})
        for _, sha in list(rr.FIDELITYFX_FILES) + list(rr.FIDELITYFX_DLLS.items()):
            self.assertRegex(sha, r"^[0-9a-f]{64}$")

    def test_fetch_puts_headers_and_dlls_in_place(self):
        seen = []

        def fake_download(url, sha, dest):
            seen.append(url)
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_text(url)
            return dest

        with tempfile.TemporaryDirectory() as d:
            dest = Path(d) / "ffx"
            (dest / "stale").mkdir(parents=True)
            rr.fetch_fidelityfx(dest, fake_download)
            self.assertTrue(rr.fidelityfx_cmake_args(dest))
            self.assertFalse((dest / "stale").exists())
            self.assertTrue(all(u.startswith(rr.FIDELITYFX_BASE) for u in seen))
            self.assertEqual(len(seen), len(rr.FIDELITYFX_FILES) + len(rr.FIDELITYFX_DLLS))
            self.assertEqual([p.name for p in rr.fidelityfx_dlls(dest)], sorted(rr.FIDELITYFX_DLLS))
            self.assertTrue(str((dest / "bin" / "amd_fidelityfx_loader_vk.dll").read_text())
                            .endswith("signedbin/amd_fidelityfx_loader_vk.dll"))

    def test_failed_fetch_keeps_the_old_sdk(self):
        def failing(url, sha, dest):
            raise rr.ToolError("sha mismatch")

        with tempfile.TemporaryDirectory() as d:
            dest = Path(d) / "ffx"
            dest.mkdir()
            (dest / "old.h").write_text("old")
            with self.assertRaises(rr.ToolError):
                rr.fetch_fidelityfx(dest, failing)
            self.assertEqual((dest / "old.h").read_text(), "old")
            self.assertEqual(sorted(p.name for p in Path(d).iterdir()), ["ffx"])

    def test_dlls_only_when_all_present(self):
        with tempfile.TemporaryDirectory() as d:
            sdk = Path(d)
            (sdk / "bin").mkdir()
            (sdk / "bin" / "amd_fidelityfx_loader_vk.dll").write_bytes(b"x")
            self.assertEqual(rr.fidelityfx_dlls(sdk), [])


def write_views(path, names):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("# test views\n" + "".join(f"{n} 0 0 10 1 1 0\n" for n in names))


class FakeCfg:
    """Config stand-in: a temp game folder and results folder, the lock in the temp folder too."""

    def __init__(self, root, game_name="game"):
        self.tree = ROOT
        self.game_dir = Path(root) / game_name
        self.game_dir.mkdir(parents=True)
        self.results_dir = Path(root) / "results"
        self.lock_file = Path(root) / "x.lock"
        self.exe_name = "renegade_test.exe"
        self.locks = []
        self.shared = []

    def require_game(self):
        pass

    def lock(self, what, shared=False):
        self.locks.append(what)
        self.shared.append(shared)
        return rr.GameLock(self.lock_file, what, slots=2 if shared else None)


def capture_args(name, **kw):
    import argparse
    ns = dict(name=name, env=[], map=rr.DEFAULT_MAP, exe=None, force=False, wrapper=None, game_args=[], views=None)
    ns.update(kw)
    return argparse.Namespace(**ns)


class VisualSetTests(unittest.TestCase):
    MANIFEST = ROOT / "tests/render/visual_set/visual_set.json"

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.saved_run_game = rr.run_game
        self.saved_rendiff = rr._rendiff
        self.runs = []

    def tearDown(self):
        rr.run_game = self.saved_run_game
        rr._rendiff = self.saved_rendiff
        self.tmp.cleanup()

    def fake_run_game(self, fail_maps=(), raise_error=False):
        def run(cfg, exe_name, game_args, extra_env, out_dir, timeout, wrapper=None):
            self.runs.append({"args": list(game_args), "env": dict(extra_env), "out": out_dir})
            views = []
            if "--capture-views" in game_args:
                staged = cfg.game_dir / game_args[game_args.index("--capture-views") + 1]
                self.runs[-1]["staged_text"] = staged.read_text()
                views = [l.split()[0] for l in staged.read_text().splitlines() if l and not l.startswith("#")]
            if raise_error:
                raise rr.ToolError("game did not exit")
            out_dir.mkdir(parents=True, exist_ok=True)
            if game_args[game_args.index("--capture-map") + 1] in fail_maps:
                return 1
            for v in views:
                (out_dir / f"{v}.tga").write_bytes(b"x")
            (out_dir / "capture.txt").write_text("result OK\n")
            return 0
        return run

    def write_manifest(self, keys):
        folder = self.root / "set"
        entries = []
        for key in keys:
            write_views(folder / f"{key}.views", [f"{key}_v{i}" for i in range(6)])
            entries.append({"key": key, "map": f"C&C_{key}.mix", "views": f"{key}.views", "note": key})
        folder.mkdir(exist_ok=True)
        (folder / "visual_set.json").write_text(__import__("json").dumps({"entries": entries}))
        return folder / "visual_set.json"

    def test_load_visual_set_checked_in_manifest(self):
        entries = rr.load_visual_set(self.MANIFEST)
        self.assertEqual([e["key"] for e in entries], ["islands", "field", "snow", "interior", "effects", "firing", "rain", "waterfall", "geo_islands", "geo_field", "geo_snow", "geo_vehicles", "geo_vehicles_day", "dolly_wire", "dolly_grass", "dolly_vehicle", "readability_day", "readability_night", "readability_night_far", "readability_smoke", "impacts_concrete", "impacts_metal", "impacts_water", "impacts_water_night", "tiberium", "effects_day", "effects_sun", "rain_overcast", "rain_overcast_seq", "interior_more", "interior_power", "surface_close", "surface_close_field", "surface_close_snow", "surface_dolly"])
        for e in entries:
            n = rr.expected_images(e)
            self.assertTrue(2 <= n <= 32, f"{e['key']}: {n} images")
            self.assertTrue(e["note"], f"{e['key']}: no note")
            self.assertTrue(e["map"].endswith(".mix"))

    def test_expected_images_sequence_with_late_frame(self):
        views = self.root / "one.views"
        write_views(views, ["a", "b"])
        e = {"key": "k", "map": "m.mix", "views": views, "env": {}}
        self.assertEqual(rr.expected_images(e), 2)
        e["env"] = {"OPENW3D_CAPTURE_SEQUENCE": "50 12 1"}
        self.assertEqual(rr.expected_images(e), 12)
        e["env"] = {"OPENW3D_CAPTURE_SEQUENCE": "50 12 1 60"}
        self.assertEqual(rr.expected_images(e), 13)
        e["env"] = {"OPENW3D_CAPTURE_SEQUENCE": "50 12 1 0"}
        self.assertEqual(rr.expected_images(e), 12)

    def test_load_visual_set_rejects_missing_views_file(self):
        folder = self.root / "set"
        folder.mkdir()
        (folder / "visual_set.json").write_text('{"entries": [{"key": "islands", "map": "C&C_Islands.mix", "views": "nope.views"}]}')
        with self.assertRaises(rr.ToolError):
            rr.load_visual_set(folder / "visual_set.json")

    def test_load_visual_set_rejects_empty_views_and_unknown_field(self):
        folder = self.root / "set"
        folder.mkdir()
        (folder / "e.views").write_text("# nothing\n")
        (folder / "visual_set.json").write_text('{"entries": [{"key": "a", "map": "m.mix", "views": "e.views"}]}')
        with self.assertRaises(rr.ToolError):
            rr.load_visual_set(folder / "visual_set.json")
        write_views(folder / "f.views", ["a1"])
        (folder / "visual_set.json").write_text('{"entries": [{"key": "a", "map": "m.mix", "views": "f.views", "colour": 1}]}')
        with self.assertRaises(rr.ToolError):
            rr.load_visual_set(folder / "visual_set.json")

    def test_views_file_staged_in_game_dir(self):
        cfg = FakeCfg(self.root, "OpenW3D Renegade")
        src = self.root / "a&b c" / "my views.txt"
        write_views(src, ["v1", "v2"])
        name = rr.stage_views_file(cfg, src, "x")
        self.assertEqual(name, "rrtest_views_x.txt")
        self.assertNotIn(" ", name)
        self.assertNotIn("&", name)
        self.assertEqual((cfg.game_dir / name).read_text(), src.read_text())

    def test_views_file_removed_after_failed_run(self):
        cfg = FakeCfg(self.root)
        src = self.root / "v.views"
        write_views(src, ["fresh"])
        stale = cfg.game_dir / "rrtest_views_t1.txt"
        stale.write_text("stale 0 0 0 1 1 1\n")
        rr.run_game = self.fake_run_game(raise_error=True)
        with self.assertRaises(rr.ToolError):
            rr.cmd_capture(cfg, capture_args("t1", views=str(src)))
        self.assertEqual(self.runs[0]["staged_text"], src.read_text())
        self.assertFalse(stale.exists())

    def test_capture_views_passes_staged_name(self):
        cfg = FakeCfg(self.root)
        src = self.root / "v.views"
        write_views(src, ["a", "b"])
        rr.run_game = self.fake_run_game()
        self.assertEqual(rr.cmd_capture(cfg, capture_args("t2", views=str(src))), 0)
        args = self.runs[0]["args"]
        self.assertEqual(args[args.index("--capture-views") + 1], "rrtest_views_t2.txt")
        self.assertEqual(sorted(p.name for p in (cfg.results_dir / "t2").glob("*.tga")), ["a.tga", "b.tga"])
        self.assertFalse((cfg.game_dir / "rrtest_views_t2.txt").exists())

    def test_bench_views_adds_capture_views(self):
        cfg = FakeCfg(self.root)
        src = self.root / "v.views"
        write_views(src, ["a"])
        captured = {}

        def run(cfg_, exe_name, game_args, extra_env, out_dir, timeout, wrapper=None):
            captured["args"] = list(game_args)
            captured["staged"] = (cfg_.game_dir / game_args[game_args.index("--capture-views") + 1]).exists()
            out_dir.mkdir(parents=True, exist_ok=True)
            (out_dir / "play.log").write_text("\n".join(play_line(i, 0.01) for i in range(200)) + "\n")
            return 0
        rr.run_game = run
        args = capture_args("b1", views=str(src), seconds=5, skip=10, no_retry=True)
        self.assertEqual(rr.cmd_bench(cfg, args), 0)
        a = captured["args"]
        self.assertEqual(a[a.index("--capture-views") + 1], "rrtest_views_b1.txt")
        self.assertTrue(captured["staged"])
        self.assertFalse((cfg.game_dir / "rrtest_views_b1.txt").exists())

    def bench_with_manifest(self, name, manifest):
        if not hasattr(self, "bench_cfg"):
            self.bench_cfg = FakeCfg(self.root)
        cfg = self.bench_cfg

        def run(cfg_, exe_name, game_args, extra_env, out_dir, timeout, wrapper=None):
            out_dir.mkdir(parents=True, exist_ok=True)
            (out_dir / "play.log").write_text("\n".join(play_line(i, 0.01) for i in range(200)) + "\n")
            if manifest is not None:
                (out_dir / "capture.txt").write_text(manifest)
            return 0
        rr.run_game = run
        code = rr.cmd_bench(cfg, capture_args(name, seconds=5, skip=10, no_retry=True))
        return code, json.loads((cfg.results_dir / name / "summary.json").read_text())

    def test_bench_flags_player_out_of_map(self):
        line = "error star out of the map at SETTLE frame 40: z -22.60 below the level floor -8.83"
        code, summary = self.bench_with_manifest("b_fall", f"map M05.mix\nresult FAILED\n{line}\n")
        self.assertEqual(code, 4)
        self.assertEqual(summary["star_out_of_map"], line)

    def test_bench_without_fall_is_ok(self):
        code, summary = self.bench_with_manifest("b_ok", "map C&C_Field.mix\nresult OK\nstar spawn 1 2 3 ground yes\n")
        self.assertEqual(code, 0)
        self.assertIsNone(summary["star_out_of_map"])
        code, summary = self.bench_with_manifest("b_none", None)
        self.assertEqual(code, 0)
        self.assertIsNone(summary["star_out_of_map"])

    def test_star_out_of_map_line(self):
        self.assertIsNone(rr.star_out_of_map(""))
        self.assertEqual(rr.star_out_of_map("result FAILED\nerror star out of the map at PLAY frame 3: z -1\n"),
                         "error star out of the map at PLAY frame 3: z -1")

    def stage_src(self, names=("veh_a.w3d", "rock_b.w3d")):
        src = self.root / "stage"
        src.mkdir()
        for n in names:
            (src / n).write_bytes(b"w3d " + n.encode())
        return src

    def test_staged_meshes_removed_after_failed_run(self):
        cfg = FakeCfg(self.root)
        (cfg.game_dir / "Data").mkdir()
        own = cfg.game_dir / "Data" / "player_own.w3d"
        own.write_bytes(b"mine")
        src = self.stage_src()
        seen = {}

        def run(cfg_, exe_name, game_args, extra_env, out_dir, timeout, wrapper=None):
            seen["files"] = sorted(p.name for p in (cfg_.game_dir / "Data").iterdir())
            raise rr.ToolError("game did not exit")
        rr.run_game = run
        with self.assertRaises(rr.ToolError):
            rr.cmd_capture(cfg, capture_args("st1", stage_dir=str(src)))
        self.assertEqual(seen["files"], ["player_own.w3d", "rock_b.w3d", "veh_a.w3d"])
        self.assertEqual(sorted(p.name for p in (cfg.game_dir / "Data").iterdir()), ["player_own.w3d"])
        self.assertEqual(own.read_bytes(), b"mine")

    def test_stage_dir_refuses_existing_file(self):
        cfg = FakeCfg(self.root)
        (cfg.game_dir / "Data").mkdir()
        own = cfg.game_dir / "Data" / "rock_b.w3d"
        own.write_bytes(b"mine")
        src = self.stage_src()
        rr.run_game = self.fake_run_game()
        with self.assertRaises(rr.ToolError):
            rr.cmd_capture(cfg, capture_args("st2", stage_dir=str(src)))
        self.assertEqual(self.runs, [])
        self.assertEqual(own.read_bytes(), b"mine")
        self.assertFalse((cfg.game_dir / "Data" / "veh_a.w3d").exists())

    def test_stage_dir_capture_set_and_bench(self):
        cfg = FakeCfg(self.root)
        (cfg.game_dir / "Data").mkdir()
        src = self.stage_src()
        manifest = self.write_manifest(["islands", "field"])
        ok_run = self.fake_run_game()
        staged = []

        def run(cfg_, *a, **kw):
            staged.append((cfg_.game_dir / "Data" / "veh_a.w3d").exists())
            if "--capture-play" in a[1]:
                a[3].mkdir(parents=True, exist_ok=True)
                (a[3] / "play.log").write_text("\n".join(play_line(i, 0.01) for i in range(200)) + "\n")
                return 0
            return ok_run(cfg_, *a, **kw)
        rr.run_game = run
        self.assertEqual(rr.cmd_capture_set(cfg, capture_args("st3", set=str(manifest), only=None, stage_dir=str(src))), 0)
        self.assertEqual(rr.cmd_bench(cfg, capture_args("st4", seconds=5, skip=10, no_retry=True, stage_dir=str(src))), 0)
        self.assertEqual(staged, [True, True, True])
        self.assertEqual(list((cfg.game_dir / "Data").iterdir()), [])
        parser = rr.build_parser()
        for cmd in (["capture", "x"], ["capture-set", "x"], ["bench", "x"]):
            self.assertEqual(parser.parse_args(cmd + ["--stage-dir", "d"]).stage_dir, "d")

    def test_capture_set_continues_after_failed_entry(self):
        cfg = FakeCfg(self.root)
        manifest = self.write_manifest(["islands", "field", "snow"])
        rr.run_game = self.fake_run_game(fail_maps=("C&C_field.mix",))
        code = rr.cmd_capture_set(cfg, capture_args("s1", set=str(manifest), only=None))
        self.assertEqual(code, 1)
        self.assertEqual(len(self.runs), 3)
        data = __import__("json").loads((cfg.results_dir / "s1" / "set.json").read_text())
        self.assertTrue(data["entries"]["islands"]["ok"])
        self.assertFalse(data["entries"]["field"]["ok"])
        self.assertTrue(data["entries"]["snow"]["ok"])
        self.assertEqual(data["entries"]["snow"]["views"], 6)
        self.assertEqual(len(list((cfg.results_dir / "s1" / "snow").glob("*.tga"))), 6)
        self.assertEqual(cfg.shared, [True] * 3)      # beside a second capture
        self.assertEqual(len(cfg.locks), 3)   # the lock is held per entry, not for the whole set

    def test_which_captures_run_alone(self):
        cfg = FakeCfg(self.root)
        rr.run_game = self.fake_run_game()
        for i, kw in enumerate(({}, {"env": ["OPENW3D_PERF_LOG=1"]}, {"game_args": ["--capture-play", "5"]}, {"exclusive": True})):
            rr.cmd_capture(cfg, capture_args(f"x{i}", **kw))
        self.assertEqual(cfg.shared, [True, False, False, False])

    def test_capture_set_continues_after_tool_error(self):
        cfg = FakeCfg(self.root)
        manifest = self.write_manifest(["islands", "field"])
        calls = []
        ok_run = self.fake_run_game()

        def run(*a, **kw):
            calls.append(1)
            if len(calls) == 1:
                raise rr.ToolError("game did not exit within 600 s")
            return ok_run(*a, **kw)
        rr.run_game = run
        self.assertEqual(rr.cmd_capture_set(cfg, capture_args("s3", set=str(manifest), only=None)), 1)
        data = __import__("json").loads((cfg.results_dir / "s3" / "set.json").read_text())
        self.assertFalse(data["entries"]["islands"]["ok"])
        self.assertTrue(data["entries"]["field"]["ok"])
        self.assertEqual(list(cfg.game_dir.glob("rrtest_views_*")), [])

    def test_capture_set_only(self):
        cfg = FakeCfg(self.root)
        manifest = self.write_manifest(["islands", "field", "snow"])
        rr.run_game = self.fake_run_game()
        code = rr.cmd_capture_set(cfg, capture_args("s2", set=str(manifest), only=["islands"], env=["A=1"]))
        self.assertEqual(code, 0)
        self.assertEqual(len(self.runs), 1)
        self.assertEqual(self.runs[0]["env"], {"A": "1"})
        with self.assertRaises(rr.ToolError):
            rr.cmd_capture_set(cfg, capture_args("s2b", set=str(manifest), only=["nope"]))

    def test_capture_set_entry_env_under_cli_env(self):
        cfg = FakeCfg(self.root)
        folder = self.root / "set"
        write_views(folder / "a.views", ["a1"])
        (folder / "visual_set.json").write_text(
            '{"entries": [{"key": "a", "map": "m.mix", "views": "a.views", "env": {"X": "entry", "Y": "entry"}}]}')
        rr.run_game = self.fake_run_game()
        rr.cmd_capture_set(cfg, capture_args("s4", set=str(folder / "visual_set.json"), only=None, env=["Y=cli"]))
        self.assertEqual(self.runs[0]["env"], {"X": "entry", "Y": "cli"})

    def fake_rendiff(self, cfg, a, b, out):
        out.mkdir(parents=True, exist_ok=True)
        return [{"view": p.stem, "mean": 0.5, "changed_pct": 1.0, "psnr": 40.0, "max_diff": 20, "result": "pass"}
                for p in sorted(a.glob("*.tga"))]

    def make_set(self, cfg, name, layout):
        for key, views in layout.items():
            d = cfg.results_dir / name / key
            d.mkdir(parents=True)
            for v in views:
                (d / f"{v}.tga").write_bytes(b"x")

    def test_diff_set_reports_missing_entry(self):
        cfg = FakeCfg(self.root)
        self.make_set(cfg, "A", {"islands": ["i1", "i2"], "field": ["f1"]})
        self.make_set(cfg, "B", {"islands": ["i1", "i2"]})
        rr._rendiff = self.fake_rendiff
        args = capture_args("unused", a="A", b="B", noise=None, out=None)
        code = rr.cmd_diff_set(cfg, args)
        self.assertEqual(code, 1)
        text = (cfg.results_dir / "diffset_A_vs_B" / "summary.md").read_text()
        self.assertRegex(text, r"\| field \|[^\n]*missing")
        self.assertRegex(text, r"\| islands \| i1 \| 0\.500 \|")

    def test_diff_set_reports_view_only_in_candidate(self):
        cfg = FakeCfg(self.root)
        self.make_set(cfg, "A", {"islands": ["i1"]})
        self.make_set(cfg, "B", {"islands": ["i1", "i9"]})
        rr._rendiff = self.fake_rendiff
        code = rr.cmd_diff_set(cfg, capture_args("unused", a="A", b="B", noise=None, out=str(self.root / "o")))
        self.assertEqual(code, 1)
        self.assertRegex((self.root / "o" / "summary.md").read_text(), r"\| islands \| i9 \|[^\n]*missing")

    def test_diff_set_with_noise(self):
        cfg = FakeCfg(self.root)
        for n in ("A", "B", "C", "D"):
            self.make_set(cfg, n, {"islands": ["i1"]})
        rr._rendiff = self.fake_rendiff
        code = rr.cmd_diff_set(cfg, capture_args("unused", a="A", b="B", noise=["C", "D"], out=str(self.root / "o")))
        self.assertEqual(code, 0)
        self.assertRegex((self.root / "o" / "summary.md").read_text(), r"\| islands \| i1 \|[^\n]*\| no \|")


class LiveCheckTests(unittest.TestCase):
    NOISE = {"mean": 2.0, "changed_pct": 3.0}

    def test_live_verdict_match_within_noise(self):
        v = rr.live_verdict({"mean": 9.0, "changed_pct": 20.0}, {"mean": 2.8, "changed_pct": 4.5}, self.NOISE)
        self.assertTrue(v["match"])

    def test_live_verdict_mismatch(self):
        v = rr.live_verdict({"mean": 9.0, "changed_pct": 20.0}, {"mean": 3.5, "changed_pct": 4.5}, self.NOISE)
        self.assertFalse(v["match"])
        v = rr.live_verdict({"mean": 9.0, "changed_pct": 20.0}, {"mean": 2.8, "changed_pct": 5.5}, self.NOISE)
        self.assertFalse(v["match"])

    def test_live_verdict_match_grain_over_identical_fresh_pair(self):
        # fresh and fresh2 can come out bit-identical while separate runs differ by a uniform grain (~1.6/255 mean)
        zero = {"mean": 0.0, "changed_pct": 0.0}
        v = rr.live_verdict({"mean": 9.0, "changed_pct": 20.0}, {"mean": 1.6, "changed_pct": 0.01}, zero)
        self.assertTrue(v["match"])
        v = rr.live_verdict({"mean": 9.0, "changed_pct": 20.0}, {"mean": 2.5, "changed_pct": 0.01}, zero)
        self.assertFalse(v["match"])

    def test_live_verdict_visible(self):
        self.assertTrue(rr.live_verdict({"mean": 2.6, "changed_pct": 3.0}, {"mean": 2.0, "changed_pct": 3.0}, self.NOISE)["visible"])
        self.assertFalse(rr.live_verdict({"mean": 2.3, "changed_pct": 3.5}, {"mean": 2.0, "changed_pct": 3.0}, self.NOISE)["visible"])
        self.assertTrue(rr.live_verdict({"mean": 2.3, "changed_pct": 4.5}, {"mean": 2.0, "changed_pct": 3.0}, self.NOISE)["visible"])

    def test_leak_verdict(self):
        first = {"gpu_bytes": 1000000, "images": 50}
        self.assertFalse(rr.leak_verdict(first, {"gpu_bytes": 1005000, "images": 50}))
        self.assertTrue(rr.leak_verdict(first, {"gpu_bytes": 1020000, "images": 50}))
        self.assertTrue(rr.leak_verdict(first, {"gpu_bytes": 1000000, "images": 51}))
        self.assertFalse(rr.leak_verdict(first, {"gpu_bytes": 900000, "images": 40}))

    def test_live_check_env(self):
        envs = rr.live_check_envs("Hdr", "1", "0")
        self.assertEqual(sorted(envs), ["fresh", "fresh2", "old", "toggle"])
        self.assertEqual(envs["old"]["OPENW3D_TEST_OPTION_INIT"], "Hdr=0")
        self.assertNotIn("OPENW3D_TEST_OPTION", envs["old"])
        a = envs["toggle"]
        self.assertEqual(a["OPENW3D_TEST_OPTION"], "150 Hdr=1")
        self.assertEqual(a["OPENW3D_TEST_OPTION_INIT"], "Hdr=0")
        self.assertEqual(a["OPENW3D_CAPTURE_SEQUENCE"], "100 2 300")
        self.assertEqual(a["OPENW3D_VK_VALIDATION"], "1")
        self.assertEqual(a["OPENW3D_CAPTURE_SEQUENCE_VIEW"], "1")
        for name in ("fresh", "fresh2"):
            self.assertNotIn("OPENW3D_TEST_OPTION", envs[name])
            self.assertEqual(envs[name]["OPENW3D_TEST_OPTION_INIT"], "Hdr=1")
            self.assertEqual(envs[name]["OPENW3D_CAPTURE_SEQUENCE"], "100 2 300")

    def test_live_check_env_repeat(self):
        envs = rr.live_check_envs("Hdr", "1", "0", repeat=20)
        self.assertEqual(sorted(envs), ["toggle"])
        self.assertEqual(envs["toggle"]["OPENW3D_TEST_OPTION_REPEAT"], "20 60")
        # long enough for 20 flips every 60 frames after frame 150
        start, count, step = (int(x) for x in envs["toggle"]["OPENW3D_CAPTURE_SEQUENCE"].split())
        self.assertGreater(start + (count - 1) * step, 150 + 20 * 60)

    def test_leak_samples_skip_the_warm_up(self):
        a = [{"gpu_bytes": b, "images": i} for b, i in ((100, 5), (160, 9), (160, 9), (160, 9), (160, 9), (160, 9))]
        first, last = rr.leak_samples(a)
        self.assertIs(first, a[2])		# the first apply logs before resources made on demand exist
        self.assertIs(last, a[4])		# same option value as the first sample
        self.assertIsNone(rr.leak_samples(a[:3]))

    # Apply lines (gpu bytes, images) of two real 20-flip runs on islands_shadow_wall (td-765f8c): a Filmic control and
    # ShadowMaps. Both stay flat except a one-time scene step around flips 9-13 that has nothing to do with the option.
    CONTROL_FILMIC = [(963018256, 145)] * 8 + [(960441776, 125), (960324016, 125), (974345392, 130),
                                               (974489008, 134)] + [(974507184, 134)] * 9
    SHADOWMAPS = ([(962963200, 146), (904242944, 145)] * 4 + [(960389888, 126), (901551872, 125), (974293504, 131),
                  (915726080, 135)] + [(974464512, 136), (915744256, 135)] * 4 + [(974464512, 136)])

    @staticmethod
    def _applied(pairs):
        return [{"groups": 1, "failed": 0, "ms": 0.2, "gpu_bytes": b, "images": i} for b, i in pairs]

    def test_leak_check_ignores_a_one_time_scene_step(self):
        for pairs in (self.CONTROL_FILMIC, self.SHADOWMAPS):
            info = rr.leak_check(self._applied(pairs))
            self.assertFalse(info["leak"], info)
            self.assertEqual(info["round_trips"], 17)
            self.assertLessEqual(info["growing_round_trips"], 4)

    def test_leak_check_flags_steady_growth(self):
        pairs = [(1000000 + 4000 * n, 50 + n // 2) for n in range(21)]	# +0.4 % and one image per round trip
        info = rr.leak_check(self._applied(pairs))
        self.assertTrue(info["leak"], info)
        self.assertEqual(info["growing_round_trips"], 17)

    def test_leak_check_flags_growth_hidden_behind_a_step(self):
        pairs = [(p[0] + 2000000 * n, p[1] + n) for n, p in enumerate(self.CONTROL_FILMIC)]
        self.assertTrue(rr.leak_check(self._applied(pairs))["leak"])

    def test_leak_check_small_steady_growth_below_the_size_threshold(self):
        pairs = [(1000000 + 10 * n, 50) for n in range(21)]	# grows every round trip, but only 0.02 % in all
        self.assertFalse(rr.leak_check(self._applied(pairs))["leak"])

    def test_leak_check_too_few_applies(self):
        self.assertIsNone(rr.leak_check(self._applied([(1, 1)] * 4)))

    def test_parse_apply_lines(self):
        text = ("options: apply skipped\n"
                "options: applied groups 0x3 failed 0x0 in 12.5 ms, gpu bytes 1000, images 7\n"
                "noise\n"
                "options: applied groups 0x1 failed 0x2 in 3.0 ms, gpu bytes 1200, images 8\n")
        info = rr.parse_apply_lines(text)
        self.assertEqual(info["skipped"], 1)
        self.assertEqual(len(info["applied"]), 2)
        self.assertEqual(info["applied"][0], {"groups": 3, "failed": 0, "ms": 12.5, "gpu_bytes": 1000, "images": 7})
        self.assertEqual(info["applied"][1]["failed"], 2)

    def test_cmd_live_check_flow(self):
        import argparse
        saved = (rr.run_game, rr._rendiff)
        runs = []

        def run(cfg, exe_name, game_args, extra_env, out_dir, timeout, wrapper=None):
            runs.append({"args": list(game_args), "env": dict(extra_env)})
            ini = cfg.game_dir / extra_env["OPENW3D_CONFIG_INI"]
            self.assertEqual(ini.read_text(), "[Options]\nHdr=0\n")	# a private copy of the player's INI
            out_dir.mkdir(parents=True, exist_ok=True)
            (out_dir / "capture.txt").write_text("result OK\n")
            for i in range(2):
                (out_dir / f"seq_00{i}.tga").write_bytes(bytes([i]))
            if "OPENW3D_TEST_OPTION" in extra_env:
                (out_dir / "vulkan.log").write_text(
                    "options: applied groups 0x3 failed 0x0 in 40.0 ms, gpu bytes 100, images 5\n")
            return 0

        def fake_rendiff(cfg, a, b, out):
            mean = {"before_after": 9.0, "old_fresh": 9.0, "after_fresh": 2.2, "fresh_fresh2": 2.0}[out.name]
            return [{"view": "v", "mean": mean, "changed_pct": 3.0, "max_diff": 10}]

        try:
            rr.run_game, rr._rendiff = run, fake_rendiff
            with tempfile.TemporaryDirectory() as d:
                cfg = FakeCfg(d)
                (cfg.game_dir / "openw3d.ini").write_text("[Options]\nHdr=0\n")
                views = Path(d) / "x.views"
                write_views(views, ["v", "w"])
                args = argparse.Namespace(key="Hdr", value="1", from_value="0", map="M.mix", views=str(views), view="w",
                                          repeat=None, out=str(Path(d) / "out"), env=[], exe=None, force=False,
                                          wrapper=None, game_args=["--visual-defaults"])
                self.assertEqual(rr.cmd_live_check(cfg, args), 0)
                verdict = __import__("json").loads((Path(d) / "out" / "verdict.json").read_text())
                self.assertTrue(verdict["match"])
                self.assertTrue(verdict["visible"])
                self.assertEqual(verdict["validation_errors"], 0)
                self.assertEqual(verdict["apply_ms"], 40.0)
                self.assertEqual(len(runs), 4)
                self.assertTrue((Path(d) / "out" / "after.tga").exists())
                self.assertEqual((Path(d) / "out" / "view.views").read_text().split()[0], "w")
                # the private INI copies are gone, the player's INI untouched
                self.assertEqual(sorted(p.name for p in cfg.game_dir.glob("*.ini")), ["openw3d.ini"])
        finally:
            rr.run_game, rr._rendiff = saved

    def test_count_validation_errors(self):
        self.assertEqual(rr.count_validation_errors("a\nValidation Error: x\nb Validation Error y\n"), 2)


HOST_NET_LOG = """T 1000 map C&C_Islands.mix out 0 in 0
O 1500000078 S -129.30 30.76 0.05 100
T 2000 map C&C_Islands.mix out 592 in 200
O 1500000078 S -129.30 30.76 0.05 100
T 3000 map C&C_Islands.mix out 7736 in 916
O 1500000078 S -129.26 30.84 0.07 100
O 1500000176 S -78.17 -116.67 0.08 100
O 1500000183 V 59.53 -156.31 120.44 600
T 4000 map C&C_Islands.mix out 11728 in 900
O 1500000078 S -129.26 30.84 0.07 100
O 1500000176 S -78.17 -116.67 0.08 100
bad line
T 5000 map C&C_Islands.mix out 720 in 720
O 1500000078 S -129.26 30.84 0.07 100
"""


class LanCheckTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.saved_launch = rr.launch_lan_game
        self.saved_stop = rr.stop_game

    def tearDown(self):
        rr.launch_lan_game = self.saved_launch
        rr.stop_game = self.saved_stop
        self.tmp.cleanup()

    def test_parse_net_log(self):
        ticks = rr.parse_net_log(HOST_NET_LOG)
        self.assertEqual(len(ticks), 5)
        self.assertEqual(ticks[2], {"ms": 3000, "map": "C&C_Islands.mix", "out": 7736, "in": 916,
                                    "soldiers": 2, "vehicles": 1})
        self.assertEqual(ticks[3]["soldiers"], 2)
        self.assertEqual(ticks[4]["soldiers"], 1)
        self.assertEqual(rr.parse_net_log(""), [])

    def test_lan_presence_counts_ticks_with_every_player(self):
        p = rr.lan_presence(rr.parse_net_log(HOST_NET_LOG), players=2)
        self.assertEqual(p["ticks"], 5)
        self.assertEqual(p["ticks_with_all"], 2)
        self.assertEqual(p["longest_run"], 2)
        self.assertFalse(p["gap"])
        self.assertEqual(p["out_max"], 11728)

    def test_lan_presence_gap(self):
        text = HOST_NET_LOG + "T 6000 map C&C_Islands.mix out 1 in 1\nO 1 S 0 0 0 100\nO 2 S 0 0 0 100\n"
        p = rr.lan_presence(rr.parse_net_log(text), players=2)
        self.assertEqual(p["ticks_with_all"], 3)
        self.assertEqual(p["longest_run"], 2)
        self.assertTrue(p["gap"])
        self.assertEqual(rr.lan_presence([], players=2)["ticks_with_all"], 0)

    def test_windowed_ini_replaces_keys_in_render_device(self):
        text = "[Options]\nWidth=5\n[RenderDevice]\nWidth=3440\nHeight=1440\nWindowed=0\nBorderless=1\n[Sound]\nX=1\n"
        out = rr.windowed_ini(text, 1280, 720)
        self.assertIn("[Options]\nWidth=5\n", out)		# other sections untouched
        self.assertIn("[RenderDevice]\nWidth=1280\nHeight=720\nWindowed=1\nBorderless=0\n[Sound]", out)

    def test_windowed_ini_adds_missing_keys_and_section(self):
        out = rr.windowed_ini("[Options]\nA=1\n[RenderDevice]\nWidth=800\n\n[Sound]\nX=1\n", 1280, 720)
        self.assertIn("[RenderDevice]\nWidth=1280\nHeight=720\nWindowed=1\nBorderless=0\n", out)
        self.assertIn("[Sound]\nX=1", out)
        out = rr.windowed_ini("[Options]\nA=1\n", 640, 480)
        self.assertIn("[Options]\nA=1\n", out)
        self.assertIn("[RenderDevice]\nWidth=640\nHeight=480\nWindowed=1\nBorderless=0\n", out)
        self.assertIn("[RenderDevice]\nWidth=640", rr.windowed_ini("", 640, 480))

    def test_lan_client_env_with_option(self):
        env = rr.lan_client_env("127.0.0.1", 4848, "Hdr", "0", "1", 750, 1350, "300 6 300")
        self.assertEqual(env["OPENW3D_NET_TEST"], "join 127.0.0.1:4848")
        self.assertEqual(env["OPENW3D_NET_TEST_NAME"], "Client")
        self.assertEqual(env["OPENW3D_TEST_OPTION_INIT"], "Hdr=1")
        self.assertEqual(env["OPENW3D_TEST_OPTION"], "750 Hdr=0")
        self.assertEqual(env["OPENW3D_TEST_OPTION_THEN"], "1350 Hdr=1")
        self.assertEqual(env["OPENW3D_CAPTURE_SEQUENCE"], "300 6 300")

    def test_lan_client_env_without_option_or_back(self):
        env = rr.lan_client_env("127.0.0.1", 4848, None, None, None, 750, 1350, "300 6 300")
        for k in ("OPENW3D_TEST_OPTION_INIT", "OPENW3D_TEST_OPTION", "OPENW3D_TEST_OPTION_THEN"):
            self.assertNotIn(k, env)
        env = rr.lan_client_env("127.0.0.1", 4848, "Hdr", "0", "1", 750, None, "300 6 300")
        self.assertEqual(env["OPENW3D_TEST_OPTION"], "750 Hdr=0")
        self.assertNotIn("OPENW3D_TEST_OPTION_THEN", env)

    def test_second_game_plan(self):
        names = {"renegade_test.exe": True, "renegade.exe": True, "renegade_other.exe": True, "scripts.dll": True,
                 "openw3d.ini": True, "Data": False, "_vulkan.log": True, "net.log": True, "rrtest_x": False,
                 "always.dat": True}
        plan = rr.second_game_plan(names, "renegade_test.exe")
        self.assertEqual(plan["renegade_test.exe"], "copy")
        self.assertEqual(plan["scripts.dll"], "copy")
        self.assertEqual(plan["openw3d.ini"], "copy")
        self.assertEqual(plan["Data"], "link")
        self.assertEqual(plan["always.dat"], "link")
        for skipped in ("renegade.exe", "renegade_other.exe", "_vulkan.log", "net.log", "rrtest_x"):
            self.assertNotIn(skipped, plan)

    def make_game(self):
        cfg = FakeCfg(self.root)
        cfg.proton, cfg.compat_data = "proton", self.root / "pfx"
        g = cfg.game_dir
        (g / cfg.exe_name).write_bytes(b"exe")
        (g / "renegade.exe").write_bytes(b"release")
        (g / "scripts.dll").write_bytes(b"dll")
        (g / "openw3d.ini").write_text("[RenderDevice]\nWidth=3440\nWindowed=0\n")
        (g / "Data").mkdir()
        (g / "_vulkan.log").write_text("old")
        return cfg

    def test_make_second_game_dir_and_refuse_foreign_folder(self):
        cfg = self.make_game()
        b = rr.lan_second_dir(cfg)
        self.assertEqual(b.parent, cfg.game_dir.parent)
        rr.make_second_game_dir(cfg.game_dir, b, cfg.exe_name)
        self.assertTrue((b / cfg.exe_name).is_file() and not (b / cfg.exe_name).is_symlink())
        self.assertTrue((b / "Data").is_symlink())
        self.assertFalse((b / "renegade.exe").exists())
        self.assertFalse((b / "_vulkan.log").exists())
        self.assertTrue((b / rr.LAN_MARKER).exists())
        rr.make_second_game_dir(cfg.game_dir, b, cfg.exe_name)		# ours: replaced
        rr.remove_second_game_dir(b)
        self.assertFalse(b.exists())
        self.assertTrue((cfg.game_dir / "Data").is_dir())			# symlink target untouched
        b.mkdir()
        (b / "foreign").write_text("x")
        with self.assertRaises(rr.ToolError):
            rr.make_second_game_dir(cfg.game_dir, b, cfg.exe_name)
        with self.assertRaises(rr.ToolError):
            rr.remove_second_game_dir(b)
        self.assertTrue((b / "foreign").exists())

    def lan_args(self, **kw):
        import argparse
        ns = dict(name="t-lan", map="C&C_Islands.mix", option=None, from_value=None, back=True, change_frame=750, back_frame=1350,
                  sequence="300 6 300", join_delay=0.0, host_play=150, ip="127.0.0.1", port=4848, width=1280,
                  height=720, timeout=5.0, env=[], host_env=[], client_env=[], exe=None, force=False, game_args=[])
        ns.update(kw)
        return argparse.Namespace(**ns)

    def fake_launch(self, client_joins=True, client_hangs=False):
        launches = []

        class Proc:
            def __init__(self, code, hang):
                self.code, self.hang, self.pid = code, hang, 0

            def wait(self, timeout=None):
                if self.hang:
                    raise subprocess.TimeoutExpired("game", timeout)
                return self.code

        def launch(cfg, gdir, exe_name, game_args, env, log):
            role = "host" if env["OPENW3D_NET_TEST"] == "host" else "client"
            launches.append({"role": role, "dir": gdir, "args": list(game_args), "env": dict(env),
                             "ini": (gdir / env["OPENW3D_CONFIG_INI"]).read_text()})
            out = gdir / game_args[game_args.index("--capture-out") + 1]
            out.mkdir()
            (out / "capture.txt").write_text("result OK\n")
            if role == "host":
                (gdir / env["OPENW3D_NET_TEST_LOG"]).write_text(HOST_NET_LOG if client_joins else
                                              "T 1 map m out 0 in 0\nO 1 S 0 0 0 100\n")
                (gdir / "_vulkan.log").write_text("host log\n")
            else:
                for i in range(6):
                    (out / f"seq_{i:03d}.tga").write_bytes(b"x")
                (gdir / env["OPENW3D_NET_TEST_LOG"]).write_text("T 1 map m out 5 in 9\n")
                (gdir / "_vulkan.log").write_text(
                    "options: applied groups 0x483 failed 0x0 in 235.5 ms, gpu bytes 4, images 1\n"
                    "options: applied groups 0x483 failed 0x0 in 2.4 ms, gpu bytes 4, images 1\n")
            return Proc(0, client_hangs and role == "client")
        return launch, launches

    def test_cmd_lan_check_runs_host_then_client_and_cleans_up(self):
        cfg = self.make_game()
        rr.launch_lan_game, launches = self.fake_launch()
        code = rr.cmd_lan_check(cfg, self.lan_args(option="Hdr=0", from_value="1", game_args=["--foo"]))
        self.assertEqual(code, 0)
        self.assertEqual([l["role"] for l in launches], ["host", "client"])
        host, client = launches
        self.assertEqual(host["dir"], cfg.game_dir)
        self.assertEqual(client["dir"], rr.lan_second_dir(cfg))
        self.assertIn("--ip", host["args"])
        self.assertIn("--capture-play", host["args"])
        self.assertIn("--multi", client["args"])
        self.assertIn("--foo", client["args"])
        self.assertEqual(client["env"]["OPENW3D_TEST_OPTION_INIT"], "Hdr=1")
        self.assertEqual(client["env"]["OPENW3D_TEST_OPTION_THEN"], "1350 Hdr=1")
        for l in launches:
            self.assertEqual(l["env"]["OPENW3D_SECOND_INSTANCE"], "1")
            self.assertIn("Windowed=1", l["ini"])
        out = cfg.results_dir / "t-lan"
        self.assertTrue((out / "client" / "seq_005.tga").exists())
        self.assertTrue((out / "host" / "net.log").exists())
        self.assertTrue((out / "client" / "vulkan.log").exists())
        verdict = __import__("json").loads((out / "verdict.json").read_text())
        self.assertTrue(verdict["ok"])
        self.assertEqual(verdict["client_ticks_on_host"], 2)
        self.assertEqual(verdict["applies"], 2)
        self.assertEqual(verdict["client_images"], 6)
        # nothing left behind in the game folder, the player's INI unchanged, the second folder gone
        self.assertFalse(rr.lan_second_dir(cfg).exists())
        self.assertEqual(sorted(p.name for p in cfg.game_dir.iterdir()),
                         sorted([cfg.exe_name, "renegade.exe", "scripts.dll", "openw3d.ini", "Data",
                                 "_vulkan.log.before-rrtest"]))
        self.assertIn("Windowed=0", (cfg.game_dir / "openw3d.ini").read_text())
        self.assertEqual(len(cfg.locks), 1)

    def test_cmd_lan_check_fails_without_join(self):
        cfg = self.make_game()
        rr.launch_lan_game, _ = self.fake_launch(client_joins=False)
        self.assertEqual(rr.cmd_lan_check(cfg, self.lan_args()), 1)
        verdict = __import__("json").loads((cfg.results_dir / "t-lan" / "verdict.json").read_text())
        self.assertFalse(verdict["ok"])
        self.assertEqual(verdict["client_ticks_on_host"], 0)

    def test_cmd_lan_check_stops_a_hanging_client(self):
        cfg = self.make_game()
        rr.launch_lan_game, _ = self.fake_launch(client_hangs=True)
        stopped = []
        rr.stop_game = lambda proc, proton, compat, grace=10.0: stopped.append(proc)
        self.assertEqual(rr.cmd_lan_check(cfg, self.lan_args()), 1)
        self.assertEqual(len(stopped), 1)
        verdict = __import__("json").loads((cfg.results_dir / "t-lan" / "verdict.json").read_text())
        self.assertEqual(verdict["client_exit"], "timeout")
        self.assertFalse(rr.lan_second_dir(cfg).exists())

    def test_lan_check_parser(self):
        args = rr.build_parser().parse_args(["lan-check", "t-x", "--option", "Hdr=0", "--from", "1"])
        self.assertEqual(args.from_value, "1")
        self.assertEqual(args.option, "Hdr=0")
        self.assertEqual(args.map, "C&C_Islands.mix")
        self.assertTrue(args.back)
        args = rr.build_parser().parse_args(["lan-check", "t-x", "--no-back"])
        self.assertFalse(args.back)


if __name__ == "__main__":
    unittest.main()
