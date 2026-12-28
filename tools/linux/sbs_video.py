"""Side-by-side video: every enhancement off (left) against every enhancement on (right).

Usage: python -I tools/linux/sbs_video.py <run_prefix> <out.mp4> [--only NAME ...] [--skip-capture] [--seconds S]
Example: python -I tools/linux/sbs_video.py td-e25f2f_sbs build/rrtest/td-e25f2f_sbs.mp4

Scenes: the intro cutscene of the first mission (OPENW3D_CAPTURE_CAMPAIGN, captured in chunks because the harness
stops after 5 minutes of real time; the fixed 1/30 s steps make the chunks join), then held views of the visual test
set (tests/render/visual_set), each a few seconds of game time with OPENW3D_CAPTURE_SEQUENCE_VIEW. Every run goes
through rrtest.py capture into <results>/<run_prefix>_<scene>_<off|on>[_<chunk>]; --skip-capture reuses them.

Off: every RhiEnhancement flag off, ray tracing off, HD textures off, debris off, no upscaler (the original look).
On: every RhiEnhancement flag on, every ray traced option on, HD textures and debris on, TAAU at full resolution.
Needs ffmpeg with drawtext. Pure standard library otherwise.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

TREE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(TREE / "tools/linux"))
import rrtest  # noqa: E402  (Config, windowed_ini)
RRTEST = TREE / "tools/linux/rrtest.py"
VISUAL_SET = TREE / "tests/render/visual_set"
RESULTS = TREE / "build/rrtest"
FPS = 30
INI_NAME = "rrtest_ini_sbs_video.ini"	# the player's INI with the capture size, staged in the game folder

INTRO_FRAMES = 2190			# M01 intro: HUD appears at about 73 s
INTRO_CHUNK = 550			# frames per game start (harness timeout of 300 s real time)

# (name, title, views file, view, extra env). Held views start at frame 60 (history settled); the effect scenes
# use their visual-set camera and timing.
SCENES = [
	("islands_nod_ref", "Islands: Nod refinery", "islands.views", "islands_nod_ref", {}),
	("islands_shadow_wall", "Islands: base wall", "islands.views", "islands_shadow_wall", {}),
	("rain_shore", "Islands in rain: shore", "rain.views", "rain_shore_water", {"OPENW3D_CAPTURE_RAIN": "2"}),
	("field_gdi_ref", "Field: GDI refinery", "field.views", "field_gdi_ref_sun", {}),
	("field_obelisk", "Field: Obelisk", "field.views", "field_obelisk", {}),
	("waterfall", "Field: waterfall", "waterfall.views", "fall_side", {}),
	("snow_overhang", "Glacier: ice cave", "snow.views", "snow_overhang_light", {}),
	("snow_nod_ref", "Glacier: Nod refinery", "snow.views", "snow_nod_ref", {}),
	("int_barracks", "Interior: barracks door", "interior.views", "int_barracks_door_in", {}),
	("int_ref_mct", "Interior: refinery", "interior.views", "int_ref_mct", {}),
	("int_wf_mct", "Interior: weapons factory", "interior.views", "int_wf_mct", {}),
	("vehicles_day", "Hourglass: vehicles", "geo_vehicles_day.views", "geo_vday_row", {
		"OPENW3D_CAPTURE_MODELS": "v_gdi_medtnk,v_gdi_mammth,v_gdi_humvee,v_nod_buggy,v_gdi_apc",
		"OPENW3D_CAPTURE_MODELS_AT": "-3 -115 180", "OPENW3D_CAPTURE_MODELS_SPACING": "9"}),
	("effects", "Field: explosions, fire, smoke", "effects.views", "effects_fight", {
		"OPENW3D_CAPTURE_BLASTS": "30 5 Explosion_Tank_01,Explosion_Shell_Heavy,Explosion_Rocket_Light,Explosion_Grenade_01,"
								  "Explosion_Barrel_Fuel,Ground Explosion 01,Explosion_Shell_Artillery,Explosion_Rocket_SAM",
		"OPENW3D_CAPTURE_EFFECTS_AT": "45 -27"}),
	("firing", "Islands: chaingun", "firing.views", "firing_wall", {"OPENW3D_CAPTURE_FIRE": "40 90 Weapon_Chaingun_Player 3"}),
]
MAPS = {"islands.views": "C&C_Islands.mix", "rain.views": "C&C_Islands.mix", "firing.views": "C&C_Islands.mix",
		"field.views": "C&C_Field.mix", "waterfall.views": "C&C_Field.mix", "interior.views": "C&C_Field.mix",
		"effects.views": "C&C_Field.mix", "snow.views": "C&C_Glacier_Flying.mix",
		"geo_vehicles_day.views": "C&C_Hourglass.mix"}
SEQUENCE = {"effects": "30 {n} 1", "firing": "30 {n} 1"}		# default "60 {n} 1" with the held view


def enhancement_flags() -> list[str]:
	text = (TREE / "Code/ww3d2/rhi/rhi_enhancements.h").read_text()
	flags = re.findall(r'\{\s*RhiEnhancement::\w+,\s*"\w+",\s*"(--[a-z-]+)"', text)
	if len(flags) < 30:
		sys.exit(f"sbs_video: only {len(flags)} enhancement flags found in rhi_enhancements.h")
	return flags


def game_args(on: bool) -> list[str]:
	value = "on" if on else "off"
	args = []
	for flag in enhancement_flags() + ["--rt-shadows", "--rt-ao", "--rt-reflections", "--rt-gi", "--rt-relight",
										"--hd-textures", "--debris"]:
		args += [flag, value]
	return args + (["--upscaler", "taau", "--render-scale", "1"] if on else ["--upscaler", "none"])


def capture(name: str, map_name: str, env: dict, views: Path | None, on: bool) -> Path:
	out = RESULTS / name
	if (out / "summary.json").exists():
		print(f"sbs_video: {name} exists, kept")
		return out
	cmd = [sys.executable, "-I", str(RRTEST), "capture", name, "--map", map_name, "--force"]
	for k, v in {**env, "OPENW3D_CONFIG_INI": INI_NAME}.items():
		cmd += ["--env", f"{k}={v}"]
	if views is not None:
		cmd += ["--views", str(views)]
	cmd += ["--"] + game_args(on)
	print("sbs_video:", " ".join(cmd[3:6]), flush=True)
	code = subprocess.run(cmd).returncode
	if code != 0:
		sys.exit(f"sbs_video: capture {name} failed ({code})")
	return out


def frames_of(dirs: list[Path]) -> list[Path]:
	frames = []
	for d in dirs:
		frames += sorted(d.glob("seq_*.tga"), key=lambda p: int(p.stem[4:]))
	return frames


def capture_scenes(prefix: str, only: set[str] | None, seconds: float, scratch: Path) -> dict:
	"""{scene: (title, {False: [frames], True: [frames]})}"""
	runs = {}
	if only is None or "intro" in only:
		parts = {False: [], True: []}
		for on in (False, True):
			for c, start in enumerate(range(0, INTRO_FRAMES, INTRO_CHUNK)):
				n = min(INTRO_CHUNK, INTRO_FRAMES - start)
				env = {"OPENW3D_CAPTURE_CAMPAIGN": "1", "OPENW3D_CAPTURE_SEQUENCE": f"{start} {n} 1"}
				parts[on].append(capture(f"{prefix}_intro_{'on' if on else 'off'}_{c}", "M01.mix", env, None, on))
		runs["intro"] = ("Mission 1: intro", {on: frames_of(d) for on, d in parts.items()})
	n = round(seconds * FPS)
	for name, title, views_file, view, extra in SCENES:
		if only is not None and name not in only:
			continue
		line = next(l for l in (VISUAL_SET / views_file).read_text().splitlines() if l.split()[:1] == [view])
		views = scratch / f"{name}.views"
		views.write_text(line + "\n")
		env = dict(extra)
		env["OPENW3D_CAPTURE_SEQUENCE"] = SEQUENCE.get(name, "60 {n} 1").format(n=n)
		if name not in SEQUENCE:
			env["OPENW3D_CAPTURE_SEQUENCE_VIEW"] = "1"
		dirs = {on: capture(f"{prefix}_{name}_{'on' if on else 'off'}", MAPS[views_file], env, views, on)
				for on in (False, True)}
		runs[name] = (title, {on: frames_of([d]) for on, d in dirs.items()})
	return runs


def label(text: str, x: str, size: int) -> str:
	text = text.replace(":", r"\:").replace("'", "")
	return (f"drawtext=text='{text}':x={x}:y=24:fontsize={size}:fontcolor=white:"
			"box=1:boxcolor=black@0.55:boxborderw=12")


def encode_scene(title: str, frames: dict, half: int, out: Path, scratch: Path) -> None:
	count = min(len(frames[False]), len(frames[True]))
	if count == 0:
		sys.exit(f"sbs_video: no frames for {title}")
	if len(frames[False]) != len(frames[True]):
		print(f"sbs_video: {title}: {len(frames[False])} off vs {len(frames[True])} on frames, using {count}")
	inputs = []
	for on in (False, True):
		lst = scratch / f"{out.stem}_{'on' if on else 'off'}.txt"
		lst.write_text("".join(f"file '{p}'\nduration {1 / FPS:.6f}\n" for p in frames[on][:count]))
		inputs += ["-f", "concat", "-safe", "0", "-i", str(lst)]
	graph = (f"[0]scale={half}:-2,setsar=1,{label('Original', '24', 30)}[a];"
			 f"[1]scale={half}:-2,setsar=1,{label('Renegade Redux', '24', 30)}[b];"
			 f"[a][b]hstack,{label(title, '(w-text_w)/2', 28).replace('y=24', 'y=h-text_h-30')},"
			 f"fps={FPS},format=yuv420p[v]")
	subprocess.run(["ffmpeg", "-v", "error", "-y", *inputs, "-filter_complex", graph, "-map", "[v]",
					"-frames:v", str(count), "-c:v", "libx264", "-preset", "slow", "-crf", "17", str(out)], check=True)


def main() -> int:
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("prefix", help="run name prefix (start it with your issue id)")
	ap.add_argument("out", help="output .mp4")
	ap.add_argument("--only", nargs="+", metavar="SCENE", help="only these scenes (intro and the SCENES names)")
	ap.add_argument("--seconds", type=float, default=5.0, help="game seconds per held scene (default 5)")
	ap.add_argument("--size", default="1280x720", help="capture size of each half (default 1280x720)")
	args = ap.parse_args()
	width, height = (int(v) for v in args.size.split("x"))
	cfg = rrtest.Config()
	src = cfg.game_dir / "openw3d.ini"
	(cfg.game_dir / INI_NAME).write_text(rrtest.windowed_ini(src.read_text(errors="replace") if src.is_file() else "",
															 width, height))
	out = Path(args.out).resolve()
	scratch = out.parent / f"{out.stem}_parts"
	scratch.mkdir(parents=True, exist_ok=True)
	runs = capture_scenes(args.prefix, set(args.only) if args.only else None, args.seconds, scratch)
	parts = []
	for name, (title, frames) in runs.items():
		part = scratch / f"{name}.mp4"
		encode_scene(title, frames, width, part, scratch)
		parts.append(part)
		print(f"sbs_video: {part}", flush=True)
	concat = scratch / "parts.txt"
	concat.write_text("".join(f"file '{p}'\n" for p in parts))
	subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(concat), "-c", "copy",
					str(out)], check=True)
	print(f"sbs_video: {out}")
	return 0


if __name__ == "__main__":
	sys.exit(main())
