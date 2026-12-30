#!/usr/bin/env python3
"""Renegade Redux self-test tool for Linux: cross build, deploy, benchmark and image check via Proton.

Subcommands (run with `python -I tools/linux/rrtest.py <command> --help` for details):

  config                      print the resolved machine settings
  fetch-sdk [streamline|fsr]  download the Streamline headers (DLSS, Reflex) and the FidelityFX headers + DLLs (FSR)
  build [--media]             configure (if needed) and build renegade.exe in <tree>/build/xwin/game
  media-sdk                   generate the FFmpeg/OpenAL import libs + headers that build --media links against
  deploy                      copy this tree's renegade.exe into the game folder under its own name
  undeploy                    remove this tree's exe from the game folder again
  bench <name> [-- args]      timed --capture-play run, JSON summary in <results>/<name>/summary.json
  capture <name> [-- args]    the 8-view render capture into <results>/<name>/ (--views FILE for own views)
  capture-set <name>          every entry of the visual test set into <results>/<name>/<key>/
  diff <a> <b>                rendiff.py of two captures, plus max pixel diff; --noise <c> <d> for a noise reference
  diff-set <a> <b>            diff of two capture-set runs, one row per view in <out>/summary.md
  live-check <key> <value> --from <old>  change an option mid-run, compare with fresh starts (verdict.json)
  lan-check <name>            host + joining client on one machine, an option changed on the client (verdict.json)
  default-manifest <name>     capture runs of every map that make the shipped pipeline manifest
  compare <a> <b>             side-by-side table of two bench summaries

<tree> is the checkout this script lives in (main tree or a git worktree). Every game start holds a global
lock (flock on /tmp/renegade-test.lock by default). Two captures (capture, capture-set, default-manifest) may
run at once, the second from its own Proton prefix and game folder; bench, live-check, lan-check, deploy,
undeploy and captures that measure time or play in real time run alone (RRTEST_SLOTS=1: all do). The installed
renegade.exe, scripts.dll, bandtest.dll and openw3d.ini are never written.

Machine settings come from RRTEST_* environment variables, then from the INI file $RRTEST_CONFIG or
~/.config/renegade-redux/rrtest.ini (section [rrtest]), then from discovery. See docs/LINUX_CROSS_BUILD.md.

Pure standard library; run it with `python -I`.
"""
from __future__ import annotations

import argparse
import configparser
import copy
import datetime
import fcntl
import hashlib
import json
import math
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request
from pathlib import Path

DEFAULT_APP_ID = "2229890"
DEFAULT_MAP = "C&C_Field.mix"
DEFAULT_LOCK = "/tmp/renegade-test.lock"
GAME_SUBDIR = "pfx/drive_c/users/steamuser/AppData/Local/Programs/OpenW3D Renegade"
STUB_DLLS = ("binkw32.dll", "mss32.dll")
# Files of the installed game that the tool must never write or delete (compared case-insensitively).
PROTECTED = {"renegade.exe", "scripts.dll", "bandtest.dll", "openw3d.ini", "openw3d.ini.bench-backup",
             "binkw32.dll", "mss32.dll", "game.exe", "launcher.exe"}
BENCH_ENV = {"OPENW3D_PERF_LOG": "1", "OPENW3D_RT_PROFILE": "2", "OPENW3D_VSYNC": "0"}
VULKAN_LOG = "_vulkan.log"
RELEASE_EXE = "renegade.exe"   # may be started (--exe renegade.exe, for a release baseline), never written
RUN_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
# The fixed visual test set (capture-set, diff-set): manifest relative to the tree.
VISUAL_SET = "tests/render/visual_set/visual_set.json"
VISUAL_SET_FIELDS = {"key", "map", "views", "env", "note"}
# Streamline SDK matching the sl.*.dll the release ships (2.14.16). Only headers are needed at build time; the
# DLLs are loaded at run time from the game folder. The SDK is not committed (license): fetch-sdk caches it.
STREAMLINE_VERSION = "2.14.16"
STREAMLINE_URL = f"https://codeload.github.com/NVIDIA-RTX/Streamline/tar.gz/refs/tags/v{STREAMLINE_VERSION}"
STREAMLINE_FILES = ("license.txt", "3rd-party-licenses.md")
# FidelityFX SDK the setup downloads the FSR DLLs from (setup/installer/OpenW3D.iss, FsrBase). The SDK repo is ~340 MB,
# so fetch-sdk takes the few files needed from raw.githubusercontent.com, each pinned by sha256. Not committed (license).
FIDELITYFX_VERSION = "2.4.0"
FIDELITYFX_BASE = f"https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v{FIDELITYFX_VERSION}/"
FIDELITYFX_FILES = (
    ("Kits/FidelityFX/api/include/ffx_api.h", "4d9dcf243ef5efbf03340a02f16b51a22053243a22e8a9a0b3ce91c26982b4bf"),
    ("Kits/FidelityFX/api/include/ffx_api.hpp", "af441486342abfeb189c5672f3216a28446b582ad314ec4e754b81e20bb8a840"),
    ("Kits/FidelityFX/api/include/ffx_api_loader.h", "18d1901dbbc881e8131b91c65ad44bb3b4a1de6c31435d5b75236f16727ba80e"),
    ("Kits/FidelityFX/api/include/ffx_api_matrix_helpers.h",
     "f37055b1980562b75295ac0ee3f4b60dd314c8c2f21a41b7d71d9f9070858bd5"),
    ("Kits/FidelityFX/api/include/ffx_api_matrix_helpers.hpp",
     "8f671dadf9e1267dd8a51d224e11b27656ddb9da51ef9524a177b89114548737"),
    ("Kits/FidelityFX/api/include/ffx_api_types.h", "53f07c113a9ba493f297656e4481b6539aed0afc9f3cc8da682aa477d270c46c"),
    ("Kits/FidelityFX/api/include/vk/ffx_api_vk.h", "09ac1855bc4c2f711243d6982909385072ca3f8d30db44d1a82ee5bd637832ad"),
    ("Kits/FidelityFX/api/include/vk/ffx_api_vk.hpp", "7757c3ffa6b1e189bca5eec3b8c93aa8f802386642648a0dfeb8c2c52502e5ba"),
    ("Kits/FidelityFX/upscalers/include/ffx_upscale.h", "13091e7fe5fd9c82b1fb7c044b9f08f664d9653f599d2ea500738709236fca4d"),
    ("Kits/FidelityFX/upscalers/include/ffx_upscale.hpp",
     "52066379fd629080ed5c9a2821627cd7a3b972e6592565c7f3fa54a95404bac0"),
    ("Kits/FidelityFX/docs/license.md", "32357259b965d6a8001e9e508ba60eda6034027c5923a7d226ffbaff813c2bfb"),
)
# Signed run-time DLLs (same pins as the setup). fetch-sdk keeps them in <fidelityfx_dir>/bin; deploy adds them to the
# game folder when the build has FSR and they are missing there (an existing copy, e.g. from the setup, is left alone).
FIDELITYFX_DLLS = {
    "amd_fidelityfx_loader_vk.dll": "38a56a01fb3565c0757d9f5c1e4e69de4b65e5f2e5769b323b200dc1f142bab9",
    "amd_fidelityfx_upscaler_vk.dll": "4a7e895af6e0b615d40a84d59eb8c2b1054ad91cdd0c739567940270d51bdab7",
}

# Settings: key -> (env var, description). Defaults are resolved in Config.
SETTINGS = {
    "steam_root": ("RRTEST_STEAM_ROOT", "Steam root (default ~/.local/share/Steam)"),
    "app_id": ("RRTEST_APPID", f"Steam app id of the Proton prefix (default {DEFAULT_APP_ID})"),
    "compat_data": ("RRTEST_COMPAT_DATA", "Proton prefix (default <steam_root>/steamapps/compatdata/<app_id>)"),
    "game_dir": ("RRTEST_GAME_DIR", f"installed game folder (default <compat_data>/{GAME_SUBDIR})"),
    "proton": ("RRTEST_PROTON", "proton script (default: read from <compat_data>/config_info)"),
    "vcpkg_root": ("RRTEST_VCPKG_ROOT", "vcpkg checkout (default $VCPKG_ROOT, else ~/vcpkg)"),
    "vcpkg_installed": ("RRTEST_VCPKG_INSTALLED", "shared vcpkg installed dir (default <main tree>/build/xwin/vcpkg_installed)"),
    "xwin_dir": ("RRTEST_XWIN_DIR", "xwin splat (default $XWIN_DIR, else ~/.xwin)"),
    "media_sdk": ("RRTEST_MEDIA_SDK", "FFmpeg/OpenAL import libs + headers for build --media (default <main tree>/build/xwin/media_sdk)"),
    "results_dir": ("RRTEST_RESULTS", "where runs are stored (default <main tree>/build/rrtest)"),
    "lock_file": ("RRTEST_LOCK", f"global game lock (default {DEFAULT_LOCK})"),
    "slots": ("RRTEST_SLOTS", "captures that may run at once (default 2; 1: every game run is alone)"),
    "slot_dir": ("RRTEST_SLOT_DIR", "Proton prefixes and game folders of the slots after the first "
                                    "(default ~/.cache/renegade-redux/rrtest-slots)"),
    "streamline_dir": ("RRTEST_STREAMLINE_DIR",
                       f"Streamline SDK root, enables DLSS/Reflex if include/sl.h exists "
                       f"(default ~/.cache/renegade-redux/streamline-{STREAMLINE_VERSION}, filled by fetch-sdk)"),
    "fidelityfx_dir": ("RRTEST_FIDELITYFX_DIR",
                       f"FidelityFX SDK root, enables FSR if Kits/FidelityFX/api/include/ffx_api.h exists "
                       f"(default ~/.cache/renegade-redux/fidelityfx-{FIDELITYFX_VERSION}, filled by fetch-sdk)"),
}


class ToolError(Exception):
    pass


# ---------------------------------------------------------------------------------------------
# Parsing (pure functions, unit tested in tests/linux/test_rrtest.py)
# ---------------------------------------------------------------------------------------------

def parse_play_log(text: str) -> list[tuple[float, float, float, int, int]]:
    """play.log rows: (wall time s, game time s, frame time s, focus, combat active). Bad lines are skipped."""
    rows = []
    for line in text.splitlines():
        parts = line.split()
        if len(parts) < 5:
            continue
        try:
            rows.append((float(parts[0]), float(parts[1]), float(parts[2]), int(parts[3]), int(parts[4])))
        except ValueError:
            continue
    return rows


def _in_game(row) -> bool:
    return row[3] == 1 and row[4] == 1


def focus_lost(rows) -> bool:
    """True if the game left the in-game state (focus loss, menu) between its first and last in-game frame."""
    idx = [i for i, r in enumerate(rows) if _in_game(r)]
    if not idx:
        return False
    return any(not _in_game(r) for r in rows[idx[0]:idx[-1] + 1])


def percentile(values, p: float):
    """Nearest-rank percentile of a non-empty sequence."""
    ordered = sorted(values)
    rank = max(1, math.ceil(p / 100.0 * len(ordered)))
    return ordered[rank - 1]


def play_stats(rows, skip: int = 60) -> dict:
    frames = [r[2] * 1000.0 for r in rows if _in_game(r)][skip:]
    stats = {"frames": len(frames), "skipped": skip, "focus_lost": focus_lost(rows),
             "avg_ms": None, "p50_ms": None, "p99_ms": None, "fps": None}
    if frames:
        avg = sum(frames) / len(frames)
        stats.update(avg_ms=avg, p50_ms=percentile(frames, 50), p99_ms=percentile(frames, 99),
                     fps=1000.0 / avg if avg > 0 else None)
    return stats


_PERF_RE = re.compile(r"^perf: frame ([\d.]+) ms, waits: fence ([\d.]+)")
_RING_RE = re.compile(r", ring peak ([\d.]+) MB flushes (\d+), staging peak ([\d.]+) MB flushes (\d+)")
_DRAWS_RE = re.compile(r", draws ([\d.]+) copied ([\d.]+) MB cpu ([\d.]+) ms(?: copy ([\d.]+) ms)?(?: tris ([\d.]+) pn ([\d.]+))?")
_WELD_RE = re.compile(r", welds ([\d.]+) verts ([\d.]+) weld ([\d.]+) ms")
_RT_RE = re.compile(r"^RT profile \(ms\): (.*) \((\d+x\d+)\)\s*$")
_WORLD_RE = re.compile(r"^World pass targets: (\d+x\d+) \(render scale ([\d.]+) of (\d+x\d+)\)")
_SWAP_RE = re.compile(r"^Swapchain (\d+x\d+)")


def _mean(values):
    return sum(values) / len(values) if values else None


def _last_two_thirds(samples):
    return samples[len(samples) // 3:]


def parse_vulkan_log(text: str) -> dict:
    """Averages of the `perf:` and `RT profile (ms):` lines over the last two thirds of the run.

    `perf:` lines before the first `World pass targets` line come from the menu (release builds log them there,
    uncapped) and are dropped; a log without that line keeps all of them. The frame ring / staging columns
    (peak MB, mid-frame flushes) are taken over all remaining lines: a flush at level start counts too. The draw
    columns (draws per frame, MB copied into the ring per frame, CPU ms in DrawIndexedPrimitive per frame and the part
    of it spent in the copies, world-pass triangles per frame and PN-tessellated draws per frame) and the weld columns
    (smooth silhouette welded-normal rebuilds per frame, vertices welded per frame, their CPU ms per frame) average
    over the last two thirds like the frame time.
    """
    perf, rt, ring, draws, welds = [], [], [], [], []
    world = swap = rt_res = None
    for line in text.splitlines():
        m = _PERF_RE.match(line)
        if m:
            perf.append((float(m.group(1)), float(m.group(2))))
            r = _RING_RE.search(line)
            if r:
                ring.append((float(r.group(1)), int(r.group(2)), float(r.group(3)), int(r.group(4))))
            d = _DRAWS_RE.search(line)
            if d:
                draws.append((float(d.group(1)), float(d.group(2)), float(d.group(3)),
                              float(d.group(4)) if d.group(4) is not None else None,
                              float(d.group(5)) if d.group(5) is not None else None,
                              float(d.group(6)) if d.group(6) is not None else None))
            w = _WELD_RE.search(line)
            if w:
                welds.append((float(w.group(1)), float(w.group(2)), float(w.group(3))))
            continue
        m = _RT_RE.match(line)
        if m:
            sample = {}
            for part in m.group(1).split(", "):
                name, _, value = part.rpartition(" ")
                try:
                    sample[name] = float(value)
                except ValueError:
                    pass
            rt.append(sample)
            rt_res = m.group(2)
            continue
        m = _WORLD_RE.match(line)
        if m:
            if world is None:
                perf.clear()
                ring.clear()
                draws.clear()
                welds.clear()
            world = m
            continue
        m = _SWAP_RE.match(line)
        if m:
            swap = m.group(1)

    perf = _last_two_thirds(perf)
    rt = _last_two_thirds(rt)
    draws = _last_two_thirds(draws)
    welds = _last_two_thirds(welds)
    passes: dict[str, list[float]] = {}
    totals = []
    for sample in rt:
        for name, value in sample.items():
            if name == "total":
                totals.append(value)
            else:
                passes.setdefault(name, []).append(value)
    return {
        "perf_samples": len(perf),
        "perf_frame_ms": _mean([p[0] for p in perf]),
        "fence_ms": _mean([p[1] for p in perf]),
        "ring_peak_mb": max(r[0] for r in ring) if ring else None,
        "ring_flushes": sum(r[1] for r in ring) if ring else None,
        "staging_peak_mb": max(r[2] for r in ring) if ring else None,
        "staging_flushes": sum(r[3] for r in ring) if ring else None,
        "draws_per_frame": _mean([d[0] for d in draws]),
        "copied_mb_per_frame": _mean([d[1] for d in draws]),
        "draw_cpu_ms": _mean([d[2] for d in draws]),
        "draw_copy_ms": _mean([d[3] for d in draws if d[3] is not None]),
        "welds_per_frame": _mean([w[0] for w in welds]),
        "weld_vertices_per_frame": _mean([w[1] for w in welds]),
        "weld_ms": _mean([w[2] for w in welds]),
        "triangles_per_frame": _mean([d[4] for d in draws if d[4] is not None]),
        "tess_draws_per_frame": _mean([d[5] for d in draws if d[5] is not None]),
        "rt_samples": len(rt),
        "rt_total_ms": _mean(totals),
        "rt_passes": {name: _mean(values) for name, values in sorted(passes.items())},
        "render_resolution": world.group(1) if world else rt_res,
        "render_scale": float(world.group(2)) if world else None,
        "output_resolution": world.group(3) if world else swap,
    }


def proton_from_config_info(text: str) -> Path | None:
    """The prefix's config_info lists '<proton dir>/files/share/fonts/' among its lines."""
    for line in text.splitlines():
        line = line.strip()
        marker = "/files/share/fonts"
        if marker in line:
            return Path(line[:line.index(marker)]) / "proton"
    return None


def parse_env(assignments) -> dict:
    env = {}
    for item in assignments or []:
        key, sep, value = item.partition("=")
        if not sep or not key:
            raise ToolError(f"--env expects K=V, got {item!r}")
        env[key] = value
    return env


def split_game_args(argv):
    """Split argv at the first '--': (tool args, game args)."""
    if "--" in argv:
        i = argv.index("--")
        return argv[:i], argv[i + 1:]
    return list(argv), []


def exe_name_for_tree(main_root: Path, tree: Path) -> str:
    """renegade_xwin.exe for the main tree, renegade_<worktree dir>.exe for a worktree."""
    if Path(tree).resolve() == Path(main_root).resolve():
        return "renegade_xwin.exe"
    tag = re.sub(r"[^A-Za-z0-9_-]+", "_", Path(tree).name).strip("_") or "tree"
    return f"renegade_{tag}.exe"


def check_deploy_name(name: str) -> None:
    if not name or "/" in name or "\\" in name or name.startswith("."):
        raise ToolError(f"invalid exe name {name!r}: plain file name expected")
    if name.lower() in PROTECTED:
        raise ToolError(f"refusing to write {name}: it belongs to the installed game")
    if not name.lower().endswith(".exe"):
        raise ToolError(f"exe name must end in .exe: {name!r}")


def check_run_exe(name: str) -> None:
    """An exe bench/capture may start: a deployable name, or the installed release (only read, never written)."""
    if name.lower() == RELEASE_EXE:
        return
    check_deploy_name(name)


def check_run_name(name: str) -> None:
    if not RUN_NAME_RE.match(name or "") or name in (".", ".."):
        raise ToolError(f"invalid run name {name!r}: use letters, digits, '.', '_' and '-' (e.g. td-1234_bench_new)")


def _fmt(v):
    return "-" if v is None else f"{v:.2f}"


def _row(label, a, b):
    if a is None or b is None:
        return f"| {label} | {_fmt(a)} | {_fmt(b)} | | |"
    pct = f"{(b - a) / a * 100.0:+.1f}%" if a else ""
    return f"| {label} | {a:.2f} | {b:.2f} | {b - a:+.2f} | {pct} |"


def streamline_cmake_args(sdk: Path) -> list[str]:
    """Configure arguments that enable DLSS/Reflex, or [] when the SDK headers are not there."""
    return [f"-DW3D_STREAMLINE_DIR={sdk}"] if (Path(sdk) / "include" / "sl.h").exists() else []


def fidelityfx_cmake_args(sdk: Path) -> list[str]:
    """Configure arguments that enable FSR, or [] when the SDK headers are not there."""
    return [f"-DW3D_FIDELITYFX_DIR={sdk}"] if (Path(sdk) / FIDELITYFX_FILES[0][0]).exists() else []


def fidelityfx_dlls(sdk: Path) -> list[Path]:
    """The FSR run-time DLLs in <sdk>/bin, sorted by name; [] unless all of them are there."""
    paths = [Path(sdk) / "bin" / name for name in sorted(FIDELITYFX_DLLS)]
    return paths if all(p.exists() for p in paths) else []


def fetch_fidelityfx(dest: Path, download) -> None:
    """Fetch the pinned FidelityFX headers, license and DLLs via download(url, sha, path) into a staging folder,
    then replace dest with it. A failed download leaves dest as it was."""
    dest = Path(dest)
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp(prefix=dest.name + ".", dir=dest.parent))
    try:
        for rel, sha in FIDELITYFX_FILES:
            download(FIDELITYFX_BASE + rel, sha, tmp / rel)
        for name, sha in FIDELITYFX_DLLS.items():
            download(FIDELITYFX_BASE + "Kits/FidelityFX/signedbin/" + name, sha, tmp / "bin" / name)
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise
    if dest.exists():
        shutil.rmtree(dest)
    shutil.move(str(tmp), str(dest))


