#!/usr/bin/env python3
"""The captures behind docs/COMPARISON.md: the original look ("before") and the current one ("after"), one exe.

Usage: python -I tools/linux/comparison_capture.py <run_prefix> [--side before|after] [--only KEY ...] [--exe EXE]
Example: python -I tools/linux/comparison_capture.py td-dde4ee_cmp

Captures the entries of the visual test set named in SET_KEYS and the extra entries of
tests/render/visual_set/comparison_set.json into <results>/<run_prefix>_<side>[_rooms|_extra]/<key>/.

Before: every enhancement, ray tracing, HD textures and the upscaler off (sbs_video.game_args). After: all of them on,
TAAU at full resolution. Nothing comes from the player's openw3d.ini: both sides run with --visual-defaults and a private
INI made of the setup's openw3d.ini plus [System] (graphics detail at maximum). Both sides of a pair use the same lighting
mode of the level: rooms the lightmaps (PrelitMode 2, the menu's default), all other views the vertex lighting (0),
because no grass grows in the lightmap modes yet (td-5367e5; then every view can use 2).
Pure standard library.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

TREE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(TREE / "tools/linux"))
import rrtest  # noqa: E402
import sbs_video  # noqa: E402  (off/on flag sets)

VISUAL_SET = TREE / "tests/render/visual_set/visual_set.json"
EXTRA_SET = TREE / "tests/render/visual_set/comparison_set.json"
BASE_INI = TREE / "setup/installer/files/openw3d.ini"
SIZE = (3440, 1440)
SET_KEYS = ["field", "interior", "interior_more", "interior_power", "islands", "rain", "snow", "waterfall", "effects",
			"effects_sun", "firing", "impacts_concrete", "impacts_water", "impacts_water_night", "geo_vehicles_day",
			"surface_close", "surface_close_field", "surface_close_snow", "tiberium"]
LIGHTMAP_KEYS = {"interior", "interior_more", "interior_power"}		# PrelitMode 2, the others 0
SYSTEM = {"ParticleDetail": 2, "StaticProjectors": 1, "DynamicProjectors": 1, "TextureResolution": 0,
		  "DynamicLODBudget": 10000, "StaticLODBudget": 10000, "ShadowMode": 3, "TextureFilterMode": 2,
		  "SurfaceEffectDetail": 2}


def ini_text(base: str, prelit: int) -> str:
	base = base.replace("FPS=1", "FPS=0")		# no frame counter in the pictures
	system = {**SYSTEM, "PrelitMode": prelit}
	return rrtest.windowed_ini(base, *SIZE) + "\n[System]\n" + "".join(f"{k}={v}\n" for k, v in system.items())


def game_args(side: str) -> list[str]:
	on = side == "after"
	return ["--visual-defaults", *sbs_video.game_args(on), "--lit-decals", "on" if on else "off"]


def set_command(name: str, manifest: Path, keys: list[str], side: str, ini: str, exe: str | None) -> list[str]:
	cmd = [sys.executable, "-I", str(TREE / "tools/linux/rrtest.py"), "capture-set", name, "--force", "--set", str(manifest),
		   "--only", *keys, "--env", f"OPENW3D_CONFIG_INI={ini}"]
	if side == "before":
		cmd += ["--env", "OPENW3D_WATER=0"]		# the rain entry turns the option on
	if exe:
		cmd += ["--exe", exe]
	return cmd + ["--", *game_args(side)]


def main() -> int:
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("prefix", help="run name prefix (start it with your issue id)")
	ap.add_argument("--side", choices=("before", "after"), help="only this side")
	ap.add_argument("--only", nargs="+", metavar="KEY", help="only these entries")
	ap.add_argument("--exe", help="deployed exe to start (default: this tree's)")
	args = ap.parse_args()
	extra = [e["key"] for e in rrtest.load_visual_set(EXTRA_SET)]
	unknown = set(args.only or ()) - set(SET_KEYS) - set(extra)
	if unknown:
		ap.error(f"--only: no entry {', '.join(sorted(unknown))}")
	cfg = rrtest.Config()
	code = 0
	groups = (("", VISUAL_SET, [k for k in SET_KEYS if k not in LIGHTMAP_KEYS], 0),
			  ("_rooms", VISUAL_SET, [k for k in SET_KEYS if k in LIGHTMAP_KEYS], 2), ("_extra", EXTRA_SET, extra, 0))
	for side in [args.side] if args.side else ["before", "after"]:
		for suffix, manifest, keys, prelit in groups:
			keys = [k for k in keys if not args.only or k in args.only]
			if not keys:
				continue
			name = f"{args.prefix}_{side}{suffix}"
			ini = f"rrtest_ini_{name}.ini"
			(cfg.game_dir / ini).write_text(ini_text(BASE_INI.read_text(), prelit))
			try:
				code |= subprocess.run(set_command(name, manifest, keys, side, ini, args.exe)).returncode
			finally:
				(cfg.game_dir / ini).unlink(missing_ok=True)
	return 1 if code else 0


if __name__ == "__main__":
	sys.exit(main())