def cmake_cache_value(text: str, key: str) -> str | None:
    """Value of KEY:TYPE=value in a CMakeCache.txt, None if the key is absent."""
    for line in text.splitlines():
        name, sep, value = line.partition("=")
        if sep and name.split(":", 1)[0] == key and not line.startswith(("//", "#")):
            return value
    return None


def extract_streamline(tar_path: Path, dest: Path) -> None:
    """Extract include/ and the license files of a GitHub tag archive (top folder stripped) into dest."""
    dest = Path(dest)
    picked = []
    with tarfile.open(tar_path, "r:*") as tar:
        for m in tar.getmembers():
            parts = Path(m.name).parts
            if len(parts) < 2:
                continue
            rel = Path(*parts[1:])
            if not ((rel.parts[0] == "include" and m.isfile()) or (str(rel) in STREAMLINE_FILES and m.isfile())):
                continue
            if ".." in rel.parts or rel.is_absolute():
                raise ToolError(f"unsafe path in SDK archive: {m.name}")
            picked.append((m, rel))
        if not any(str(rel) == "include/sl.h" for _, rel in picked):
            raise ToolError(f"{tar_path} has no include/sl.h: not a Streamline SDK archive")
        tmp = Path(tempfile.mkdtemp(prefix=dest.name + ".", dir=dest.parent if dest.parent.exists() else None))
        for m, rel in picked:
            out = tmp / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            with tar.extractfile(m) as src, open(out, "wb") as f:
                shutil.copyfileobj(src, f)
    dest.parent.mkdir(parents=True, exist_ok=True)
    if dest.exists():
        shutil.rmtree(dest)
    shutil.move(str(tmp), str(dest))


def format_compare(a: dict, b: dict) -> str:
    pa, pb = a.get("play", {}), b.get("play", {})
    va, vb = a.get("vulkan", {}), b.get("vulkan", {})
    lines = [
        f"a = {a.get('name')}  ({pa.get('frames')} frames, {va.get('render_resolution')})",
        f"b = {b.get('name')}  ({pb.get('frames')} frames, {vb.get('render_resolution')})",
        "",
        f"| metric | {a.get('name')} | {b.get('name')} | delta | delta % |",
        "|---|---:|---:|---:|---:|",
    ]
    for label, key in (("frame avg ms", "avg_ms"), ("frame p50 ms", "p50_ms"), ("frame p99 ms", "p99_ms"), ("fps", "fps")):
        lines.append(_row(label, pa.get(key), pb.get(key)))
    lines.append(_row("fence wait ms", va.get("fence_ms"), vb.get("fence_ms")))
    lines.append(_row("RT total ms", va.get("rt_total_ms"), vb.get("rt_total_ms")))
    for label, key in (("draws/frame", "draws_per_frame"), ("triangles/frame", "triangles_per_frame"),
                       ("tessellated draws/frame", "tess_draws_per_frame"), ("copied MB/frame", "copied_mb_per_frame"),
                       ("CPU in draws ms", "draw_cpu_ms"), ("CPU in copies ms", "draw_copy_ms"), ("weld rebuilds/frame", "welds_per_frame"),
                       ("welded verts/frame", "weld_vertices_per_frame"), ("CPU in welds ms", "weld_ms")):
        if va.get(key) is not None or vb.get(key) is not None:
            lines.append(_row(label, va.get(key), vb.get(key)))
    ra, rb = va.get("rt_passes") or {}, vb.get("rt_passes") or {}
    for name in sorted(set(ra) | set(rb)):
        if max(ra.get(name) or 0.0, rb.get(name) or 0.0) >= 0.005:  # passes that are off in both runs add nothing
            lines.append(_row(name, ra.get(name), rb.get(name)))
    lines.append(f"| render resolution | {va.get('render_resolution')} | {vb.get('render_resolution')} | | |")
    for label, s in (("a", a), ("b", b)):
        if s.get("play", {}).get("focus_lost"):
            lines.append(f"\nWARNING: {label} lost focus during the run; its numbers are unreliable.")
    return "\n".join(lines)


# ---------------------------------------------------------------------------------------------
# Media SDK (FFmpeg + OpenAL for the cross build; docs/LINUX_CROSS_BUILD.md "Sound and movies")
# ---------------------------------------------------------------------------------------------

# Import library name -> DLL of the installed release it is generated from. The release imports exactly these.
MEDIA_DLLS = {
    "avcodec": "avcodec-63.dll",
    "avformat": "avformat-63.dll",
    "avutil": "avutil-61.dll",
    "swresample": "swresample-7.dll",
    "swscale": "swscale-10.dll",
    "OpenAL32": "OpenAL32.dll",
}
# Headers must match the DLL ABI: the release DLLs are FFmpeg n9.1 (source path inside avcodec-63.dll) and
# OpenAL Soft 1.25.2 (version string inside OpenAL32.dll). Tarballs are pinned by hash.
FFMPEG_TAG = "n9.1"
FFMPEG_URL = f"https://github.com/FFmpeg/FFmpeg/archive/refs/tags/{FFMPEG_TAG}.tar.gz"
FFMPEG_SHA256 = "0ac7c9b9806b58eda00a528dcba316a2f33d291d949438900efa811d04b051bd"
FFMPEG_LIB_DIRS = ("libavcodec", "libavformat", "libavutil", "libswresample", "libswscale")
OPENAL_TAG = "1.25.2"
OPENAL_URL = f"https://github.com/kcat/openal-soft/archive/refs/tags/{OPENAL_TAG}.tar.gz"
OPENAL_SHA256 = "fb27e5839aa11f0e5b9d33756965291fad5d6909ab928ea1f796f4a1a6877894"
FFMPEG_COMPONENTS = (("AVCODEC", "avcodec"), ("AVFORMAT", "avformat"), ("AVUTIL", "avutil"),
                     ("SWSCALE", "swscale"), ("SWRESAMPLE", "swresample"))
MEDIA_CACHE_SCRIPT = "media-sdk.cmake"
MEDIA_OPTIONS = ("-DW3D_BUILD_OPTION_FFMPEG=ON", "-DW3D_BUILD_OPTION_OPENAL=ON", "-DW3D_BUILD_OPTION_MILES=OFF")

# What FFmpeg's configure generates for an x86-64 MSVC target (libavutil/avconfig.h, ffversion.h).
AVCONFIG_H = """/* Generated by rrtest.py media-sdk (as ffmpeg configure for x86-64) */
#ifndef AVUTIL_AVCONFIG_H
#define AVUTIL_AVCONFIG_H
#define AV_HAVE_BIGENDIAN 0
#define AV_HAVE_FAST_UNALIGNED 1
#endif /* AVUTIL_AVCONFIG_H */
"""


def ffversion_h(tag: str) -> str:
    return ("/* Generated by rrtest.py media-sdk */\n#ifndef AVUTIL_FFVERSION_H\n#define AVUTIL_FFVERSION_H\n"
            f'#define FFMPEG_VERSION "{tag}"\n#endif /* AVUTIL_FFVERSION_H */\n')


_EXPORT_NAME_RE = re.compile(r"^\s*Name: (\S+)\s*$")
_EXPORT_RVA_RE = re.compile(r"^\s*RVA: 0x([0-9A-Fa-f]+)\s*$")


def parse_coff_exports(text: str) -> list[tuple[str, int]]:
    """(name, rva) of every named export in `llvm-readobj --coff-exports` output."""
    exports, name = [], None
    for line in text.splitlines():
        if line.strip() == "Export {":
            name = None
            continue
        m = _EXPORT_NAME_RE.match(line)
        if m:
            name = m.group(1)
            continue
        m = _EXPORT_RVA_RE.match(line)
        if m and name:
            exports.append((name, int(m.group(1), 16)))
            name = None
    return exports


def parse_exec_ranges(text: str) -> list[tuple[int, int]]:
    """[start, end) RVA ranges of executable sections in `llvm-readobj --sections` output."""
    ranges, size, addr = [], None, None
    for line in text.splitlines():
        s = line.strip()
        if s == "Section {":
            size = addr = None
        elif s.startswith("VirtualSize: "):
            size = int(s.split()[1], 16)
        elif s.startswith("VirtualAddress: "):
            addr = int(s.split()[1], 16)
        elif s.startswith("IMAGE_SCN_MEM_EXECUTE") and size is not None and addr is not None:
            ranges.append((addr, addr + size))
    return ranges


def make_def(dll: str, exports, exec_ranges) -> str:
    """Module-definition file for llvm-dlltool; exports outside executable sections are DATA."""
    lines = [f"LIBRARY {dll}", "EXPORTS"]
    for name, rva in exports:
        code = any(lo <= rva < hi for lo, hi in exec_ranges)
        lines.append(f"    {name}" + ("" if code else " DATA"))
    return "\n".join(lines) + "\n"


def media_cache_script(sdk: Path) -> str:
    """CMake initial-cache script (cmake -C) that points FindFFmpeg and FindOpenAL at the SDK."""
    inc, lib = Path(sdk) / "include", Path(sdk) / "lib"
    lines = ["# Generated by tools/linux/rrtest.py media-sdk; pass with cmake -C. See docs/LINUX_CROSS_BUILD.md.",
             'set(FFMPEG_USE_PKG_CONFIG OFF CACHE BOOL "" FORCE)']
    for comp, name in FFMPEG_COMPONENTS:
        lines.append(f'set(FFmpeg_{comp}_INCLUDE_DIRS "{inc}" CACHE PATH "" FORCE)')
        lines.append(f'set(FFmpeg_{comp}_LIBRARY "{lib / (name + ".lib")}" CACHE FILEPATH "" FORCE)')
    lines.append(f'set(OPENAL_INCLUDE_DIR "{inc}" CACHE PATH "" FORCE)')
    lines.append(f'set(OPENAL_LIBRARY "{lib / "OpenAL32.lib"}" CACHE FILEPATH "" FORCE)')
    return "\n".join(lines) + "\n"


def configure_command(tree: Path, build_dir: Path, toolchain: Path, vcpkg_installed: Path, media_sdk,
                      streamline=None, fidelityfx=None) -> list[str]:
    """cmake configure line of the cross build; with media_sdk FFmpeg and OpenAL are on, else the stubs are used.
    With streamline (an SDK root with include/sl.h) DLSS and Reflex are on, with fidelityfx (a FidelityFX SDK root) FSR."""
    cmd = ["cmake"]
    if media_sdk is not None:
        cmd += ["-C", str(Path(media_sdk) / MEDIA_CACHE_SCRIPT)]
    cmd += [
        "-S", str(tree), "-B", str(build_dir), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_TOOLCHAIN_FILE={toolchain}",
        f"-DVCPKG_CHAINLOAD_TOOLCHAIN_FILE={Path(tree) / 'cmake/toolchains/clang-cl-xwin.cmake'}",
        "-DVCPKG_TARGET_TRIPLET=x64-windows-xwin", f"-DVCPKG_INSTALLED_DIR={vcpkg_installed}",
        f"-DVCPKG_OVERLAY_TRIPLETS={Path(tree) / 'cmake/triplets'}",
        "-DVCPKG_MANIFEST_MODE=OFF", "-DVCPKG_APPLOCAL_DEPS=OFF", "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL",
        "-DW3D_TOOLS=OFF", "-DW3D_FDS=OFF", "-DW3D_BUILD_OPTION_WEBBROWSER=OFF",
    ]
    cmd += list(MEDIA_OPTIONS) if media_sdk is not None else ["-DW3D_BUILD_OPTION_FFMPEG=OFF"]
    cmd += ["-DW3D_EMBED_GIT_INFO=OFF", "-DBUILD_TESTING=OFF"]
    # Always passed, so an empty value switches DLSS/Reflex off again in an existing cache.
    cmd += [f"-DW3D_STREAMLINE_DIR={streamline}" if streamline is not None else "-DW3D_STREAMLINE_DIR="]
    cmd += [f"-DW3D_FIDELITYFX_DIR={fidelityfx}" if fidelityfx is not None else "-DW3D_FIDELITYFX_DIR="]
    return cmd


def cached_media_mode(cache_text) -> bool | None:
    """Whether an existing CMakeCache.txt was configured with FFmpeg; None without a cache."""
    if cache_text is None:
        return None
    m = re.search(r"^W3D_BUILD_OPTION_FFMPEG:BOOL=(\S+)\s*$", cache_text, re.MULTILINE)
    return bool(m) and m.group(1).upper() in ("ON", "TRUE", "1", "YES")


# ---------------------------------------------------------------------------------------------
# Lock and file operations
# ---------------------------------------------------------------------------------------------

SLOT_POLL_S = 0.5


def flock_has_waiter(path: Path) -> bool:
    """Whether a process is blocked in flock on path (the '->' lines of /proc/locks). False if that cannot be told."""
    try:
        st = os.stat(path)
        locks = Path("/proc/locks").read_text()
    except OSError:
        return False
    ident = f"{os.major(st.st_dev):02x}:{os.minor(st.st_dev):02x}:{st.st_ino}"
    return any(parts[1:3] == ["->", "FLOCK"] and ident in parts for parts in map(str.split, locks.splitlines()))


class GameLock:
    """Who may run the game. Two modes on the same files, all flock, so a crash or kill frees them:

    - exclusive (slots None: bench, deploy, everything that measures time): <path> locked exclusively. This is also what
      `flock <path> <command>` and rrtest.py versions without slots do, so those exclude every other run too.
    - shared (slots N: captures): <path> locked shared plus one of <path>.0 ... <path>.<N-1> exclusively; `slot` is its
      number.

    Whoever waits holds <path>.queue, so runs start in the order they came: captures that come later cannot keep a
    waiting bench out. Plain `flock` waiters are not in that queue; a capture leaves a free slot alone while another
    capture runs and such a waiter is blocked, else overlapping captures could starve it."""

    def __init__(self, path: Path, owner: str, slots: int | None = None):
        self.path = Path(path)
        self.owner = owner
        self.slots = slots
        self.slot = 0
        self.fds = []

    def _file(self, suffix="") -> Path:
        return self.path.with_name(self.path.name + str(suffix))

    def _flock(self, path: Path, mode: int) -> bool:
        """Lock path and keep it until release; False if LOCK_NB is given and it is taken."""
        fd = os.open(path, os.O_RDWR | os.O_CREAT, 0o666)
        try:
            fcntl.flock(fd, mode)
        except BlockingIOError:
            os.close(fd)
            return False
        except BaseException:
            os.close(fd)
            raise
        self.fds.append(fd)
        return True

    def _write_owner(self, fd: int):
        os.ftruncate(fd, 0)
        os.pwrite(fd, f"{self.owner}\n".encode(), 0)

    def _held_slots(self) -> list[Path]:
        """Slot files some process holds now (their text alone may be a crashed run's)."""
        held = []
        for path in sorted(self.path.parent.glob(self.path.name + ".[0-9]*")):
            try:
                with open(path) as f:
                    fcntl.flock(f, fcntl.LOCK_SH | fcntl.LOCK_NB)
            except BlockingIOError:
                held.append(path)
            except OSError:
                pass
        return held

    def holder(self) -> str:
        texts = []
        for path in self._held_slots() or [self.path]:
            try:
                texts.append(path.read_text().strip())
            except OSError:
                pass
        return "; ".join(t for t in texts if t) or "unknown"

    def _take_slot(self) -> bool:
        busy = bool(self._held_slots())
        if busy and flock_has_waiter(self.path):
            return False
        for n in range(self.slots):
            if self._flock(self._file(f".{n}"), fcntl.LOCK_EX | fcntl.LOCK_NB):
                self.slot = n
                self._write_owner(self.fds[-1])
                return True
        return False

    def try_acquire(self) -> bool:
        if self.slots is None:
            ok = self._flock(self.path, fcntl.LOCK_EX | fcntl.LOCK_NB)
            if ok:
                self._write_owner(self.fds[-1])
            return ok
        if self._take_slot() and self._flock(self.path, fcntl.LOCK_SH | fcntl.LOCK_NB):
            return True
        self.release()
        return False

    def acquire(self):
        start = time.monotonic()
        waited = False

        def note():
            nonlocal waited
            if not waited:
                waited = True
                print(f"rrtest: waiting for the game lock {self.path}, held by: {self.holder()}", flush=True)

        queue = GameLock(self._file(".queue"), self.owner)
        try:
            if not queue.try_acquire():
                note()
                queue._flock(queue.path, fcntl.LOCK_EX)
            if not self.try_acquire():
                note()
                if self.slots is None:
                    self._flock(self.path, fcntl.LOCK_EX)
                    self._write_owner(self.fds[-1])
                else:
                    while not self._take_slot():
                        time.sleep(SLOT_POLL_S)
                    self._flock(self.path, fcntl.LOCK_SH)   # only an exclusive run can hold this up
        except BaseException:
            self.release()
            raise
        finally:
            queue.release()
        if waited:
            print(f"rrtest: got the game lock after {time.monotonic() - start:.0f} s", flush=True)
        if self.slots is not None:
            print(f"rrtest: game slot {self.slot} of {self.slots}", flush=True)

    def release(self):
        for fd in reversed(self.fds):
            os.close(fd)
        self.fds = []

    def __enter__(self):
        self.acquire()
        return self

    def __exit__(self, *exc):
        self.release()


# Environment switches (when not 0 or empty) and game arguments of runs whose frame or pass times are read afterwards:
# such a run has the machine to itself. --capture-play also needs the keyboard focus.
TIMING_ENV = ("OPENW3D_PERF_LOG", "OPENW3D_RT_PROFILE", "OPENW3D_RT_LOG", "OPENW3D_PIPELINE_STATS", "OPENW3D_CAPTURE_RECORD")
TIMING_ARGS = ("--capture-play",)


def measures_time(env: dict, game_args) -> bool:
    return any(env.get(k, "").strip() not in ("", "0") for k in TIMING_ENV) or any(a in TIMING_ARGS for a in game_args)


# ---------------------------------------------------------------------------------------------
# Game slots: slot 0 is the installed game, every further slot a Proton prefix and game folder of its own
# ---------------------------------------------------------------------------------------------

SLOT_MARKER = "rrtest_slot"          # in a slot's root; names the prefix it was made from
STAGED_LIST = "rrtest_staged.txt"    # in the game folder: files of a --stage-dir run, not part of the installed game
# Files the game only reads, in its folder and in Data: slots get hard links. Every other file, and all in the folders
# below Data that the game writes to, is copied, so a slot never writes a shared one.
SLOT_LINK_PROGRAM = {".exe", ".dll"}
SLOT_LINK_DATA = {".mix", ".dat", ".thu", ".dbs", ".tdb", ".w3d", ".tga", ".dds"}
SLOT_OWN_DIRS = {"cache", "relit", "config", "save"}   # folders the game writes to; other folders are linked


def copy_settled(src: Path, dst: Path, timeout: float = 5.0) -> None:
    """Copy a file another game instance may be writing right now (openw3d.ini at start): wait until it has content and
    did not change during the last quarter second and the copy. After the timeout it is copied as it is."""
    end = time.monotonic() + timeout
    while True:
        st = src.stat()
        shutil.copy2(src, dst)
        now = src.stat()
        fresh = 0 <= time.time() - now.st_mtime < (0.25 if now.st_size else timeout)
        same = (st.st_mtime_ns, st.st_size) == (now.st_mtime_ns, now.st_size) == (dst.stat().st_mtime_ns, dst.stat().st_size)
        if (same and not fresh) or time.monotonic() >= end:
            return
        time.sleep(0.05)


def _remove(path: Path) -> None:
    """Delete a file, link (never what it points to) or folder."""
    if path.is_dir() and not path.is_symlink():
        shutil.rmtree(path)
    else:
        path.unlink()


def _skip_in_slot(p: Path, exe_name: str) -> bool:
    """Logs, other builds and what runs in slot 0 have there for the moment (rrtest_*, but INIs may be for this run)."""
    low = p.name.lower()
    if low.startswith("_") or low.endswith((".log", ".tmp", ".rrtest-tmp")) or low == SLOT_MARKER:
        return True
    if low.startswith("rrtest_") and not low.endswith(".ini"):
        return True
    return low.endswith(".exe") and p.name != exe_name


def _link_or_copy(src: Path, dst: Path) -> None:
    try:
        os.link(src, dst)
    except FileNotFoundError:
        raise
    except OSError:     # another file system
        shutil.copy2(src, dst)


def _sync_slot_dir(src: Path, dst: Path, skip, link=frozenset(), prune: bool = True) -> None:
    """Make dst the slot's version of src: SLOT_OWN_DIRS as folders of its own, files with a suffix in link as hard links,
    other files as copies, other folders as links. prune: remove what src lacks (never Data, synced on its own)."""
    dst.mkdir(parents=True, exist_ok=True)
    entries = {p.name: p for p in src.iterdir() if not skip(p)}
    if prune:
        for old in list(dst.iterdir()):
            if old.name not in entries and old.name.lower() != "data":
                _remove(old)
    for name, p in entries.items():
        out = dst / name
        try:
            if p.is_dir():
                if name.lower() in SLOT_OWN_DIRS:
                    if out.is_symlink():
                        out.unlink()
                    # What a slot baked itself stays valid (the file names are hashes of the input): keep it warm.
                    _sync_slot_dir(p, out, lambda f: f.name.endswith(".tmp"),
                                   prune=prune and name.lower() != "cache")
                elif not (out.is_symlink() and out.exists() and os.path.samefile(out, p)):
                    if out.is_symlink() or out.exists():
                        _remove(out)
                    out.symlink_to(p)
                continue
            if out.is_symlink() or out.is_dir():
                _remove(out)
            st = p.stat()
            old = out.stat() if out.exists() else None
            unchanged = old is not None and (old.st_mtime_ns, old.st_size) == (st.st_mtime_ns, st.st_size)
            if p.suffix.lower() in link:
                if old is not None and (os.path.samefile(p, out) or (unchanged and old.st_dev != st.st_dev)):
                    continue
                if old is not None:
                    out.unlink()
                _link_or_copy(p, out)
            elif not unchanged:
                copy_settled(p, out)
        except FileNotFoundError:   # a file of the run in the other slot, gone meanwhile
            pass


def _clone_prefix(src: Path, dst: Path, leave_out: Path) -> None:
    """Copy a Proton prefix without the folder leave_out and what lies beside it as an rrtest folder. Links stay links;
    the generated normal maps (gigabytes, only ever replaced as whole files) become hard links."""
    for folder, dirs, files in os.walk(src):
        here = Path(folder)
        out = dst / here.relative_to(src)
        out.mkdir(parents=True, exist_ok=True)
        keep = []
        for name in dirs + files:
            p = here / name
            try:
                if p.is_symlink():
                    os.symlink(os.readlink(p), out / name)
                elif p.is_dir():
                    if p != leave_out and not (p / LAN_MARKER).exists():
                        keep.append(name)
                elif p.is_file():
                    if here.name == "nrm":
                        _link_or_copy(p, out / name)
                    else:
                        shutil.copy2(p, out / name)
            except FileNotFoundError:   # temporary file of a running game
                pass
        dirs[:] = keep


def slot_config(cfg, slot: int, exe_name: str):
    """The Config to run exe_name with in a game slot (the caller holds that slot's lock). Slot 0 is cfg itself. A
    further slot has a prefix of its own in <slot_dir>/<prefix name>-<slot>, made on first use: its own Wine server (so
    ending one game leaves the other), single-instance mutex and %LOCALAPPDATA% caches. Its game folder is brought to the
    state of the installed one before every run."""
    if slot == 0:
        return cfg
    root = Path(cfg.slot_dir) / f"{Path(cfg.compat_data).name}-{slot}"
    marker = root / SLOT_MARKER
    source = f"{cfg.compat_data}\n"
    if root.exists():
        if not marker.is_file() or marker.read_text() != source:
            raise ToolError(f"{root} was not made by rrtest from {cfg.compat_data}: move it away or set RRTEST_SLOT_DIR")
    else:
        print(f"rrtest: making the Proton prefix of game slot {slot} in {root} (once)", flush=True)
        root.parent.mkdir(parents=True, exist_ok=True)
        tmp = Path(tempfile.mkdtemp(prefix=root.name + ".tmp-", dir=root.parent))
        try:
            _clone_prefix(Path(cfg.compat_data), tmp, Path(cfg.game_dir))
            (tmp / SLOT_MARKER).write_text(source)
            tmp.rename(root)
        except BaseException:
            shutil.rmtree(tmp, ignore_errors=True)
            raise
    try:
        rel = Path(cfg.game_dir).relative_to(cfg.compat_data)
    except ValueError:      # the game is installed outside the prefix
        rel = Path("game")
    run_cfg = copy.copy(cfg)
    run_cfg.compat_data = root
    run_cfg.game_dir = root / rel
    # The installed files are listed before the staged ones are read: a staged file in the listing is always in the list
    # (stage_data_files writes that first), or already gone.
    data = Path(cfg.game_dir) / "Data"
    present = {p.name for p in data.iterdir()} if data.is_dir() else set()
    try:
        staged = set((Path(cfg.game_dir) / STAGED_LIST).read_text().splitlines())
    except FileNotFoundError:
        staged = set()
    _sync_slot_dir(Path(cfg.game_dir), run_cfg.game_dir,
                   lambda p: _skip_in_slot(p, exe_name) or p.name.lower() == "data", SLOT_LINK_PROGRAM)
    if data.is_dir():
        _sync_slot_dir(data, run_cfg.game_dir / "Data", lambda p: p.name not in present or p.name in staged,
                       SLOT_LINK_DATA)
    return run_cfg


def store_game_files(game_dir: Path, before: set, start: float, out_dir: Path) -> None:
    """Copy the logs (_*) a run wrote and the files it added to the game folder's top level into <out_dir>/game_files/.
    A slot's folder is reset by its next run, and the debug switches write there."""
    for p in sorted(Path(game_dir).iterdir()):
        if not p.is_file() or p.suffix.lower() in (".exe", ".dll") or p.name.lower().startswith("rrtest_"):
            continue
        if p.name in before and not (p.name.startswith("_") and p.stat().st_mtime >= start - 0.1):
            continue
        dest = out_dir / "game_files"
        dest.mkdir(parents=True, exist_ok=True)
        shutil.copy2(p, dest / p.name)


def _copy_atomic(src: Path, dst: Path):
    tmp = dst.with_name(dst.name + ".rrtest-tmp")
    shutil.copy2(src, tmp)
    os.replace(tmp, dst)


def _same_file_content(a: Path, b: Path) -> bool:
    return a.exists() and b.exists() and a.stat().st_size == b.stat().st_size and sha256(a) == sha256(b)


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def deploy_files(build_dir: Path, game_dir: Path, exe_name: str, vendor_dlls=(), font_dir=None) -> list[str]:
    """Copy build_dir/renegade.exe to game_dir/exe_name plus the stub DLLs, and each of vendor_dlls (paths) that the
    game folder does not have yet (an existing one is never replaced), and the files of font_dir (the setup's HUD
    font) into game_dir/fonts/ when they differ. Returns what was written."""
    check_deploy_name(exe_name)
    for dll in vendor_dlls:
        if Path(dll).name.lower() in PROTECTED:
            raise ToolError(f"refusing to write {Path(dll).name}: it belongs to the installed game")
    src = Path(build_dir) / "renegade.exe"
    if not src.exists():
        raise ToolError(f"{src} not found: run `rrtest.py build` first")
    written = []
    _copy_atomic(src, Path(game_dir) / exe_name)
    written.append(exe_name)
    for dll in STUB_DLLS:
        s, d = Path(build_dir) / dll, Path(game_dir) / dll
        # The stubs are the same for every build of this source; only add or refresh them.
        if s.exists() and not _same_file_content(s, d):
            _copy_atomic(s, d)
            written.append(dll)
    for s in map(Path, vendor_dlls):
        d = Path(game_dir) / s.name
        if not d.exists():
            _copy_atomic(s, d)
            written.append(s.name)
    if font_dir is not None and Path(font_dir).is_dir():
        for s in sorted(Path(font_dir).iterdir()):
            d = Path(game_dir) / "fonts" / s.name
            if s.is_file() and not _same_file_content(s, d):
                d.parent.mkdir(exist_ok=True)
                _copy_atomic(s, d)
                written.append("fonts/" + s.name)
    return written


def _download(url: str, sha: str, dest: Path) -> Path:
    """Fetch url to dest once; the content must have the pinned sha256."""
    if dest.exists() and sha256(dest) == sha:
        return dest
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_name(dest.name + ".part")
    print(f"rrtest: downloading {url}", flush=True)
    with urllib.request.urlopen(url, timeout=120) as resp, open(tmp, "wb") as f:
        shutil.copyfileobj(resp, f)
    got = sha256(tmp)
    if got != sha:
        tmp.unlink()
        raise ToolError(f"{url}: sha256 {got}, expected {sha}")
    tmp.replace(dest)
    return dest


def _copy_headers(tarball: Path, include: Path, pick) -> int:
    """Write the .h members that pick(parts) maps to a relative output path; never extracts anything else."""
    count = 0
    with tarfile.open(tarball, "r:gz") as tar:
        for member in tar:
            if not member.isfile() or not member.name.endswith(".h"):
                continue
            parts = member.name.split("/")
            if any(p in ("", ".", "..") for p in parts):
                continue
            rel = pick(parts)
            if rel is None:
                continue
            out = include / rel
            out.parent.mkdir(parents=True, exist_ok=True)
            with tar.extractfile(member) as src, open(out, "wb") as dst:
                shutil.copyfileobj(src, dst)
            count += 1
    return count


def _ffmpeg_header(parts):
    # FFmpeg-n9.1/libavcodec/avcodec.h -> libavcodec/avcodec.h (public headers sit at the top of each lib dir)
    if len(parts) == 3 and parts[1] in FFMPEG_LIB_DIRS:
        return Path(parts[1]) / parts[2]
    return None


def _openal_header(parts):
    # openal-soft-1.25.2/include/AL/al.h -> AL/al.h
    if len(parts) == 4 and parts[1] == "include" and parts[2] == "AL":
        return Path("AL") / parts[3]
    return None


def _tool(name: str) -> str:
    path = shutil.which(name)
    if not path:
        raise ToolError(f"{name} not found (LLVM)")
    return path


def media_manifest(game_dir: Path) -> dict:
    """What an SDK built from game_dir must record: pinned versions and the hash of every source DLL."""
    dlls = {}
    for dll in MEDIA_DLLS.values():
        path = Path(game_dir) / dll
        if not path.exists():
            raise ToolError(f"{path} missing: the media SDK is generated from the installed release's DLLs")
        dlls[dll] = sha256(path)
    return {"ffmpeg": FFMPEG_TAG, "openal": OPENAL_TAG, "dlls": dlls}


def media_sdk_is_current(sdk: Path, game_dir: Path) -> bool:
    manifest = Path(sdk) / "manifest.json"
    if not manifest.exists() or not (Path(sdk) / MEDIA_CACHE_SCRIPT).exists():
        return False
    try:
        return json.loads(manifest.read_text()) == media_manifest(game_dir)
    except (ValueError, ToolError):
        return False


def build_media_sdk(sdk: Path, game_dir: Path, downloads: Path) -> None:
    """Import libs from the release DLLs plus matching headers into sdk (replaced as a whole)."""
    manifest = media_manifest(game_dir)
    readobj, dlltool = _tool("llvm-readobj"), _tool("llvm-dlltool")
    ffmpeg = _download(FFMPEG_URL, FFMPEG_SHA256, downloads / f"ffmpeg-{FFMPEG_TAG}.tar.gz")
    openal = _download(OPENAL_URL, OPENAL_SHA256, downloads / f"openal-soft-{OPENAL_TAG}.tar.gz")
    sdk = Path(sdk)
    sdk.parent.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp(prefix=sdk.name + ".tmp-", dir=sdk.parent))
    try:
        include, lib = tmp / "include", tmp / "lib"
        lib.mkdir()
        if _copy_headers(ffmpeg, include, _ffmpeg_header) == 0 or _copy_headers(openal, include, _openal_header) == 0:
            raise ToolError("no headers found in the downloaded sources")
        (include / "libavutil/avconfig.h").write_text(AVCONFIG_H)
        (include / "libavutil/ffversion.h").write_text(ffversion_h(FFMPEG_TAG))
        for name, dll in MEDIA_DLLS.items():
            src = Path(game_dir) / dll
            exports = parse_coff_exports(subprocess.run([readobj, "--coff-exports", str(src)], check=True,
                                                        capture_output=True, text=True).stdout)
            ranges = parse_exec_ranges(subprocess.run([readobj, "--sections", str(src)], check=True,
                                                      capture_output=True, text=True).stdout)
            if not exports:
                raise ToolError(f"{src}: no exports")
            deffile = lib / f"{name}.def"
            deffile.write_text(make_def(dll, exports, ranges))
            subprocess.run([dlltool, "-m", "i386:x86-64", "-D", dll, "-d", str(deffile), "-l", str(lib / f"{name}.lib")],
                           check=True)
        (tmp / MEDIA_CACHE_SCRIPT).write_text(media_cache_script(sdk))
        (tmp / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        if sdk.exists():
            shutil.rmtree(sdk)
        tmp.rename(sdk)
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        raise


# ---------------------------------------------------------------------------------------------
# Configuration
# ---------------------------------------------------------------------------------------------

def _git(tree: Path, *args) -> str:
    return subprocess.run(["git", "-C", str(tree), *args], check=True, capture_output=True, text=True).stdout.strip()


class Config:
    def __init__(self):
        self.tree = Path(__file__).resolve().parents[2]
        try:
            common = Path(_git(self.tree, "rev-parse", "--path-format=absolute", "--git-common-dir"))
            self.main_root = common.parent
        except (subprocess.CalledProcessError, FileNotFoundError):
            self.main_root = self.tree
        self.file_values = {}
        cfg_path = os.environ.get("RRTEST_CONFIG") or str(
            Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config") / "renegade-redux" / "rrtest.ini")
        self.config_file = Path(cfg_path).expanduser()
        if self.config_file.exists():
            parser = configparser.ConfigParser(interpolation=None)
            parser.read(self.config_file)
            if parser.has_section("rrtest"):
                self.file_values = dict(parser.items("rrtest"))
        self.sources = {}
        v = self._resolve
        self.steam_root = Path(v("steam_root", lambda: str(Path.home() / ".local/share/Steam")))
        self.app_id = v("app_id", lambda: DEFAULT_APP_ID)
        self.compat_data = Path(v("compat_data", lambda: str(self.steam_root / "steamapps/compatdata" / self.app_id)))
        self.game_dir = Path(v("game_dir", lambda: str(self.compat_data / GAME_SUBDIR)))
        self.proton = v("proton", self._discover_proton)
        self.vcpkg_root = Path(v("vcpkg_root", lambda: os.environ.get("VCPKG_ROOT") or str(Path.home() / "vcpkg")))
        self.vcpkg_installed = Path(v("vcpkg_installed", lambda: str(self.main_root / "build/xwin/vcpkg_installed")))
        self.xwin_dir = Path(v("xwin_dir", lambda: os.environ.get("XWIN_DIR") or str(Path.home() / ".xwin")))
        self.media_sdk = Path(v("media_sdk", lambda: str(self.main_root / "build/xwin/media_sdk")))
        self.results_dir = Path(v("results_dir", lambda: str(self.main_root / "build/rrtest")))
        self.lock_file = Path(v("lock_file", lambda: DEFAULT_LOCK))
        slots = v("slots", lambda: "2")
        if not slots.isdigit() or not 1 <= int(slots) <= 9:
            raise ToolError(f"RRTEST_SLOTS / slots: expected 1 to 9, got {slots!r}")
        self.slots = int(slots)
        self.slot_dir = Path(v("slot_dir", lambda: str(
            Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "renegade-redux" / "rrtest-slots")))
        self.streamline_dir = Path(v("streamline_dir", lambda: str(
            Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "renegade-redux"
            / f"streamline-{STREAMLINE_VERSION}")))
        self.fidelityfx_dir = Path(v("fidelityfx_dir", lambda: str(
            Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "renegade-redux"
            / f"fidelityfx-{FIDELITYFX_VERSION}")))
        self.build_dir = self.tree / "build/xwin/game"
        self.exe_name = exe_name_for_tree(self.main_root, self.tree)

    def _resolve(self, key, default):
        env = SETTINGS[key][0]
        if os.environ.get(env):
            self.sources[key] = env
            return os.path.expanduser(os.environ[env])
        if self.file_values.get(key):
            self.sources[key] = str(self.config_file)
            return os.path.expanduser(self.file_values[key])
        self.sources[key] = "default"
        return default()

    def _discover_proton(self):
        info = self.compat_data / "config_info"
        if info.exists():
            p = proton_from_config_info(info.read_text(errors="replace"))
            if p:
                return str(p)
        return ""

    def require_game(self):
        if not (self.game_dir / "renegade.exe").exists():
            raise ToolError(f"no installed game at {self.game_dir} (set RRTEST_GAME_DIR or game_dir in {self.config_file})")
        if not self.proton or not Path(self.proton).exists():
            raise ToolError(f"proton not found ({self.proton or 'not discovered'}); set RRTEST_PROTON or proton in {self.config_file}")

    def lock(self, what: str, shared: bool = False) -> GameLock:
        """The lock of one game run or change to the game folder; shared: a capture may run beside this one."""
        owner = f"pid {os.getpid()} {what} from {self.tree} at {datetime.datetime.now().isoformat(timespec='seconds')}"
        return GameLock(self.lock_file, owner, self.slots if shared and self.slots > 1 else None)


# ---------------------------------------------------------------------------------------------
# Commands
# ---------------------------------------------------------------------------------------------

def cmd_config(cfg: Config, args) -> int:
    print(f"tree         {cfg.tree}")
    print(f"main tree    {cfg.main_root}")
    print(f"config file  {cfg.config_file}{'' if cfg.config_file.exists() else ' (not present)'}")
    print(f"build dir    {cfg.build_dir}")
    print(f"exe name     {cfg.exe_name}")
    for key in SETTINGS:
        print(f"{key:<16} {getattr(cfg, key)}   [{cfg.sources.get(key)}]")
    return 0


def ensure_media_sdk(cfg: Config, force: bool = False) -> None:
    if not force and media_sdk_is_current(cfg.media_sdk, cfg.game_dir):
        return
    print(f"rrtest: generating the media SDK in {cfg.media_sdk} from {cfg.game_dir}", flush=True)
    build_media_sdk(cfg.media_sdk, cfg.game_dir, cfg.media_sdk.parent / "media_sdk_downloads")


def cmd_media_sdk(cfg: Config, args) -> int:
    ensure_media_sdk(cfg, force=args.force)
    print(f"rrtest: media SDK ready: {cfg.media_sdk} (FFmpeg {FFMPEG_TAG}, OpenAL Soft {OPENAL_TAG})")
    return 0


def cmd_build(cfg: Config, args) -> int:
    toolchain = cfg.vcpkg_root / "scripts/buildsystems/vcpkg.cmake"
    if not toolchain.exists():
        raise ToolError(f"{toolchain} not found: set RRTEST_VCPKG_ROOT")
    if not (cfg.vcpkg_installed / "x64-windows-xwin").exists():
        raise ToolError(f"{cfg.vcpkg_installed}/x64-windows-xwin missing: install the Vulkan deps once, see docs/LINUX_CROSS_BUILD.md step 1")
    env = dict(os.environ, XWIN_DIR=str(cfg.xwin_dir))
    cache = cfg.build_dir / "CMakeCache.txt"
    cache_text = cache.read_text(errors="replace") if cache.exists() else None
    cached = cached_media_mode(cache_text)
    # --media / --no-media switch; otherwise keep what the build dir was configured with (stubs for a new one).
    media = args.media if args.media is not None else bool(cached)
    if media:
        ensure_media_sdk(cfg)
    streamline = None if args.no_dlss else (cfg.streamline_dir if streamline_cmake_args(cfg.streamline_dir) else None)
    if streamline is None and not args.no_dlss:
        print(f"rrtest: no Streamline SDK in {cfg.streamline_dir}: building without DLSS/Reflex "
              "(run `rrtest.py fetch-sdk` to add them)", flush=True)
    fidelityfx = None if args.no_fsr else (cfg.fidelityfx_dir if fidelityfx_cmake_args(cfg.fidelityfx_dir) else None)
    if fidelityfx is None and not args.no_fsr:
        print(f"rrtest: no FidelityFX SDK in {cfg.fidelityfx_dir}: building without FSR "
              "(run `rrtest.py fetch-sdk fsr` to add it)", flush=True)

    # An SDK appeared, moved or was switched off since the last configure: tell cmake.
    def sdk_changed(key, sdk):
        return cache_text is not None and (cmake_cache_value(cache_text, key) or "") != (str(sdk) if sdk else "")
    sdks_changed = sdk_changed("W3D_STREAMLINE_DIR", streamline) or sdk_changed("W3D_FIDELITYFX_DIR", fidelityfx)
    if args.reconfigure or cached is None or media != cached or sdks_changed:
        configure = configure_command(cfg.tree, cfg.build_dir, toolchain, cfg.vcpkg_installed,
                                      cfg.media_sdk if media else None, streamline, fidelityfx) + args.cmake_arg
        print(f"rrtest: configuring {cfg.build_dir} ({'FFmpeg + OpenAL' if media else 'no sound/movies, stub DLLs'}, "
              f"{'DLSS/Reflex' if streamline else 'no DLSS/Reflex'}, {'FSR' if fidelityfx else 'no FSR'})", flush=True)
        subprocess.run(configure, check=True, env=env)
    build = ["cmake", "--build", str(cfg.build_dir), "--target", "renegade"]
    if args.jobs:
        build += ["-j", str(args.jobs)]
    subprocess.run(build, check=True, env=env)
    print(f"rrtest: built {cfg.build_dir / 'renegade.exe'}")
    return 0


def cmd_fetch_sdk(cfg: Config, args) -> int:
    if args.archive and args.sdk != "streamline":
        raise ToolError("--archive is a Streamline tag archive: use it with `fetch-sdk streamline`")
    if args.sdk in ("all", "streamline"):
        _fetch_streamline(cfg, args)
    if args.sdk in ("all", "fsr"):
        dest = cfg.fidelityfx_dir
        if fidelityfx_cmake_args(dest) and fidelityfx_dlls(dest) and not args.force:
            print(f"rrtest: FidelityFX SDK already in {dest} (--force to fetch again)")
        else:
            fetch_fidelityfx(dest, _download)
            print(f"rrtest: FidelityFX {FIDELITYFX_VERSION} headers and DLLs in {dest}; `rrtest.py build` now enables "
                  "FSR and `deploy` adds the DLLs to the game folder if it has none")
    return 0


def _fetch_streamline(cfg: Config, args) -> None:
    dest = cfg.streamline_dir
    if streamline_cmake_args(dest) and not args.force:
        print(f"rrtest: Streamline SDK already in {dest} (--force to fetch again)")
        return
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as d:
        archive = Path(d) / "streamline.tar.gz"
        if args.archive:
            archive = Path(args.archive)
        else:
            print(f"rrtest: downloading {STREAMLINE_URL} (~75 MB)", flush=True)
            with urllib.request.urlopen(STREAMLINE_URL) as r, open(archive, "wb") as f:
                shutil.copyfileobj(r, f)
        extract_streamline(archive, dest)
    print(f"rrtest: Streamline {STREAMLINE_VERSION} headers in {dest}; `rrtest.py build` now enables DLSS and Reflex")


def cmd_deploy(cfg: Config, args) -> int:
    cfg.require_game()
    name = args.exe or cfg.exe_name
    # A build with FSR gets the FidelityFX DLLs from fetch-sdk, if the game folder has none (the release ships none).
    cache = cfg.build_dir / "CMakeCache.txt"
    fsr_sdk = cmake_cache_value(cache.read_text(errors="replace"), "W3D_FIDELITYFX_DIR") if cache.exists() else None
    vendor = fidelityfx_dlls(Path(fsr_sdk)) if fsr_sdk else []
    if fsr_sdk and not vendor:
        print(f"rrtest: no FidelityFX DLLs in {fsr_sdk}/bin: --upscaler fsr needs them in the game folder "
              "(run `rrtest.py fetch-sdk fsr --force`)", flush=True)
    with cfg.lock(f"deploy {name}"):
        written = deploy_files(cfg.build_dir, cfg.game_dir, name, vendor,
                               font_dir=cfg.tree / "setup" / "installer" / "files" / "fonts")
    print(f"rrtest: deployed {', '.join(written)} to {cfg.game_dir}")
    return 0


def cmd_undeploy(cfg: Config, args) -> int:
    name = args.exe or cfg.exe_name
    check_deploy_name(name)
    target = cfg.game_dir / name
    with cfg.lock(f"undeploy {name}"):
        if target.exists():
            target.unlink()
            print(f"rrtest: removed {target}")
        else:
            print(f"rrtest: {target} not present")
    return 0


def _results_path(cfg: Config, name: str, force: bool) -> Path:
    check_run_name(name)
    out = cfg.results_dir / name
    if out.exists():
        if not force:
            raise ToolError(f"{out} exists: pick another name or pass --force")
        shutil.rmtree(out)
    return out


def _resolve_run(cfg: Config, ref: str) -> Path:
    p = cfg.results_dir / ref
    if RUN_NAME_RE.match(ref) and p.exists():
        return p
    p = Path(ref)
    if p.exists():
        return p.parent if p.is_file() else p
    raise ToolError(f"no run {ref!r} in {cfg.results_dir} and no such path")


def _git_state(tree: Path) -> dict:
    try:
        return {"commit": _git(tree, "rev-parse", "HEAD"), "dirty": bool(_git(tree, "status", "--porcelain"))}
    except (subprocess.CalledProcessError, FileNotFoundError):
        return {"commit": None, "dirty": None}


def _check_exe(cfg: Config, name: str) -> Path:
    check_run_exe(name)
    exe = cfg.game_dir / name
    if not exe.exists():
        raise ToolError(f"{exe} not deployed: run `rrtest.py deploy` first")
    built = cfg.build_dir / "renegade.exe"
    if name == cfg.exe_name and built.exists() and not _same_file_content(built, exe):
        print(f"rrtest: WARNING: {name} differs from {built}; run deploy to test the current build", flush=True)
    return exe


def game_command(proton, exe: Path, game_args, out_name: str, wrapper: str | None = None) -> list:
    """`proton run <exe> <args>` with {out} replaced, behind the shell-split wrapper command if given
    (e.g. a Steam launch-option wrapper such as bgmod, which runs the rest of its command line)."""
    cmd = [str(proton), "run", str(exe)] + [a.replace("{out}", out_name) for a in game_args]
    return (shlex.split(wrapper) if wrapper else []) + cmd


def wineserver_for(proton) -> Path | None:
    """The wineserver that belongs to a proton script: <proton dir>/files/bin (Proton 5+) or dist/bin (older)."""
    for sub in ("files", "dist"):
        ws = Path(proton).parent / sub / "bin" / "wineserver"
        if ws.exists():
            return ws
    return None


def stop_game(proc: subprocess.Popen, proton, compat_data: Path, grace: float = 10.0):
    """End a game that has to go: SIGTERM then SIGKILL to the launcher's process group (wrapper, proton,
    the Wine loader), then `wineserver -k` on the Proton prefix for every Wine process that left the
    group. Otherwise the game outlives the tool and holds the single instance, so the next run fails."""
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(proc.pid, sig)
        except ProcessLookupError:
            break
        try:
            proc.wait(timeout=grace)
            if sig == signal.SIGTERM:
                # The launcher left; children that ignore SIGTERM may still run in its group.
                os.killpg(proc.pid, signal.SIGKILL)
            break
        except subprocess.TimeoutExpired:
            continue
        except ProcessLookupError:
            break
    ws = wineserver_for(proton)
    if ws is None:
        print(f"rrtest: WARNING: no wineserver next to {proton}; Wine processes of the game may still run", flush=True)
        return
    env = dict(os.environ, WINEPREFIX=str(Path(compat_data) / "pfx"))
    try:
        subprocess.run([str(ws), "-k"], env=env, timeout=30)
    except (OSError, subprocess.TimeoutExpired) as e:
        print(f"rrtest: WARNING: `{ws} -k` failed ({e}); Wine processes of the game may still run", flush=True)


def run_game_process(cmd, cwd, env: dict, timeout: float, proton, compat_data: Path, grace: float = 10.0) -> int:
    """Run the game command in its own session and return its exit code. On timeout (ToolError) or an
    interrupt such as Ctrl+C the game is ended first (stop_game), so it does not outlive the tool."""
    proc = subprocess.Popen(cmd, cwd=cwd, env=env, start_new_session=True)
    try:
        return proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        print(f"rrtest: game did not exit within {timeout:.0f} s, ending it", flush=True)
        stop_game(proc, proton, compat_data, grace)
        raise ToolError(f"game did not exit within {timeout:.0f} s (ended it and the Wine processes of the prefix)")
    except BaseException:
        stop_game(proc, proton, compat_data, grace)
        raise


def run_game(cfg: Config, exe_name: str, game_args, extra_env: dict, out_dir: Path, timeout: float,
             wrapper: str | None = None) -> int:
    """Start exe_name under Proton (caller holds the lock). Moves the game's output dir and _vulkan.log
    into out_dir. Returns the process exit code."""
    exe = _check_exe(cfg, exe_name)
    game_out = cfg.game_dir / f"rrtest_{out_dir.name}"
    if game_out.exists():
        shutil.rmtree(game_out)
    vlog = cfg.game_dir / VULKAN_LOG
    if vlog.exists():
        # Not ours (a manual run that was not renamed): keep the latest one instead of losing it.
        os.replace(vlog, cfg.game_dir / (VULKAN_LOG + ".before-rrtest"))
    before = {p.name for p in cfg.game_dir.iterdir()}
    start = time.time()
    env = dict(os.environ)
    env.update({
        "STEAM_COMPAT_DATA_PATH": str(cfg.compat_data),
        "STEAM_COMPAT_CLIENT_INSTALL_PATH": str(cfg.steam_root),
        "SteamAppId": cfg.app_id, "SteamGameId": cfg.app_id,
    })
    env.update(extra_env)
    cmd = game_command(cfg.proton, exe, game_args, game_out.name, wrapper)
    print("rrtest: " + " ".join(f"{k}={v}" for k, v in extra_env.items()) + (f" [{wrapper}]" if wrapper else "")
          + " " + " ".join(game_command(cfg.proton, exe, game_args, game_out.name)[2:]), flush=True)
    code = run_game_process(cmd, cfg.game_dir, env, timeout, cfg.proton, cfg.compat_data)
    if code != 0:
        print(f"rrtest: note: game exit code {code} (the results below are still read)", flush=True)
    out_dir.mkdir(parents=True, exist_ok=True)
    if game_out.exists():
        for item in game_out.iterdir():
            shutil.move(str(item), str(out_dir / item.name))
        game_out.rmdir()
    if vlog.exists():
        shutil.move(str(vlog), str(out_dir / "vulkan.log"))
    store_game_files(cfg.game_dir, before, start, out_dir)
    return code


def _game_meta(cfg: Config, args, exe_name: str, env: dict, game_args) -> dict:
    exe = cfg.game_dir / exe_name
    return {
        "name": getattr(args, "name", None),
        "date": datetime.datetime.now().isoformat(timespec="seconds"),
        "tree": str(cfg.tree), "git": _git_state(cfg.tree),
        "exe": exe_name, "exe_sha256": sha256(exe)[:16] if exe.exists() else None,
        "map": args.map, "env": env, "game_args": game_args, "wrapper": args.wrapper,
    }


def star_out_of_map(manifest: str) -> str | None:
    """The capture.txt line of a run whose player fell out of the map (rendercapture.cpp), or None."""
    for line in manifest.splitlines():
        if line.startswith("error star out of the map"):
            return line
    return None


def summarize_bench(out: Path, skip: int) -> dict:
    play = out / "play.log"
    vlog = out / "vulkan.log"
    if not play.exists():
        raise ToolError(f"{play} missing: the run did not reach --capture-play (see {vlog})")
    manifest = out / "capture.txt"
    return {
        "play": play_stats(parse_play_log(play.read_text(errors="replace")), skip=skip),
        "vulkan": parse_vulkan_log(vlog.read_text(errors="replace")) if vlog.exists() else parse_vulkan_log(""),
        "star_out_of_map": star_out_of_map(manifest.read_text(errors="replace")) if manifest.exists() else None,
    }


def print_bench(summary: dict):
    p, v = summary["play"], summary["vulkan"]
    print(f"\n{summary['name']}: {p['frames']} frames, {v['render_resolution']} (output {v['output_resolution']})")
    print(f"  frame avg {_fmt(p['avg_ms'])} ms  p50 {_fmt(p['p50_ms'])}  p99 {_fmt(p['p99_ms'])}  fps {_fmt(p['fps'])}")
    print(f"  perf frame {_fmt(v['perf_frame_ms'])} ms  fence wait {_fmt(v['fence_ms'])} ms  RT total {_fmt(v['rt_total_ms'])} ms")
    if v.get("ring_peak_mb") is not None:
        print(f"  frame ring peak {v['ring_peak_mb']:.1f} MB, {v['ring_flushes']} flushes; "
              f"staging peak {v['staging_peak_mb']:.1f} MB, {v['staging_flushes']} flushes")
    if v.get("draws_per_frame") is not None:
        print(f"  draws {v['draws_per_frame']:.0f}/frame, copied {v['copied_mb_per_frame']:.2f} MB/frame, "
              f"CPU in draws {v['draw_cpu_ms']:.3f} ms/frame"
              + (f" (copies {v['draw_copy_ms']:.3f})" if v.get("draw_copy_ms") is not None else ""))
    if v.get("triangles_per_frame") is not None:
        print(f"  triangles {v['triangles_per_frame']:.0f}/frame (world pass), tessellated draws {v['tess_draws_per_frame']:.0f}/frame")
    if v.get("welds_per_frame") is not None:
        print(f"  smooth silhouette welds {v['welds_per_frame']:.1f}/frame, {v['weld_vertices_per_frame']:.0f} vertices/frame, "
              f"CPU {v['weld_ms']:.3f} ms/frame")
    if v["rt_passes"]:
        print("  RT passes: " + ", ".join(f"{k} {val:.2f}" for k, val in v["rt_passes"].items() if val >= 0.005))
    if p["focus_lost"]:
        print("  WARNING: focus lost during the run")
    if summary.get("star_out_of_map"):
        print(f"  WARNING: the player fell out of the map, the run does not show the spawn ({summary['star_out_of_map']})")


def parse_views_file(path: Path) -> list[str]:
    """View names of a harness views file (`name eye_x eye_y eye_z target_x target_y target_z`, `#` comments),
    read like rendercapture.cpp's Load_Views_File does."""
    names = []
    for line in path.read_text(errors="replace").splitlines():
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) >= 7:
            try:
                [float(x) for x in parts[1:7]]
            except ValueError:
                continue
            names.append(parts[0])
    return names


def expected_images(entry: dict) -> int:
    """Images one capture of a set entry gives: one per view, or with OPENW3D_CAPTURE_SEQUENCE="start count step [late]"
    the sequence count (seq_000.tga ..., the camera at the first view), plus one with a late frame above 0."""
    seq = (entry.get("env") or {}).get("OPENW3D_CAPTURE_SEQUENCE")
    if seq:
        parts = seq.split()
        if len(parts) in (3, 4) and parts[1].isdigit():
            late = len(parts) == 4 and parts[3].isdigit() and int(parts[3]) > 0
            return int(parts[1]) + (1 if late else 0)
    return len(parse_views_file(entry["views"]))


def load_visual_set(path: Path) -> list[dict]:
    """Read and check a visual test set manifest: {"entries": [{"key", "map", "views", "env"?, "note"?}]}.
    `views` is made absolute (relative to the manifest folder)."""
    path = Path(path)
    try:
        data = json.loads(path.read_text())
    except (OSError, ValueError) as e:
        raise ToolError(f"cannot read visual set {path}: {e}")
    entries = data.get("entries") if isinstance(data, dict) else None
    if not isinstance(entries, list) or not entries:
        raise ToolError(f"{path}: no entries")
    seen = set()
    result = []
    for e in entries:
        if not isinstance(e, dict):
            raise ToolError(f"{path}: entry {e!r} is not an object")
        unknown = set(e) - VISUAL_SET_FIELDS
        if unknown:
            raise ToolError(f"{path}: unknown field(s) {', '.join(sorted(unknown))} in entry {e.get('key')!r}")
        for field in ("key", "map", "views"):
            if not isinstance(e.get(field), str) or not e[field]:
                raise ToolError(f"{path}: entry {e.get('key')!r} lacks {field!r}")
        key = e["key"]
        if not RUN_NAME_RE.match(key) or key in seen:
            raise ToolError(f"{path}: bad or duplicate key {key!r}")
        seen.add(key)
        env = e.get("env") or {}
        if not isinstance(env, dict) or not all(isinstance(k, str) and isinstance(v, str) for k, v in env.items()):
            raise ToolError(f"{path}: env of {key!r} must map strings to strings")
        views = (path.parent / e["views"]).resolve()
        if not views.is_file():
            raise ToolError(f"{path}: views file of {key!r} missing: {views}")
        if not parse_views_file(views):
            raise ToolError(f"{path}: views file of {key!r} has no views: {views}")
        result.append({"key": key, "map": e["map"], "views": views, "env": dict(env), "note": e.get("note", "")})
    return result


def stage_views_file(cfg: Config, views: Path, run_name: str) -> str:
    """Copy a views file into the game folder (the game's working directory) and return its bare name, so the
    game gets a path without spaces, '&' or Wine path mapping. Overwrites a stale copy; the caller removes it."""
    check_run_name(run_name)
    views = Path(views)
    if not views.is_file():
        raise ToolError(f"views file {views} missing")
    name = f"rrtest_views_{run_name}.txt"
    shutil.copyfile(views, cfg.game_dir / name)
    return name


def _unstage(cfg: Config, name: str | None):
    if name:
        try:
            (cfg.game_dir / name).unlink()
        except FileNotFoundError:
            pass


def stage_data_files(cfg: Config, stage_dir) -> list[Path]:
    """Copy the loose files of stage_dir (e.g. generated .w3d meshes) into <game_dir>/Data for one run and return
    the copies; the caller removes them with unstage_data_files. A file that already exists in Data is refused
    before anything is copied, so the player's own loose files are never overwritten or removed."""
    src = Path(stage_dir)
    if not src.is_dir():
        raise ToolError(f"--stage-dir {src}: no such folder")
    files = sorted(p for p in src.iterdir() if p.is_file())
    if not files:
        raise ToolError(f"--stage-dir {src}: no files to stage")
    data = cfg.game_dir / "Data"
    lower = {p.name.lower() for p in data.iterdir()} if data.is_dir() else set()
    clash = [p.name for p in files if p.name.lower() in lower]
    if clash:
        raise ToolError(f"--stage-dir: {', '.join(clash)} already in {data}; refusing to overwrite the game's files")
    data.mkdir(exist_ok=True)
    # Named first, then copied, so a run that prepares its slot from this folder can leave them out (slot_config).
    note = cfg.game_dir / STAGED_LIST
    note.write_text("".join(p.name + "\n" for p in files))
    staged = [note]
    try:
        for p in files:
            dst = data / p.name
            shutil.copyfile(p, dst)
            staged.append(dst)
    except BaseException:
        unstage_data_files(staged)
        raise
    return staged


def unstage_data_files(staged):
    for p in reversed(staged or ()):    # the list of names last
        try:
            p.unlink()
        except FileNotFoundError:
            pass


def cmd_bench(cfg: Config, args) -> int:
    cfg.require_game()
    exe_name = args.exe or cfg.exe_name
    env = dict(BENCH_ENV)
    env.update(parse_env(args.env))
    game_args = ["--max-fps", "0", "--reflex", "off", "--capture-map", args.map, "--capture-out", "{out}",
                 "--capture-play", str(args.seconds)] + args.game_args
    out = _results_path(cfg, args.name, args.force)
    attempts = 0
    staged = None
    data_files = []
    with cfg.lock(f"bench {args.name}"):
        try:
            if getattr(args, "stage_dir", None):
                data_files = stage_data_files(cfg, args.stage_dir)
            if getattr(args, "views", None):
                staged = stage_views_file(cfg, Path(args.views), args.name)
                game_args += ["--capture-views", staged]
            while True:
                attempts += 1
                code = run_game(cfg, exe_name, game_args, env, out, timeout=args.seconds + 300, wrapper=args.wrapper)
                summary = summarize_bench(out, args.skip)
                if not summary["play"]["focus_lost"] or args.no_retry or attempts >= 2:
                    break
                print("rrtest: focus lost during the run (play.log), retrying once. Do not touch the game window.", flush=True)
                shutil.rmtree(out)
        finally:
            _unstage(cfg, staged)
            unstage_data_files(data_files)
    summary = {**_game_meta(cfg, args, exe_name, env, game_args), "seconds": args.seconds, "attempts": attempts,
               "exit_code": code, **summary}
    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print_bench(summary)
    print(f"  stored in {out}")
    if summary["play"]["focus_lost"]:
        return 3
    return 4 if summary["star_out_of_map"] else 0


def run_capture(cfg: Config, args, out: Path, label: str, map_name: str, env: dict, views: Path | None,
                stage_name: str, exclusive: bool = False, collect: dict | None = None) -> tuple[bool, int, int]:
    """One render capture into out (the only place a capture is started): views file staged for the run and
    removed afterwards, the game lock held for this one run. It shares the machine with a second capture unless
    exclusive, --exclusive or something that measures time asks for it alone. collect: file the game writes into its
    folder -> name in out to move it to. Returns (ok, number of images, exit code)."""
    exe_name = args.exe or cfg.exe_name
    game_args = ["--capture-map", map_name, "--capture-out", "{out}"]
    staged = None
    data_files = []
    alone = exclusive or getattr(args, "exclusive", False) or measures_time({**os.environ, **env}, args.game_args)
    with cfg.lock(f"capture {label}", shared=not alone) as lock:
        run_cfg = slot_config(cfg, lock.slot, exe_name)
        try:
            if getattr(args, "stage_dir", None):
                data_files = stage_data_files(run_cfg, args.stage_dir)
            if views is not None:
                staged = stage_views_file(run_cfg, views, stage_name)
                game_args += ["--capture-views", staged]
            game_args += args.game_args
            # OPENW3D_CAPTURE_TIMEOUT raises the harness's own 300 s limit for long sequences; keep 300 s above it.
            limit = max(600.0, float(env.get("OPENW3D_CAPTURE_TIMEOUT", 0) or 0) + 300.0)
            code = run_game(run_cfg, exe_name, game_args, env, out, timeout=limit, wrapper=args.wrapper)
            for name, to in (collect or {}).items():
                if (run_cfg.game_dir / name).is_file():
                    shutil.move(str(run_cfg.game_dir / name), str(out / to))
        finally:
            _unstage(run_cfg, staged)
            unstage_data_files(data_files)
        meta = {**_game_meta(run_cfg, args, exe_name, env, game_args), "name": label, "map": map_name, "exit_code": code,
                "slot": lock.slot}
    if views is not None:
        meta["views_file"] = str(views)
    if getattr(args, "stage_dir", None):
        meta["stage_dir"] = str(args.stage_dir)
    (out / "summary.json").write_text(json.dumps(meta, indent=2) + "\n")
    capture_txt = out / "capture.txt"
    ok = capture_txt.exists() and "result OK" in capture_txt.read_text(errors="replace")
    images = len(list(out.glob("*.tga")))
    print(f"rrtest: capture {label}: {'OK' if ok else 'FAILED'}, {images} views in {out}", flush=True)
    return ok, images, code


def cmd_capture(cfg: Config, args) -> int:
    cfg.require_game()
    out = _results_path(cfg, args.name, args.force)
    views = Path(args.views) if getattr(args, "views", None) else None
    ok, _, _ = run_capture(cfg, args, out, args.name, args.map, parse_env(args.env), views, args.name)
    return 0 if ok else 1


def cmd_capture_set(cfg: Config, args) -> int:
    cfg.require_game()
    entries = load_visual_set(Path(args.set) if args.set else cfg.tree / VISUAL_SET)
    if args.only:
        unknown = set(args.only) - {e["key"] for e in entries}
        if unknown:
            raise ToolError(f"--only: no entry {', '.join(sorted(unknown))} in the set "
                            f"({', '.join(e['key'] for e in entries)})")
        entries = [e for e in entries if e["key"] in args.only]
    root = _results_path(cfg, args.name, args.force)
    root.mkdir(parents=True)
    cli_env = parse_env(args.env)
    results = {}
    for e in entries:
        env = {**e["env"], **cli_env}
        out = root / e["key"]
        try:
            ok, images, code = run_capture(cfg, args, out, f"{args.name}/{e['key']}", e["map"], env, e["views"],
                                           f"{args.name}_{e['key']}")
            want = expected_images(e)
            if ok and images != want:
                print(f"rrtest: {e['key']}: {images} images, expected {want}", flush=True)
                ok = False
            results[e["key"]] = {"ok": ok, "views": images, "exit_code": code}
        except ToolError as err:
            print(f"rrtest: {e['key']}: FAILED: {err}", flush=True)
            results[e["key"]] = {"ok": False, "views": 0, "exit_code": None, "error": str(err)}
    data = {"entries": results, "game_args": args.game_args, "env": cli_env, "exe": args.exe or cfg.exe_name,
            "date": datetime.datetime.now().isoformat(timespec="seconds"), "git": _git_state(cfg.tree)}
    (root / "set.json").write_text(json.dumps(data, indent=2) + "\n")
    print(f"\nrrtest: capture-set {args.name}:")
    for key, r in results.items():
        print(f"  {key:10} {'OK' if r['ok'] else 'FAILED'}  {r['views']} views")
    print(f"  stored in {root}")
    return 0 if all(r["ok"] for r in results.values()) else 1


def _rendiff(cfg: Config, a: Path, b: Path, out: Path) -> list[dict]:
    script = cfg.tree / "tests/render/rendiff.py"
    report = out / "diff.json"
    proc = subprocess.run([sys.executable, "-I", str(script), str(a), str(b), "--out", str(out), "--json", str(report)],
                          capture_output=True, text=True)
    if proc.returncode not in (0, 1) or not report.exists():
        raise ToolError(f"rendiff.py failed ({proc.returncode}): {proc.stderr.strip()}")
    return json.loads(report.read_text())["views"]


def within_noise(v: dict, n: dict) -> bool:
    """A view diff counts as noise if it stays near the same view's diff between two runs of one build."""
    return (v["changed_pct"] <= n["changed_pct"] * 1.5 + 0.1 and v["max_diff"] <= max(n["max_diff"], 8)
            and v["mean"] <= n["mean"] * 1.5 + 0.01)


# live-check: an option changed mid-run (OPENW3D_TEST_OPTION) against fresh starts with the new value.
LIVE_SEQUENCE = "100 2 300"		# frames 100 (before the change at 150) and 400 (after it)
LIVE_CHANGE_FRAME = 150
LIVE_REPEAT_EVERY = 60
LIVE_VIEWS = "tests/render/visual_set/islands.views"
LIVE_APPLY_MS_MAX = 2000.0
# Lowest mean error match assumes between two separate starts: fresh and fresh2 can come out bit-identical while
# another start (the toggle run) differs from them by a uniform grain of 1.1 to 1.7/255 (no-op toggles on
# int_npwr_door, islands_nod_ref, field_shadow_wall), so a zero noise pair alone would fail match on no-op options.
LIVE_NOISE_MEAN_FLOOR = 1.0
APPLY_LINE_RE = re.compile(r"options: applied groups 0x([0-9a-fA-F]+) failed 0x([0-9a-fA-F]+) in ([0-9.]+) ms, "
                           r"gpu bytes (\d+), images (\d+)")


def live_verdict(before_after: dict, after_fresh: dict, noise: dict) -> dict:
    """rendiff --json results (mean, changed_pct) of a live check. match: the live-toggled frame is as close to a fresh
    start with the new value as two fresh starts are to each other (plus a tolerance), the noise mean at least
    LIVE_NOISE_MEAN_FLOOR (run-to-run grain the fresh pair can miss). visible: the change itself shows in the frame
    beyond that noise."""
    match = (after_fresh["mean"] <= max(noise["mean"], LIVE_NOISE_MEAN_FLOOR) + 1.0
             and after_fresh["changed_pct"] <= noise["changed_pct"] + 2.0)
    visible = (before_after["mean"] > noise["mean"] + 0.5 or before_after["changed_pct"] > noise["changed_pct"] + 1.0)
    return {"match": match, "visible": visible}


def leak_verdict(first: dict, last: dict) -> bool:
    """True (a leak) when GPU memory grew by more than 1 % or the live image count grew at all."""
    return last["gpu_bytes"] > first["gpu_bytes"] * 1.01 or last["images"] > first["images"]


def live_check_envs(key: str, value: str, old: str, repeat: int | None = None) -> dict:
    """Game environment per run of a live check: 'toggle' starts with key=old and changes it to value at frame 150;
    'fresh' and 'fresh2' start with key=value, 'old' with key=old (the same frame without the change: what the
    option changes, free of what moves in the scene between frames 100 and 400). With repeat only 'toggle', which then flips back and forth repeat
    times every 60 frames (leak run), its sequence long enough to see them all."""
    common = {"OPENW3D_VK_VALIDATION": "1", "OPENW3D_CAPTURE_SEQUENCE": LIVE_SEQUENCE, "OPENW3D_CAPTURE_SEQUENCE_VIEW": "1"}
    toggle = {**common, "OPENW3D_TEST_OPTION_INIT": f"{key}={old}",
              "OPENW3D_TEST_OPTION": f"{LIVE_CHANGE_FRAME} {key}={value}"}
    if repeat is not None:
        end = LIVE_CHANGE_FRAME + (repeat + 1) * LIVE_REPEAT_EVERY + 100
        toggle["OPENW3D_TEST_OPTION_REPEAT"] = f"{repeat} {LIVE_REPEAT_EVERY}"
        toggle["OPENW3D_CAPTURE_SEQUENCE"] = f"100 2 {end - 100}"
        return {"toggle": toggle}
    fresh = {**common, "OPENW3D_TEST_OPTION_INIT": f"{key}={value}"}
    old_run = {**common, "OPENW3D_TEST_OPTION_INIT": f"{key}={old}"}
    return {"toggle": toggle, "fresh": dict(fresh), "fresh2": dict(fresh), "old": old_run}


def leak_samples(applied: list):
    """The two apply lines a leak run compares: the third (the first apply logs before what the new value creates on
    demand in the next frames exists; the third is the first one after a full round trip) and the last one that leaves
    the option at the same value. None with fewer than five applies."""
    if len(applied) < 5:
        return None
    last = len(applied) - 1 if (len(applied) - 1) % 2 == 0 else len(applied) - 2
    return applied[2], applied[last]


def leak_check(applied: list):
    """Leak verdict of a leak run's apply lines. A leak grows with every round trip; a one-time step (the scene
    streams textures in or out while the camera holds its view, as on islands_shadow_wall around flip 10) grows in one
    or two of them and then stays flat. So the first/last size check of leak_verdict only counts when GPU memory or the
    image count also grew in more than half of the round trips: each apply against the one two before (same option
    value), from the third apply on. None with fewer than five applies."""
    samples = leak_samples(applied)
    if samples is None:
        return None
    pairs = [(applied[i - 2], applied[i]) for i in range(4, len(applied))]
    growing = sum(1 for a, b in pairs if b["gpu_bytes"] > a["gpu_bytes"] or b["images"] > a["images"])
    grew = leak_verdict(*samples)
    return {"first": samples[0], "last": samples[1], "grew": grew, "round_trips": len(pairs),
            "growing_round_trips": growing, "leak": grew and growing * 2 > len(pairs)}


def parse_apply_lines(text: str) -> dict:
    """The device's live apply lines in a vulkan.log: how often it skipped (nothing to rebuild) and every apply."""
    applied = []
    for m in APPLY_LINE_RE.finditer(text):
        applied.append({"groups": int(m.group(1), 16), "failed": int(m.group(2), 16), "ms": float(m.group(3)),
                        "gpu_bytes": int(m.group(4)), "images": int(m.group(5))})
    return {"skipped": text.count("options: apply skipped"), "applied": applied}


def count_validation_errors(text: str) -> int:
    return text.count("Validation Error")


def cmd_diff(cfg: Config, args) -> int:
    a, b = _resolve_run(cfg, args.a), _resolve_run(cfg, args.b)
    out = Path(args.out) if args.out else cfg.results_dir / f"diff_{a.name}_vs_{b.name}"
    print(f"rrtest: comparing {a} with {b} (takes a while, pure Python)", flush=True)
    views = _rendiff(cfg, a, b, out)
    noise = None
    if args.noise:
        na, nb = (_resolve_run(cfg, r) for r in args.noise)
        noise_out = cfg.results_dir / f"diff_{na.name}_vs_{nb.name}"
        print(f"rrtest: noise reference {na} with {nb}", flush=True)
        noise = {v["view"]: v for v in _rendiff(cfg, na, nb, noise_out)}

    def cells(v):
        if v.get("mean") is None:
            return f"{v.get('result')} | | "
        return f"{v['mean']:.3f} | {v['changed_pct']:.3f} | {v['max_diff']}"

    head = "| view | mean err | > 8/255 % | max diff |"
    sep = "|---|---:|---:|---:|"
    if noise:
        head += " noise mean | noise > 8 % | noise max | within noise |"
        sep += "---:|---:|---:|---|"
    lines = [f"diff {a.name} vs {b.name}" + (f" (noise: {args.noise[0]} vs {args.noise[1]})" if noise else ""), "", head, sep]
    exceeded = False
    for v in views:
        line = f"| {v['view']} | {cells(v)} |"
        if noise:
            n = noise.get(v["view"], {})
            within = "?"
            if v.get("mean") is not None and n.get("mean") is not None:
                ok = within_noise(v, n)
                within = "yes" if ok else "NO"
                exceeded = exceeded or not ok
            line += f" {cells(n)} | {within} |"
        lines.append(line)
    measured = [v for v in views if v.get("mean") is not None]
    if measured:
        lines.append("")
        lines.append(f"overall: max diff {max(v['max_diff'] for v in measured)}/255, "
                     f"pixels > 8/255 at most {max(v['changed_pct'] for v in measured):.3f} %, "
                     f"mean error at most {max(v['mean'] for v in measured):.3f}")
    text = "\n".join(lines)
    (out / "summary.md").write_text(text + "\n")
    print(text)
    print(f"\nreport and heatmaps: {out}")
    if len(measured) != len(views):
        return 1
    return 1 if exceeded else 0


def stage_live_ini(cfg: Config, run_name: str) -> str:
    """A private copy of the game folder's openw3d.ini (empty if there is none) for one live-check run, so the option
    the test hook sets (cUserOptions writes the INI) never reaches the player's file. Returns its bare name."""
    check_run_name(run_name)
    name = f"rrtest_ini_{run_name}.ini"
    src = cfg.game_dir / "openw3d.ini"
    dst = cfg.game_dir / name
    if src.is_file():
        shutil.copyfile(src, dst)
    else:
        dst.write_text("")
    return name


def _live_rendiff(cfg: Config, out: Path, a: Path, b: Path, label: str, view: str) -> dict:
    """rendiff of two single images (copied as <view>.tga into folders of their own); the view's result row."""
    dirs = []
    for side, img in (("a", a), ("b", b)):
        d = out / "cmp" / f"{label}_{side}"
        d.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(img, d / f"{view}.tga")
        dirs.append(d)
    rows = _rendiff(cfg, dirs[0], dirs[1], out / "rendiff" / label)
    if not rows or rows[0].get("mean") is None:
        raise ToolError(f"rendiff {label}: no result ({rows[0].get('result') if rows else 'no rows'})")
    return rows[0]


def cmd_live_check(cfg: Config, args) -> int:
    cfg.require_game()
    views = Path(args.views) if args.views else cfg.tree / LIVE_VIEWS
    names = parse_views_file(views)
    view = args.view or (names[0] if names else None)
    if view not in names:
        raise ToolError(f"view {view!r} not in {views} ({', '.join(names)})")
    out = Path(args.out).expanduser() if args.out else cfg.results_dir / f"live_{args.key}_{args.value}"
    if out.exists():
        if not args.force:
            raise ToolError(f"{out} exists: pick another --out or pass --force")
        shutil.rmtree(out)
    out.mkdir(parents=True)
    line = next(l for l in views.read_text(errors="replace").splitlines() if l.split()[:1] == [view])
    view_file = out / "view.views"
    view_file.write_text(line + "\n")
    tag = re.sub(r"[^A-Za-z0-9._-]", "_", f"live_{args.key}_{args.value}_{os.getpid()}")
    envs = live_check_envs(args.key, args.value, args.from_value, args.repeat)
    cli_env = parse_env(args.env)
    runs = {}
    for name, env in envs.items():
        env = {**env, **cli_env}
        ini = stage_live_ini(cfg, f"{tag}_{name}")
        env["OPENW3D_CONFIG_INI"] = ini
        try:
            ok, images, code = run_capture(cfg, args, out / name, f"{tag}/{name}", args.map, env, view_file, f"{tag}_{name}",
                                           exclusive=True)      # apply_ms is a time
        finally:
            _unstage(cfg, ini)
        runs[name] = {"ok": ok and images >= 2, "images": images, "exit_code": code}
    log = out / "toggle" / "vulkan.log"
    log_text = log.read_text(errors="replace") if log.exists() else ""
    apply = parse_apply_lines(log_text)
    verdict = {"key": args.key, "value": args.value, "from": args.from_value, "view": view, "map": args.map,
               "game_args": args.game_args, "env": cli_env, "runs": runs,
               "validation_errors": count_validation_errors(log_text), "apply_skipped": apply["skipped"],
               "applies": len(apply["applied"]), "apply_ms": max((a["ms"] for a in apply["applied"]), default=None),
               "failed_groups": [hex(a["failed"]) for a in apply["applied"] if a["failed"]]}
    good = all(r["ok"] for r in runs.values()) and verdict["validation_errors"] == 0 and not verdict["failed_groups"]
    if verdict["apply_ms"] is not None and verdict["apply_ms"] > LIVE_APPLY_MS_MAX:
        good = False
    if args.repeat is not None:
        info = leak_check(apply["applied"])
        if info is not None:
            verdict.update(info)
        else:
            verdict["leak"] = None
            good = False
        good = good and verdict["leak"] is False
    elif all(r["ok"] for r in runs.values()):
        seq = {name: sorted((out / name).glob("seq_*.tga")) for name in runs}
        images = {"before": seq["toggle"][0], "after": seq["toggle"][-1], "fresh": seq["fresh"][-1],
                  "fresh2": seq["fresh2"][-1], "old": seq["old"][-1]}
        for label, img in images.items():
            shutil.copyfile(img, out / f"{label}.tga")
        print("rrtest: comparing the captures (takes a while, pure Python)", flush=True)
        ba = _live_rendiff(cfg, out, images["before"], images["after"], "before_after", view)
        change = _live_rendiff(cfg, out, images["old"], images["fresh"], "old_fresh", view)
        af = _live_rendiff(cfg, out, images["after"], images["fresh"], "after_fresh", view)
        noise = _live_rendiff(cfg, out, images["fresh"], images["fresh2"], "fresh_fresh2", view)
        # visible from old vs fresh (both frame 400): before/after also holds what moved in the scene between frames.
        verdict.update({"before_after": ba, "old_fresh": change, "after_fresh": af, "noise": noise,
                        **live_verdict(change, af, noise)})
        good = good and verdict["match"]
    verdict["ok"] = good
    (out / "verdict.json").write_text(json.dumps(verdict, indent=2) + "\n")
    print(json.dumps({k: verdict.get(k) for k in ("ok", "match", "visible", "leak", "validation_errors", "apply_ms",
                                                  "apply_skipped", "failed_groups")}, indent=2))
    print(f"  stored in {out}")
    return 0 if good else 1


# lan-check: a listen-server host and a joining client on this machine (docs/RHI_DESIGN.md, "Checked in a two-client
# LAN match"). The client runs from a second game folder (symlinks to the first, own copies of the exe and DLLs) so the
# two _vulkan.log files stay apart; both get OPENW3D_SECOND_INSTANCE and a private windowed INI, because two fullscreen
# or borderless instances on one screen leave the client stuck before the main menu.
LAN_MARKER = "rrtest_lan_second_folder"	# marks a second game folder as the tool's own (the only kind it deletes)
LAN_INI = "rrtest_ini_lan.ini"
LAN_NET_LOG = "rrtest_lan_net.log"
LAN_SEQUENCE = "300 6 300"				# client captures at frames 300 ... 1800
LAN_CHANGE_FRAME = 750
LAN_BACK_FRAME = 1350
LAN_NET_TICK_RE = re.compile(r"^T (\d+) map (\S+) out (\d+) in (\d+)\s*$")
LAN_NET_OBJECT_RE = re.compile(r"^O \S+ ([SV]) ")


def parse_net_log(text: str) -> list[dict]:
    """The ticks of an OPENW3D_NET_TEST_LOG (Code/Commando/nettest.h): one 'T <ms> map <map> out <bytes> in <bytes>'
    line a second, then one 'O <id> <S|V> x y z health armour' line per soldier or vehicle. Other lines are skipped."""
    ticks = []
    for line in text.splitlines():
        m = LAN_NET_TICK_RE.match(line)
        if m:
            ticks.append({"ms": int(m.group(1)), "map": m.group(2), "out": int(m.group(3)), "in": int(m.group(4)),
                          "soldiers": 0, "vehicles": 0})
            continue
        m = LAN_NET_OBJECT_RE.match(line)
        if m and ticks:
            ticks[-1]["soldiers" if m.group(1) == "S" else "vehicles"] += 1
    return ticks


def lan_presence(ticks: list[dict], players: int) -> dict:
    """How long every player was in the match: ticks with at least `players` soldiers, the longest unbroken run of
    them and whether there was a gap (more such ticks than the longest run), plus the peak outgoing bandwidth."""
    with_all = run = longest = 0
    for t in ticks:
        if t["soldiers"] >= players:
            with_all += 1
            run += 1
            longest = max(longest, run)
        else:
            run = 0
    return {"ticks": len(ticks), "ticks_with_all": with_all, "longest_run": longest, "gap": with_all > longest,
            "out_max": max((t["out"] for t in ticks), default=0)}


def windowed_ini(text: str, width: int, height: int) -> str:
    """The INI text with Width, Height, Windowed=1 and Borderless=0 in [RenderDevice]: keys there are replaced, missing
    ones added at the end of the section, the section added if there is none. Other sections stay as they are."""
    want = {"Width": str(width), "Height": str(height), "Windowed": "1", "Borderless": "0"}
    lines = text.splitlines()
    start = next((i for i, l in enumerate(lines) if l.strip().lower() == "[renderdevice]"), None)
    if start is None:
        if lines and lines[-1].strip():
            lines.append("")
        lines.append("[RenderDevice]")
        lines += [f"{k}={v}" for k, v in want.items()]
        return "\n".join(lines) + "\n"
    end = next((i for i in range(start + 1, len(lines)) if lines[i].lstrip().startswith("[")), len(lines))
    missing = dict(want)
    for i in range(start + 1, end):
        key = lines[i].split("=", 1)[0].strip()
        if "=" in lines[i] and key in missing:
            lines[i] = f"{key}={missing.pop(key)}"
    insert = end
    while insert > start + 1 and not lines[insert - 1].strip():
        insert -= 1
    lines[insert:insert] = [f"{k}={v}" for k, v in missing.items()]
    return "\n".join(lines) + "\n"


def lan_client_env(ip: str, port: int, key: str | None, value: str | None, old: str | None, change_frame: int,
                   back_frame: int | None, sequence: str) -> dict:
    """Game environment of the joining client: joins ip:port and captures `sequence`; with a key it starts with
    key=old, sets key=value at change_frame and, unless back_frame is None, key=old again at back_frame."""
    env = {"OPENW3D_NET_TEST": f"join {ip}:{port}", "OPENW3D_NET_TEST_NAME": "Client", "OPENW3D_CAPTURE_SEQUENCE": sequence}
    if key is not None:
        env["OPENW3D_TEST_OPTION_INIT"] = f"{key}={old}"
        env["OPENW3D_TEST_OPTION"] = f"{change_frame} {key}={value}"
        if back_frame is not None:
            env["OPENW3D_TEST_OPTION_THEN"] = f"{back_frame} {key}={old}"
    return env


def second_game_plan(entries: dict, exe_name: str) -> dict:
    """What the second game folder gets of each entry of the first (name -> is a file): 'copy' for the exe that runs
    and every DLL (Wine loads them by their real path) and openw3d.ini (never a link to the player's file), 'link' for
    the rest. Left out: other exes, logs, files of earlier tool runs (rrtest_*, _*)."""
    plan = {}
    for name, is_file in entries.items():
        low = name.lower()
        if name.startswith(("_", "rrtest_")) or low.endswith(".log"):
            continue
        if is_file and low.endswith(".exe") and name != exe_name:
            continue
        if is_file and (low.endswith(".dll") or name == exe_name or low == "openw3d.ini"):
            plan[name] = "copy"
        else:
            plan[name] = "link"
    return plan


def lan_second_dir(cfg) -> Path:
    return cfg.game_dir.parent / f"{cfg.game_dir.name} rrtest-lan"


def remove_second_game_dir(dest: Path) -> None:
    """Delete a second game folder made by make_second_game_dir (refused without its marker). Links are removed, never
    followed, so the first folder stays as it is."""
    if not (dest / LAN_MARKER).is_file():
        raise ToolError(f"{dest} exists but was not made by rrtest (no {LAN_MARKER}): move it away first")
    shutil.rmtree(dest)


def make_second_game_dir(src: Path, dest: Path, exe_name: str) -> None:
    if dest.exists():
        remove_second_game_dir(dest)
    dest.mkdir()
    (dest / LAN_MARKER).write_text(f"second game folder of {src}, made by rrtest lan-check; deleted after the run\n")
    for name, action in second_game_plan({p.name: p.is_file() for p in src.iterdir()}, exe_name).items():
        if action == "copy":
            shutil.copy2(src / name, dest / name)
        else:
            (dest / name).symlink_to(src / name)


def launch_lan_game(cfg, gdir: Path, exe_name: str, game_args, env: dict, log) -> subprocess.Popen:
    """Start one instance of a LAN check in gdir (its own session, so stop_game can end it); output goes to log."""
    full = dict(os.environ)
    full.update({"STEAM_COMPAT_DATA_PATH": str(cfg.compat_data), "STEAM_COMPAT_CLIENT_INSTALL_PATH": str(cfg.steam_root),
                 "SteamAppId": cfg.app_id, "SteamGameId": cfg.app_id})
    full.update(env)
    cmd = [str(cfg.proton), "run", str(gdir / exe_name)] + list(game_args)
    print(f"rrtest: [{gdir.name}] " + " ".join(f"{k}={v}" for k, v in env.items()) + " " + " ".join(cmd[2:]), flush=True)
    return subprocess.Popen(cmd, cwd=gdir, env=full, start_new_session=True, stdout=log, stderr=subprocess.STDOUT)


def _wait_lan(cfg, proc, timeout: float, label: str):
    """Exit code of one instance, or 'timeout' after ending it."""
    try:
        return proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        print(f"rrtest: {label} did not exit within {timeout:.0f} s, ending it", flush=True)
        stop_game(proc, cfg.proton, cfg.compat_data)
        return "timeout"


def _collect_lan(gdir: Path, out_name: str, dest: Path) -> None:
    dest.mkdir(parents=True, exist_ok=True)
    src = gdir / out_name
    if src.exists():
        for item in src.iterdir():
            shutil.move(str(item), str(dest / item.name))
        src.rmdir()
    for name, to in ((VULKAN_LOG, "vulkan.log"), (LAN_NET_LOG, "net.log")):
        if (gdir / name).exists():
            shutil.move(str(gdir / name), str(dest / to))


def _read(path: Path) -> str:
    return path.read_text(errors="replace") if path.exists() else ""


def cmd_lan_check(cfg, args) -> int:
    cfg.require_game()
    exe_name = args.exe or cfg.exe_name
    check_run_exe(exe_name)
    if not (cfg.game_dir / exe_name).exists():
        raise ToolError(f"{cfg.game_dir / exe_name} not deployed: run `rrtest.py deploy` first")
    key = value = None
    if args.option:
        key, sep, value = args.option.partition("=")
        if not sep or not key:
            raise ToolError(f"--option {args.option!r}: expected KEY=VALUE")
        if args.from_value is None:
            raise ToolError("--option needs --from <value the client starts with>")
    out = _results_path(cfg, args.name, args.force)
    common = {"OPENW3D_SECOND_INSTANCE": "1", "OPENW3D_CONFIG_INI": LAN_INI, "OPENW3D_NET_TEST_LOG": LAN_NET_LOG,
              **parse_env(args.env)}
    host_env = {**common, "OPENW3D_NET_TEST": "host", "OPENW3D_NET_TEST_NAME": "Host", **parse_env(args.host_env)}
    client_env = {**common, **lan_client_env(args.ip, args.port, key, value, args.from_value, args.change_frame,
                                             args.back_frame if args.back else None, args.sequence),
                  **parse_env(args.client_env)}
    base = ["--multi", "--capture-map", args.map, "--capture-out"]
    host_args = ["--ip", args.ip] + base + ["rrtest_lan_host", "--capture-play", str(args.host_play)] + args.game_args
    client_args = base + ["rrtest_lan_client"] + args.game_args
    a, b = cfg.game_dir, lan_second_dir(cfg)
    codes = {"host": None, "client": None}
    with cfg.lock(f"lan-check {args.name}"):
        out.mkdir(parents=True)
        if (a / VULKAN_LOG).exists():		# not ours (a manual run): keep it, as run_game does
            os.replace(a / VULKAN_LOG, a / (VULKAN_LOG + ".before-rrtest"))
        for stale in (a / "rrtest_lan_host", a / LAN_NET_LOG):
            if stale.is_dir():
                shutil.rmtree(stale)
            elif stale.exists():
                stale.unlink()
        make_second_game_dir(a, b, exe_name)
        ini_src = a / "openw3d.ini"
        ini = windowed_ini(ini_src.read_text(errors="replace") if ini_src.is_file() else "", args.width, args.height)
        host = client = None
        try:
            for gdir in (a, b):
                (gdir / LAN_INI).write_text(ini)
            with open(out / "host_stdout.txt", "w") as hlog, open(out / "client_stdout.txt", "w") as clog:
                host = launch_lan_game(cfg, a, exe_name, host_args, host_env, hlog)
                time.sleep(args.join_delay)
                client = launch_lan_game(cfg, b, exe_name, client_args, client_env, clog)
                codes["client"] = _wait_lan(cfg, client, args.timeout, "client")
                client = None
                codes["host"] = _wait_lan(cfg, host, args.timeout, "host")
                host = None
        finally:
            for proc in (client, host):		# an interrupt or error while one still runs
                if proc is not None:
                    stop_game(proc, cfg.proton, cfg.compat_data)
            _collect_lan(a, "rrtest_lan_host", out / "host")
            _collect_lan(b, "rrtest_lan_client", out / "client")
            if (a / LAN_INI).exists():
                (a / LAN_INI).unlink()
            remove_second_game_dir(b)
    host_log, client_log = _read(out / "host" / "vulkan.log"), _read(out / "client" / "vulkan.log")
    presence = lan_presence(parse_net_log(_read(out / "host" / "net.log")), players=2)
    client_ticks = parse_net_log(_read(out / "client" / "net.log"))
    apply = parse_apply_lines(client_log)
    verdict = {"map": args.map, "option": args.option, "from": args.from_value, "game_args": args.game_args,
               "host_exit": codes["host"], "client_exit": codes["client"],
               "client_capture_ok": "result OK" in _read(out / "client" / "capture.txt"),
               "client_images": len(list((out / "client").glob("seq_*.tga"))),
               "client_ticks_on_host": presence["ticks_with_all"], "client_gap": presence["gap"],
               "host_out_max": presence["out_max"],
               "client_traffic": any(t["in"] > 0 for t in client_ticks),
               "applies": len(apply["applied"]),
               "apply_ms": [a_["ms"] for a_ in apply["applied"]],
               "failed_groups": [hex(a_["failed"]) for a_ in apply["applied"] if a_["failed"]],
               "host_applies": len(parse_apply_lines(host_log)["applied"]),
               "validation_errors": count_validation_errors(host_log) + count_validation_errors(client_log)}
    expected_applies = 0 if key is None else (2 if args.back else 1)
    verdict["ok"] = bool(
        "timeout" not in (codes["host"], codes["client"]) and verdict["client_capture_ok"] and verdict["client_images"]
        and verdict["client_ticks_on_host"] > 0 and not verdict["client_gap"] and verdict["client_traffic"]
        and verdict["applies"] >= expected_applies and not verdict["failed_groups"] and verdict["host_applies"] == 0
        and verdict["validation_errors"] == 0)
    (out / "verdict.json").write_text(json.dumps(verdict, indent=2) + "\n")
    print(json.dumps(verdict, indent=2))
    print(f"  stored in {out}")
    return 0 if verdict["ok"] else 1


# default-manifest: the pipeline manifest shipped in the game folder (vk_pipeline_manifest_default.txt), so the first
# session after install prebuilds its pipelines too (docs/RHI_DESIGN.md, "Shipped default pipeline manifest").
MANIFEST_HEADER = "OpenW3D pipeline manifest "
MANIFEST_MAX_ENTRIES = 1024          # vkrhi::PipelineManifest::MAX_ENTRIES
DEFAULT_MANIFEST = "setup/installer/files/vk_pipeline_manifest_default.txt"
DEFAULT_MANIFEST_INI = "setup/installer/files/openw3d.ini"   # the settings a fresh install starts with
MANIFEST_MAPS = ("C&C_Canyon.mix", "C&C_City.mix", "C&C_City_Flying.mix", "C&C_Complex.mix", "C&C_Field.mix",
                 "C&C_Glacier_Flying.mix", "C&C_Hourglass.mix", "C&C_Islands.mix", "C&C_Mesa.mix", "C&C_Under.mix",
                 "C&C_Volcano.mix", "C&C_Walls.mix", "C&C_Walls_Flying.mix")
# Settings that change render target formats or pipeline flags, each run on MANIFEST_COMBO_MAPS only: the pipelines a
# setting adds are mostly the same on every map. "" is the default INI, run on every map.
# A name that starts with OPENW3D_ goes into the environment: OPENW3D_RT=0 is a GPU without ray queries. Its world draws use
# Relit world's light probe pipelines, like those of an RT GPU with the RT options off, but without the RT-only passes.
# The setup's INI has no PrelitMode (multi-pass lightmaps then); the options menu and WWConfig set 2 (multi-texture),
# whose lightmapped draws have vertex formats and flags of their own.
MANIFEST_RT_OFF = "RayTracedShadows=0,RayTracedAO=0,RayTracedReflections=0,RayTracedGI=0,RayTracedRelight=0"
MANIFEST_COMBOS = ("", "HDR=0", "Upscaler=0", MANIFEST_RT_OFF,
                   "System/PrelitMode=2", "System/PrelitMode=2," + MANIFEST_RT_OFF,
                   "OPENW3D_RT=0", "System/PrelitMode=2,OPENW3D_RT=0")
# Volcano: its lightmapped rock has every variant (two and three UV sets, blended, displaced).
MANIFEST_COMBO_MAPS = ("C&C_Islands.mix", "C&C_Field.mix", "C&C_Glacier_Flying.mix", "C&C_Volcano.mix")
MANIFEST_PLAY_SECONDS = 15


def merge_manifests(texts, maps=None) -> str:
    """Union of pipeline manifest texts (vk_pipeline_manifest.h format), duplicates dropped, capped at
    MANIFEST_MAX_ENTRIES. Entries that more runs built come first (ties in first-seen order): the prebuild works through
    the list in order and outlasts the loading screen, so the pipelines most maps need should be ready first. 'maps'
    names the map each text came from (None: tag nothing): each entry is tagged " @ <map>:<place> ..." with the maps
    that built it (sorted) and its earliest place in their build order (a session writes its entries in the order it
    built them), so the game prebuilds the loading level's entries first, the ones its first frames need at the front.
    Tags already in a text are kept (the earlier place wins). All must carry the same version header."""
    if maps is None:
        maps = [None] * len(texts)
    if len(maps) != len(texts):
        raise ToolError(f"{len(texts)} manifests but {len(maps)} map names")
    version = None
    first_seen = {}
    runs = {}
    tags = {}
    for text, map_name in zip(texts, maps):
        lines = [l.rstrip("\r") for l in text.split("\n")]
        if not lines or not lines[0].startswith(MANIFEST_HEADER):
            raise ToolError("not a pipeline manifest (no header)")
        if version is not None and lines[0] != version:
            raise ToolError(f"manifests of different versions: {version!r} and {lines[0]!r}")
        version = lines[0]
        here = set()
        for line in lines[1:]:
            entry, _, tagged = line.strip().partition(" @ ")
            entry = entry.strip()
            if not entry:
                continue
            if entry not in first_seen:
                first_seen[entry] = len(first_seen)
            known = tags.setdefault(entry, {})
            for word in tagged.split():
                name, _, place = word.rpartition(":") if ":" in word else (word, "", "")
                _add_map_tag(known, name, int(place) if place.isdigit() else None)
            if map_name and entry not in here:
                _add_map_tag(known, map_name, len(here))
            here.add(entry)
        for entry in here:
            runs[entry] = runs.get(entry, 0) + 1
    if version is None:
        raise ToolError("no manifests to merge")
    entries = sorted(first_seen, key=lambda e: (-runs[e], first_seen[e]))[:MANIFEST_MAX_ENTRIES]
    return version + "\n" + "".join(e + _format_map_tags(tags[e]) + "\n" for e in entries)


def _add_map_tag(known: dict, name: str, place) -> None:
    """known: map name -> earliest place (None: not known)."""
    if name not in known or (place is not None and (known[name] is None or place < known[name])):
        known[name] = place


def _format_map_tags(known: dict) -> str:
    if not known:
        return ""
    return " @ " + " ".join(n if known[n] is None else f"{n}:{known[n]}" for n in sorted(known))


def manifest_run_tag(run_dir: Path, runs) -> str | None:
    """The map tag of a default-manifest run directory (manifest_runs, "tag"): its tag.txt (empty: none), else the run
    of that key in 'runs' (the run plan of the arguments given; results from before tag.txt existed), else None."""
    written = run_dir / "tag.txt"
    if written.is_file():
        return written.read_text(errors="replace").strip() or None
    for run in runs:
        if run["key"] == run_dir.name:
            return run["tag"]
    return None


def extend_manifest(old: str, new: str) -> str:
    """The manifest 'old' as it is (order and tags), then the entries of 'new' it lacks."""
    merge_manifests([old, new])     # checks the headers
    known = {line.partition(" @ ")[0].strip() for line in old.splitlines()}
    added = [line for line in new.splitlines() if line.partition(" @ ")[0].strip() not in known]
    return "".join(line + "\n" for line in (old.splitlines() + added)[:MANIFEST_MAX_ENTRIES + 1])


def manifest_ini(base: str, options: dict) -> str:
    """The INI text 'base' with each key of 'options' set (replaced, or added at the end of its section): "Key" is an
    [Options] key, "Section/Key" one of another section (added when missing)."""
    wanted = {}
    for name, value in options.items():
        section, _, key = name.rpartition("/")
        wanted.setdefault(section or "Options", {})[key] = value
    out = []
    section = None

    def close():
        out.extend(f"{k}={v}" for k, v in wanted.pop(section, {}).items())

    for line in base.splitlines():
        text = line.strip()
        key = line.split("=", 1)[0].strip()
        if text.startswith("[") and text.endswith("]"):
            close()
            section = text[1:-1]
        elif "=" in line and key in wanted.get(section, {}):
            line = f"{key}={wanted[section].pop(key)}"
        out.append(line)
    close()
    for section in list(wanted):
        out.append(f"[{section}]")
        close()
    return "\r\n".join(out) + "\r\n"


def parse_combo(text: str) -> dict:
    """"K=V,Section/K=V" -> dict ("" is the default INI)."""
    options = {}
    for item in filter(None, (p.strip() for p in text.split(","))):
        key, sep, value = item.partition("=")
        if not sep or not key:
            raise ToolError(f"settings combo expects K=V[,K=V...], got {text!r}")
        options[key] = value
    return options


def split_combo(options: dict) -> tuple[dict, dict]:
    """A combo's options as (INI keys, environment variables): names that start with OPENW3D_ are variables."""
    env = {k: v for k, v in options.items() if k.startswith("OPENW3D_")}
    return {k: v for k, v in options.items() if k not in env}, env


def manifest_runs(maps, combos, combo_maps, play: int) -> list[dict]:
    """Every map with the first combo (the 8-view capture and, with play > 0, a play run of that many seconds at the
    spawn: gunfire and tracers the still views never show), then each further combo on combo_maps (that are in maps).
    Runs of the first combo carry "tag", their map: the entries they build are tagged with it in the shipped manifest.
    Further combos add pipelines of a setting, not of a map, so they tag nothing (None)."""
    runs = []

    def add(m, combo, seconds, tag):
        what = combo or "default"
        key = re.sub(r"[^A-Za-z0-9._-]", "_", f"{len(runs):02d}_{Path(m).stem}_{what}" + (f"_play{seconds}" if seconds else ""))
        runs.append({"key": key, "map": m, "options": parse_combo(combo), "play": seconds, "tag": tag})

    for i, combo in enumerate(combos):
        for m in (maps if i == 0 else [m for m in combo_maps if m in maps]):
            add(m, combo, 0, m if i == 0 else None)
            if i == 0 and play > 0:
                add(m, combo, play, m)
    return runs


def manifest_game_args(run: dict) -> list[str]:
    return ["--capture-play", str(run["play"])] if run["play"] else []


def cmd_default_manifest(cfg: Config, args) -> int:
    cfg.require_game()
    maps = args.map or list(MANIFEST_MAPS)
    combos = args.combo if args.combo is not None else list(MANIFEST_COMBOS)
    runs = manifest_runs(maps, combos or [""], args.combo_map or list(MANIFEST_COMBO_MAPS), args.play)
    if args.remerge:
        out = _resolve_run(cfg, args.name)
        files = sorted(out.glob("*/manifest.txt"))
        if not files:
            raise ToolError(f"no */manifest.txt in {out}")
        return _write_default_manifest(out, [f.read_text(errors="replace") for f in files], args.write, [],
                                       [manifest_run_tag(f.parent, runs) for f in files], args.extend)
    out = _results_path(cfg, args.name, args.force)
    base_ini = (cfg.tree / DEFAULT_MANIFEST_INI).read_text(errors="replace")
    texts = []
    text_maps = []
    failed = []
    tag = f"dm{os.getpid()}"
    for run in runs:
        ini = f"rrtest_ini_{tag}_{run['key']}.ini"
        manifest = f"rrtest_manifest_{tag}_{run['key']}.txt"
        ini_options, combo_env = split_combo(run["options"])
        (cfg.game_dir / ini).write_text(manifest_ini(base_ini, ini_options))
        env = {"OPENW3D_CONFIG_INI": ini, "OPENW3D_PIPELINE_MANIFEST_OUT": manifest, "OPENW3D_PIPELINE_PREBUILD": "0"}
        env.update(combo_env)
        env.update(parse_env(args.env))
        run_args = argparse.Namespace(**{**vars(args), "game_args": manifest_game_args(run) + args.game_args})
        try:
            run_capture(cfg, run_args, out / run["key"], f"{args.name}/{run['key']}", run["map"], env, None,
                        f"{tag}_{run['key']}", collect={manifest: "manifest.txt"})
        finally:
            _unstage(cfg, ini)
        got = out / run["key"] / "manifest.txt"
        if got.is_file():
            (out / run["key"] / "tag.txt").write_text((run["tag"] or "") + "\n")
            texts.append(got.read_text(errors="replace"))
            text_maps.append(run["tag"])
            print(f"rrtest: {run['key']}: {len(texts[-1].splitlines()) - 1} pipelines", flush=True)
        else:
            failed.append(run["key"])
            print(f"rrtest: {run['key']}: no manifest written", flush=True)
    return _write_default_manifest(out, texts, args.write, failed, text_maps, args.extend)


def _write_default_manifest(out: Path, texts, write, failed, maps, extend=None) -> int:
    if not texts:
        raise ToolError("no run wrote a manifest")
    merged = merge_manifests(texts, maps)
    if extend:
        merged = extend_manifest(Path(extend).expanduser().read_text(errors="replace"), merged)
    (out / "vk_pipeline_manifest_default.txt").write_text(merged)
    target = Path(write).expanduser() if write else None
    if target:
        target.write_text(merged)
    print(f"rrtest: {len(merged.splitlines()) - 1} pipelines from {len(texts)} runs in {out}"
          + (f", written to {target}" if target else "") + (f"; FAILED: {', '.join(failed)}" if failed else ""))
    return 1 if failed else 0


def _set_keys(path: Path) -> dict[str, Path]:
    return {p.name: p for p in sorted(path.iterdir()) if p.is_dir() and any(p.glob("*.tga"))}


def cmd_diff_set(cfg: Config, args) -> int:
    a, b = _resolve_run(cfg, args.a), _resolve_run(cfg, args.b)
    out = Path(args.out) if args.out else cfg.results_dir / f"diffset_{a.name}_vs_{b.name}"
    out.mkdir(parents=True, exist_ok=True)
    ka, kb = _set_keys(a), _set_keys(b)
    noise_keys = {}
    if args.noise:
        na, nb = (_resolve_run(cfg, r) for r in args.noise)
        noise_keys = {"a": _set_keys(na), "b": _set_keys(nb), "name": f"{na.name}_vs_{nb.name}"}
    order = list(ka) + [k for k in kb if k not in ka]
    print(f"rrtest: comparing set {a} with {b}: {', '.join(order)} (takes a while, pure Python)", flush=True)

    def num(x, f):
        return "" if x is None else format(x, f)

    rows = []
    bad = False
    for key in order:
        if key not in ka or key not in kb:
            rows.append(f"| {key} | (all) | | | | | | missing in {b.name if key in ka else a.name} |")
            bad = True
            continue
        views = _rendiff(cfg, ka[key], kb[key], out / key)
        noise = {}
        if noise_keys and key in noise_keys["a"] and key in noise_keys["b"]:
            noise = {v["view"]: v for v in _rendiff(cfg, noise_keys["a"][key], noise_keys["b"][key],
                                                    out / f"noise_{key}")}
        seen = set()
        for v in views:
            seen.add(v["view"])
            if v.get("mean") is None:
                rows.append(f"| {key} | {v['view']} | | | | | | {str(v.get('result')).lower()} |")
                bad = True
                continue
            over = ""
            n = noise.get(v["view"], {})
            if n.get("mean") is not None:
                over = "no" if within_noise(v, n) else "YES"
                bad = bad or over == "YES"
            psnr = "inf" if v.get("psnr") is None else f"{v['psnr']:.1f}"
            rows.append(f"| {key} | {v['view']} | {num(v['mean'], '.3f')} | {num(v['changed_pct'], '.3f')} | {psnr} "
                        f"| {v['max_diff']} | {over} | |")
        for extra in sorted(p.stem for p in kb[key].glob("*.tga")):
            if extra not in seen:
                rows.append(f"| {key} | {extra} | | | | | | missing in {a.name} |")
                bad = True
    head = [f"diff-set {a.name} vs {b.name}" + (f" (noise: {args.noise[0]} vs {args.noise[1]})" if args.noise else ""),
            "", "| key | view | mean err | > 8/255 % | PSNR dB | max diff | over noise | note |",
            "|---|---|---:|---:|---:|---:|---|---|"]
    text = "\n".join(head + rows)
    (out / "summary.md").write_text(text + "\n")
    print(text)
    print(f"\nreport and heatmaps: {out}")
    return 1 if bad else 0


def _load_summary(cfg: Config, ref: str) -> dict:
    path = _resolve_run(cfg, ref) / "summary.json"
    if not path.exists():
        raise ToolError(f"{path} missing")
    data = json.loads(path.read_text())
    if "play" not in data:
        raise ToolError(f"{path} is not a bench summary")
    return data


def cmd_compare(cfg: Config, args) -> int:
    print(format_compare(_load_summary(cfg, args.a), _load_summary(cfg, args.b)))
    return 0


# ---------------------------------------------------------------------------------------------

def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(prog="rrtest.py", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True, metavar="command")

    sub.add_parser("config", help="print the resolved machine settings").set_defaults(func=cmd_config)

    p = sub.add_parser("build", help="configure (if needed) and build renegade.exe")
    p.add_argument("--reconfigure", action="store_true", help="run the cmake configure step again")
    p.add_argument("-j", "--jobs", type=int, help="parallel build jobs")
    p.add_argument("--cmake-arg", action="append", default=[], help="extra configure argument (repeatable)")
    g = p.add_mutually_exclusive_group()
    g.add_argument("--media", dest="media", action="store_true", default=None,
                   help="build with FFmpeg + OpenAL (sound, movies) against the media SDK, generating it if needed")
    g.add_argument("--no-media", dest="media", action="store_false",
                   help="build without FFmpeg/OpenAL (binkw32/mss32 stubs). Default: keep the build dir's mode, stubs for a new one")
    p.add_argument("--no-dlss", action="store_true", help="build without the Streamline SDK even if it is there")
    p.add_argument("--no-fsr", action="store_true", help="build without the FidelityFX SDK even if it is there")
    p.set_defaults(func=cmd_build)

    p = sub.add_parser("fetch-sdk", help=f"download the Streamline {STREAMLINE_VERSION} headers (DLSS, Reflex) and the "
                                         f"FidelityFX {FIDELITYFX_VERSION} headers + DLLs (FSR)",
                       description=f"streamline: downloads the Streamline v{STREAMLINE_VERSION} tag archive from GitHub "
                                   "and keeps include/ plus the license files in <streamline_dir>; the matching DLLs "
                                   f"come with the installed game. fsr: downloads the FidelityFX v{FIDELITYFX_VERSION} "
                                   "headers, license and the two signed Vulkan DLLs (each pinned by sha256) into "
                                   "<fidelityfx_dir>; the release ships no FSR DLLs, so deploy adds them. Both stay "
                                   "outside the repo (the SDKs are not committed).")
    p.add_argument("sdk", nargs="?", choices=("all", "streamline", "fsr"), default="all",
                   help="which SDK to fetch (default: all)")
    p.add_argument("--force", action="store_true", help="fetch again even if the files are there")
    p.add_argument("--archive", help="Streamline only: use an already downloaded tag archive (.tar.gz)")
    p.set_defaults(func=cmd_fetch_sdk)

    p = sub.add_parser("media-sdk", help="generate the FFmpeg/OpenAL import libs and headers used by build --media",
                       description=f"Import libraries are generated with llvm-dlltool from the exports of the installed "
                                   f"release's {', '.join(MEDIA_DLLS.values())}; headers come from FFmpeg {FFMPEG_TAG} "
                                   f"and OpenAL Soft {OPENAL_TAG} (pinned tarballs, the versions those DLLs were built "
                                   f"from). build --media runs this when the SDK is missing or the DLLs changed.")
    p.add_argument("--force", action="store_true", help="regenerate even if the SDK matches the installed DLLs")
    p.set_defaults(func=cmd_media_sdk)

    for name, func, text in (("deploy", cmd_deploy, "copy this tree's renegade.exe (and stub DLLs) into the game folder"),
                             ("undeploy", cmd_undeploy, "remove this tree's exe from the game folder")):
        p = sub.add_parser(name, help=text)
        p.add_argument("--exe", help="exe name in the game folder (default: renegade_xwin.exe for the main tree, renegade_<worktree>.exe otherwise)")
        p.set_defaults(func=func)

    def stage_opt(p):
        p.add_argument("--stage-dir", metavar="DIR",
                       help="copy the loose files of DIR (e.g. generated .w3d meshes) into <game>/Data for the run "
                            "and remove them afterwards, also on error; a file already in Data is refused")

    def game_opts(p):
        p.add_argument("name", help="run name, stored as <results>/<name> (prefix it with your issue id)")
        p.add_argument("--env", action="append", default=[], metavar="K=V", help="extra environment for the game (repeatable)")
        p.add_argument("--map", default=DEFAULT_MAP, help=f"map (default {DEFAULT_MAP})")
        p.add_argument("--exe", help="deployed exe to start (default: this tree's; renegade.exe starts the installed release)")
        p.add_argument("--force", action="store_true", help="overwrite an existing run of that name")
        p.add_argument("--wrapper", metavar="CMD",
                       help="command put before `proton run ...` like a Steam launch-option wrapper "
                            "(shell-split, e.g. a bgmod path); stored in summary.json")
        stage_opt(p)

    def exclusive_opt(p):
        p.add_argument("--exclusive", action="store_true",
                       help="run alone, not beside a second capture (automatic with --capture-play, "
                            + ", ".join(TIMING_ENV) + ")")

    p = sub.add_parser("bench", help="timed capture-play run with JSON summary; game args after --",
                       description="Runs --max-fps 0 --reflex off --capture-play <seconds> with "
                                   + " ".join(f"{k}={v}" for k, v in BENCH_ENV.items())
                                   + ". Frame stats use play.log frames with focus and combat active, minus the first --skip; "
                                     "perf and RT profile values average the last two thirds of the run. A focus loss is retried once; "
                                     "if it happens again the exit code is 3; a player that fell out of the map (capture.txt) gives 4. Game arguments go after '--', "
                                     "e.g. -- --upscaler none --render-scale 1")
    game_opts(p)
    p.add_argument("--views", metavar="FILE", help="views file; the play keeps the camera at its first view")
    p.add_argument("--seconds", type=int, default=60, help="--capture-play duration (default 60)")
    p.add_argument("--skip", type=int, default=60, help="in-game frames skipped at the start (default 60)")
    p.add_argument("--no-retry", action="store_true", help="do not retry after a focus loss")
    p.set_defaults(func=cmd_bench)

    p = sub.add_parser("capture", help="8-view render capture; game args after --")
    game_opts(p)
    p.add_argument("--views", metavar="FILE", help="views file (name eye_x eye_y eye_z target_x target_y target_z) "
                                                   "instead of the generated views; staged into the game folder")
    exclusive_opt(p)
    p.set_defaults(func=cmd_capture)

    p = sub.add_parser("capture-set", help="capture every entry of the visual test set; game args after --",
                       description=f"One capture per entry of the visual test set ({VISUAL_SET}) into "
                                   "<results>/<name>/<key>/, with the entry's map, views file and env (--env wins). "
                                   "The game lock is held per entry. A failed entry does not stop the others; "
                                   "<results>/<name>/set.json lists every entry, exit code 1 if any failed.")
    p.add_argument("name", help="run name, stored as <results>/<name> (prefix it with your issue id)")
    p.add_argument("--only", nargs="+", metavar="KEY", help="capture only these entries")
    p.add_argument("--set", metavar="FILE", help=f"manifest (default {VISUAL_SET})")
    p.add_argument("--env", action="append", default=[], metavar="K=V", help="extra environment for every entry (repeatable)")
    p.add_argument("--exe", help="deployed exe to start (default: this tree's; renegade.exe starts the installed release)")
    p.add_argument("--force", action="store_true", help="overwrite an existing run of that name")
    p.add_argument("--wrapper", metavar="CMD", help="command put before `proton run ...` (see capture)")
    stage_opt(p)
    exclusive_opt(p)
    p.set_defaults(func=cmd_capture_set, map=None)

    p = sub.add_parser("diff", help="image diff of two captures (rendiff.py plus max pixel diff)",
                       description="Runs tests/render/rendiff.py and adds the per-view max channel difference. "
                                   "With --noise C D it also diffs two captures of the same build (run-to-run noise, "
                                   "animated objects) and marks views of A vs B that exceed it; exit code 1 then.")
    p.add_argument("a", help="baseline run name or capture folder")
    p.add_argument("b", help="candidate run name or capture folder")
    p.add_argument("--noise", nargs=2, metavar=("C", "D"), help="two captures of the same build as noise reference")
    p.add_argument("--out", help="report folder (default <results>/diff_<a>_vs_<b>)")
    p.set_defaults(func=cmd_diff)

    p = sub.add_parser("diff-set", help="image diff of two capture-set runs, one table row per view",
                       description="Runs the diff per entry key into <out>/<key>/ and writes <out>/summary.md. "
                                   "A key or view that exists on one side only is a 'missing' row; with --noise C D "
                                   "views beyond the noise of C vs D are marked. Exit code 1 for either.")
    p.add_argument("a", help="baseline set run name or folder")
    p.add_argument("b", help="candidate set run name or folder")
    p.add_argument("--noise", nargs=2, metavar=("C", "D"), help="two sets of the same build as noise reference")
    p.add_argument("--out", help="report folder (default <results>/diffset_<a>_vs_<b>)")
    p.set_defaults(func=cmd_diff_set)

    p = sub.add_parser("live-check", help="change an option mid-run and compare with fresh starts; game args after --",
                       description="Four captures of one view (OPENW3D_CAPTURE_SEQUENCE=\"%s\", Vulkan validation on): "
                                   "'toggle' starts with <key>=<from> and sets <key>=<value> at frame %d through "
                                   "OPENW3D_TEST_OPTION (before.tga, after.tga); 'fresh' and 'fresh2' start with "
                                   "<key>=<value> (fresh.tga, fresh2.tga), 'old' with <key>=<from> (old.tga). Diffs "
                                   "before/after, old/fresh (visible), after/fresh (match) and fresh/fresh2 (noise) "
                                   "and writes <out>/verdict.json. Each run gets a private copy of "
                                   "openw3d.ini (OPENW3D_CONFIG_INI). With --repeat N only the toggle run, flipping N "
                                   "times every %d frames, and the 'gpu bytes' and 'images' of the apply lines decide "
                                   "'leak': growth from the third to the last same-value apply that also shows in more "
                                   "than half of the round trips (a one-time scene step does not count). A command-line flag for the same option (e.g. --render-scale "
                                   "for RenderScalePercent) overrides the INI start value: leave it out." %
                                   (LIVE_SEQUENCE, LIVE_CHANGE_FRAME, LIVE_REPEAT_EVERY))
    p.add_argument("key", help="INI key (cUserOptions name, e.g. Hdr, RayTracedGI, Upscaler)")
    p.add_argument("value", help="value set at frame %d" % LIVE_CHANGE_FRAME)
    p.add_argument("--from", dest="from_value", required=True, help="value the toggle run starts with")
    p.add_argument("--map", default="C&C_Islands.mix", help="map (default C&C_Islands.mix)")
    p.add_argument("--views", metavar="FILE", help=f"views file (default {LIVE_VIEWS})")
    p.add_argument("--view", help="view name in the views file (default: its first view)")
    p.add_argument("--repeat", type=int, metavar="N", help="leak run: flip the option N times")
    p.add_argument("--out", help="result folder (default <results>/live_<key>_<value>)")
    p.add_argument("--env", action="append", default=[], metavar="K=V", help="extra environment for every run (repeatable)")
    p.add_argument("--exe", help="deployed exe to start (default: this tree's)")
    p.add_argument("--force", action="store_true", help="overwrite an existing result folder")
    p.add_argument("--wrapper", metavar="CMD", help="command put before `proton run ...` (see capture)")
    p.set_defaults(func=cmd_live_check)

    p = sub.add_parser("default-manifest", help="capture runs of every map that make the shipped pipeline manifest",
                       description="One capture per map with the setup's default openw3d.ini (%s, private copy per "
                                   "run) plus a short play run at the spawn, each further settings combo on the combo maps only "
                                   "(views only). Each run writes the "
                                   "pipelines it built (OPENW3D_PIPELINE_MANIFEST_OUT); the union goes to "
                                   "<results>/<name>/vk_pipeline_manifest_default.txt and, with --write, to that file "
                                   "(the shipped one is %s)." % (DEFAULT_MANIFEST_INI, DEFAULT_MANIFEST))
    p.add_argument("name", help="run name")
    p.add_argument("--map", action="append", help="map (repeatable, default: all %d)" % len(MANIFEST_MAPS))
    p.add_argument("--combo", action="append", metavar="K=V[,K=V]",
                   help="settings combo, [Options] keys, Section/K=V or an environment variable OPENW3D_X=V (repeatable; "
                        "the first runs on every map, use '' for the default INI). "
                        "Default: %s" % ", ".join(repr(c) for c in MANIFEST_COMBOS))
    p.add_argument("--combo-map", action="append", help="map for the further combos (repeatable, default: %s)"
                   % ", ".join(MANIFEST_COMBO_MAPS))
    p.add_argument("--play", type=int, default=MANIFEST_PLAY_SECONDS, metavar="S",
                   help="also a --capture-play run of S seconds per map with the first combo (0: none, default %d)"
                        % MANIFEST_PLAY_SECONDS)
    p.add_argument("--write", metavar="FILE", help=f"also write the merged manifest there (e.g. {DEFAULT_MANIFEST})")
    p.add_argument("--extend", metavar="FILE", help="keep the manifest FILE as it is and only append the entries it lacks "
                                                    "(for runs of some maps or combos; read before --write)")
    p.add_argument("--remerge", action="store_true", help="start no game: merge the manifests of an earlier run <name> again")
    p.add_argument("--env", action="append", default=[], metavar="K=V", help="extra environment for every run (repeatable)")
    p.add_argument("--exe", help="deployed exe to start (default: this tree's)")
    p.add_argument("--force", action="store_true", help="overwrite an existing result folder")
    p.add_argument("--wrapper", metavar="CMD", help="command put before `proton run ...` (see capture)")
    p.set_defaults(func=cmd_default_manifest)

    p = sub.add_parser("lan-check", help="two-instance LAN match: a host and a joining client, an option changed on the "
                                         "client; game args after --",
                       description="Starts a listen-server host (OPENW3D_NET_TEST=host, --ip <ip>, --capture-play "
                                   "<host-play>) in the game folder and, after --join-delay seconds, a client "
                                   "(OPENW3D_NET_TEST=\"join <ip>:<port>\") from a second game folder next to it "
                                   "(links to the first, own copies of the exe and DLLs; deleted after the run). Both "
                                   "run with OPENW3D_SECOND_INSTANCE=1 and a private copy of openw3d.ini in a "
                                   "<width>x<height> window. The client captures OPENW3D_CAPTURE_SEQUENCE=<sequence>; "
                                   "with --option KEY=VALUE --from OLD it starts with KEY=OLD, sets KEY=VALUE at "
                                   "--change-frame and KEY=OLD again at --back-frame (unless --no-back). Stores both "
                                   "sides' captures, vulkan.log and net.log (OPENW3D_NET_TEST_LOG) in "
                                   "<results>/<name>/{host,client}/ and writes verdict.json: ok when the host saw the "
                                   "client's soldier without a gap, the client captured, the client applied the "
                                   "option (no failed groups), the host applied nothing and neither log has a "
                                   "validation error. The game lock is held for the whole run. Game arguments after "
                                   "'--' go to both instances.")
    p.add_argument("name", help="run name, stored as <results>/<name> (prefix it with your issue id)")
    p.add_argument("--option", metavar="KEY=VALUE", help="INI key and the value the client sets at --change-frame")
    p.add_argument("--from", dest="from_value", metavar="OLD", help="value the client starts with (needed with --option)")
    p.add_argument("--change-frame", type=int, default=LAN_CHANGE_FRAME, help=f"default {LAN_CHANGE_FRAME}")
    p.add_argument("--back-frame", type=int, default=LAN_BACK_FRAME, help=f"default {LAN_BACK_FRAME}")
    p.add_argument("--no-back", dest="back", action="store_false", help="do not set the option back to OLD")
    p.add_argument("--sequence", default=LAN_SEQUENCE, metavar="'FIRST COUNT STEP'",
                   help=f"client capture frames (default '{LAN_SEQUENCE}'); the client exits after the last one")
    p.add_argument("--map", default="C&C_Islands.mix", help="map (default C&C_Islands.mix)")
    p.add_argument("--join-delay", type=float, default=45.0, metavar="S",
                   help="seconds between host and client start, so the host's server is up (default 45)")
    p.add_argument("--host-play", type=int, default=150, metavar="S",
                   help="host --capture-play seconds; must outlast the client's join and sequence (default 150)")
    p.add_argument("--ip", default="127.0.0.1", help="address the host binds to and the client joins (default 127.0.0.1)")
    p.add_argument("--port", type=int, default=4848, help="port the client joins (default 4848)")
    p.add_argument("--width", type=int, default=1280, help="window width of both (default 1280)")
    p.add_argument("--height", type=int, default=720, help="window height of both (default 720)")
    p.add_argument("--timeout", type=float, default=400.0, metavar="S",
                   help="per instance: seconds to wait for its exit before ending it (default 400)")
    p.add_argument("--env", action="append", default=[], metavar="K=V", help="extra environment for both (repeatable)")
    p.add_argument("--host-env", action="append", default=[], metavar="K=V", help="extra environment for the host")
    p.add_argument("--client-env", action="append", default=[], metavar="K=V", help="extra environment for the client")
    p.add_argument("--exe", help="deployed exe to start (default: this tree's)")
    p.add_argument("--force", action="store_true", help="overwrite an existing run of that name")
    p.set_defaults(func=cmd_lan_check)

    p = sub.add_parser("compare", help="side-by-side table of two bench summaries")
    p.add_argument("a")
    p.add_argument("b")
    p.set_defaults(func=cmd_compare)
    return ap


def main(argv=None) -> int:
    tool_args, game_args = split_game_args(sys.argv[1:] if argv is None else argv)
    args = build_parser().parse_args(tool_args)
    if game_args and args.command not in ("bench", "capture", "capture-set", "live-check", "lan-check",
                                          "default-manifest"):
        print("rrtest: error: game arguments after '--' only apply to bench, capture, capture-set, live-check, "
              "lan-check and default-manifest", file=sys.stderr)
        return 2
    args.game_args = game_args
    try:
        return args.func(Config(), args)
    except ToolError as e:
        print(f"rrtest: error: {e}", file=sys.stderr)
        return 2
    except subprocess.CalledProcessError as e:
        print(f"rrtest: error: command failed ({e.returncode}): {' '.join(map(str, e.cmd))}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
