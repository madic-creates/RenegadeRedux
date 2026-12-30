#!/usr/bin/env python3
"""Split-screen video with sound: one picture, left half every enhancement off, right half every enhancement on.

Usage: python -I tools/linux/split_video.py <out.mp4> [--video RELEASE] [--only NAME ...] [--skip-record] [--size WxH]
Example: python -I tools/linux/split_video.py ~/renegade-captures/td-e25f2f/split.mp4 --only intro

Both sides are real recordings: OBS (started, its scene showing the desktop or the game window, with the game's audio)
is driven through obs-cmd, one recording per scene and side. The game window is found in the recording by itself (the
area that turns white), nothing may cover it. The game runs with OPENW3D_CAPTURE_RECORD (Code/Commando/capturerecord.h):
fixed time steps, so both runs simulate the same frames, paced to the wall clock, so picture and sound run at normal
speed. A white screen before and after each scene marks where to cut. The sound comes from the "on" run.

OBS websocket: obs-cmd reads the address and password from OBS_WEBSOCKET_URL (obsws://localhost:4455/<password>); the
tool never prints it. While it records, OBS writes the full canvas size (a downscaled output would halve the game
picture); the old output size is set again afterwards. Nothing else in OBS is changed. Recordings are moved to <out>_parts/ and kept for
--skip-record; --clean deletes them after the merge. <out> must lie outside the repo (game picture and sound).
A scene of SAVED starts from a single player savegame (--save FILE, not in the repo): the game loads a copy of it.
The game needs a build with sound (rrtest.py build --media).
Needs ffmpeg with drawtext. Pure standard library otherwise.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

TREE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(TREE / "tools/linux"))
import rrtest  # noqa: E402
import sbs_video  # noqa: E402  (off/on flag sets, visual set folder)

INI_NAME = "rrtest_ini_split_video.ini"
MIN_FREE_GB = 10
WHITE = 225						# darkest pixel of a marker frame (video levels, encoder noise)
START_MARKER_SECONDS = 1.5		# the game shows it 2 s ...
END_MARKER_SECONDS = 0.5		# ... and this one 1 s; shorter white runs are the scene's own
PROBE_W, PROBE_H = 32, 18
SAMPLE_FPS = 4					# coarse search for the marker

FIELD, ISLANDS, HOURGLASS = "C&C_Field.mix", "C&C_Islands.mix", "C&C_Hourglass.mix"
VEHICLE_ROW = {"OPENW3D_CAPTURE_MODELS": "v_gdi_medtnk,v_gdi_mammth,v_gdi_humvee,v_nod_buggy,v_gdi_apc",
			   "OPENW3D_CAPTURE_MODELS_AT": "-3 -115 180", "OPENW3D_CAPTURE_MODELS_SPACING": "9"}
BLASTS = ("60 20 Explosion_Tank_01,Explosion_Shell_Heavy,Explosion_Rocket_Light,Explosion_Grenade_01,"
		  "Explosion_Barrel_Fuel,Ground Explosion 01,Explosion_Shell_Artillery,Explosion_Rocket_SAM")

PATHS = "video_031.views"
HELD = {"OPENW3D_CAPTURE_SEQUENCE_VIEW": "1"}

# name: (title, map, (views file, view, ...) or None, start s, length s, extra environment). With more than one view the
# camera glides through them (OPENW3D_CAPTURE_PATH). Frame numbers in the hooks count 1/30 s of game time from the
# level's start; OPENW3D_PLAY_INPUT counts seconds from the scene's start.
SCENES = {
	"intro": ("Mission 1: intro", "M01.mix", None, 0, 73, {"OPENW3D_CAPTURE_CAMPAIGN": "1"}),
	"fight": ("Field: explosions, fire, smoke", FIELD, ("effects.views", "effects_fight"), 1.5, 8,
			  {"OPENW3D_CAPTURE_SEQUENCE_VIEW": "1", "OPENW3D_CAPTURE_BLASTS": BLASTS, "OPENW3D_CAPTURE_EFFECTS_AT": "45 -27"}),
	"firing": ("Islands: chaingun", ISLANDS, ("firing.views", "firing_wall"), 2, 6,
			   {"OPENW3D_CAPTURE_FIRE": "75 195 Weapon_Chaingun_Player 3"}),
	"walk": ("Islands: GDI refinery on foot", ISLANDS, None, 2, 8,
			 {"OPENW3D_CAPTURE_PLAYER_AT": "-62 50 144",
			  "OPENW3D_PLAY_INPUT": "0.5 forward 1; 3 forward 0; 3 left 1; 4.5 left 0; 4.5 fire 1; 6 fire 0; 6 right 1; 7.5 right 0"}),
	"rain": ("Islands in rain: shore", ISLANDS, ("rain.views", "rain_shore_water"), 3, 6,
			 {"OPENW3D_CAPTURE_SEQUENCE_VIEW": "1", "OPENW3D_CAPTURE_RAIN": "2"}),
	"vehicles": ("Hourglass: vehicles", "C&C_Hourglass.mix", ("geo_vehicles_day.views", "geo_vday_row"), 3, 5,
				 {"OPENW3D_CAPTURE_SEQUENCE_VIEW": "1", **VEHICLE_ROW}),
	"barracks": ("Relit world: GDI barracks", FIELD, (PATHS, "v_barracks_1", "v_barracks_2", "v_barracks_3"), 3, 8, HELD),
	"refinery": ("Relit world: GDI refinery", FIELD, (PATHS, "v_refinery_1", "v_refinery_2", "v_refinery_3"), 3, 7, HELD),
	"hand": ("Relit world: Hand of Nod", FIELD, (PATHS, "v_hand_1", "v_hand_2"), 3, 7, HELD),
	"nodpower": ("Relit world: Nod power plant", HOURGLASS, (PATHS, "v_nodpower_1", "v_nodpower_2"), 3, 7, HELD),
	"eye": ("Eye adaptation: into a dark building and back", "C&C_Canyon.mix", None, 3, 13.5,
			{"OPENW3D_CAPTURE_PLAYER_AT": "38.37 102.5 270",
			 "OPENW3D_PLAY_INPUT": "1.5 forward 1; 3.8 forward 0; 6 turnleft 1; 9 turnleft 0; 9.5 forward 1; 10.8 forward 0"}),
	"aircraft": ("Aircraft lamps light the ground", "M01.mix", (PATHS, "v_aircraft_1", "v_aircraft_2"), 4, 8,
				 {**HELD, "OPENW3D_CAPTURE_VEHICLES": "GDI_Transport_Helicopter 62 46 105 3 6.5"}),
	"fringe": ("Grass grows up the rock foot", "M01.mix", (PATHS, "v_fringe_1", "v_fringe_2", "v_fringe_3"), 3, 7, HELD),
	"plants": ("Mission 1: desert plants", "M01.mix", None, 4, 9, {"OPENW3D_CAPTURE_CAMPAIGN": "1"}),
	"holes": ("Bullet holes and impact dust", ISLANDS, ("impacts_concrete.views", "impacts_concrete"), 2, 6,
			  {"OPENW3D_CAPTURE_FIRE": "75 195 Weapon_Chaingun_Player 3"}),
	"spray": ("Water spray", ISLANDS, ("impacts_water.views", "impacts_water"), 2, 5,
			  {"OPENW3D_CAPTURE_FIRE": "75 165 Weapon_Chaingun_Player 2"}),
	"spray_night": ("Water spray at night", FIELD, ("impacts_water_night.views", "impacts_water_night"), 2, 5,
					{"OPENW3D_CAPTURE_FIRE": "75 165 Weapon_Chaingun_Player 2"}),
	"blasts": ("Explosions in the sun", HOURGLASS, (PATHS, "v_blasts_1", "v_blasts_2"), 1.5, 10,
			   {**HELD, "OPENW3D_CAPTURE_BLASTS": BLASTS.replace("60 20", "60 36"), "OPENW3D_CAPTURE_EFFECTS_AT": "-15 -85"}),
	"rocks": ("Mission 1: through the gorge", "M01.mix", None, 2, 21,
			  {"OPENW3D_PLAY_INPUT": "0.3 forward 0.6; 1.8 turnright 0.35; 6.8 turnright 0.12; 7.6 turnright 0.35; 10.6 turnright 0; "
									 "12.6 turnleft 0.25; 16.2 turnleft 0; 18 turnright 0.25; 20.2 turnright 0"}),
	"slabs": ("Surface relief: concrete", FIELD, (PATHS, "v_slabs_1", "v_slabs_2"), 3, 6, HELD),
}
# Scenes on the lightmaps (PrelitMode 2, multi-texture, what the options menu sets), both sides. The others run on vertex
# light (0; the setup's INI has no PrelitMode, which means lightmaps): grass does not grow on lightmapped ground yet.
LIGHTMAPPED = {"barracks", "refinery", "hand", "nodpower"}
# Scenes that start from the savegame given with --save; the text is what to look for in the player's list.
SAVED = {"rocks": "M01, at the gorge entrance by the first buildings, facing north-west"}
# What each release's video shows, in order (--video).
VIDEOS = {
	"0.3.0": ["intro", "fight", "firing", "walk", "rain", "vehicles"],
	"0.3.1": ["barracks", "refinery", "hand", "nodpower", "eye", "aircraft", "fringe", "plants", "holes", "spray",
			  "spray_night", "blasts", "slabs"],
}


class SplitError(Exception):
	pass


# ---- markers ----

def white_runs(darkest: list[int]) -> list[tuple[int, int]]:
	"""[first, end) of every run of white frames, from the darkest pixel of each frame."""
	runs, first = [], None
	for i, value in enumerate(list(darkest) + [0]):
		if value >= WHITE and first is None:
			first = i
		elif value < WHITE and first is not None:
			runs.append((first, i))
			first = None
	return runs


def scene_range(darkest: list[int], fps: int) -> tuple[int, int]:
	"""[first, end) frame of the scene between the long white marker before it and the shorter one after it."""
	runs = white_runs(darkest)
	start = next((r for r in runs if r[1] - r[0] >= START_MARKER_SECONDS * fps), None)
	if start is None:
		raise SplitError("no start marker: the recording shows no full white game picture of "
						 f"{START_MARKER_SECONDS} s (is the game window covered?)")
	end = next((r for r in runs if r[0] >= start[1] and r[1] - r[0] >= END_MARKER_SECONDS * fps), None)
	if end is None:
		raise SplitError("no end marker after the scene")
	return start[1], end[0]


def darkest_pixels(raw: bytes) -> list[int]:
	size = PROBE_W * PROBE_H
	return [min(raw[i:i + size]) for i in range(0, len(raw) - size + 1, size)]


def gray_frames(video: Path, filters: str, before: list[str] = (), after: list[str] = ()) -> bytes:
	return subprocess.run(["ffmpeg", "-v", "error", *before, "-i", str(video), "-an", "-vf", filters + ",format=gray", *after,
						   "-f", "rawvideo", "-"], check=True, stdout=subprocess.PIPE).stdout


def marker_sample(counts: list[int], cells: int) -> tuple[int, int]:
	"""[first, end) of the first run of coarse samples in which at least 10 % of the picture turned white and stayed so,
	from the number of white cells of each sample (the desktop around the game may hold white areas of its own)."""
	need = max(1, cells // 10)
	for i in range(1, len(counts)):
		if counts[i] - counts[i - 1] >= need:
			base = counts[i - 1] + need
			end = i
			while end < len(counts) and counts[end] >= base:
				end += 1
			if end - i >= int(START_MARKER_SECONDS * SAMPLE_FPS) and end < len(counts):
				return i, end
	raise SplitError("no white marker of the game in the recording (is the game on the recorded screen, uncovered?)")


def white_rect(marker: bytes, scene: bytes, width: int) -> tuple[int, int, int, int]:
	"""x, y, w, h of the area that is white in the marker frame and not in the scene frame."""
	height = len(marker) // width
	is_white = bytes(1 if v >= WHITE else 0 for v in range(256))
	is_dark = bytes(0 if v >= WHITE else 1 for v in range(256))
	white, dark = marker.translate(is_white), scene.translate(is_dark)
	both = (int.from_bytes(white, "big") & int.from_bytes(dark, "big")).to_bytes(len(marker), "big")

	def span(sums: list[int]) -> tuple[int, int]:
		limit = max(sums) // 2
		hits = [i for i, n in enumerate(sums) if n > limit]
		return (hits[0], hits[-1] + 1) if hits else (0, 0)
	y0, y1 = span([both.count(1, y * width, (y + 1) * width) for y in range(height)])
	x0, x1 = span([both[x::width].count(1) for x in range(width)])
	return x0, y0, x1 - x0, y1 - y0


def video_size(video: Path) -> tuple[int, int]:
	text = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
						   "-of", "csv=p=0:s=x", str(video)], check=True, stdout=subprocess.PIPE, text=True).stdout
	w, h = text.strip().strip("x").split("x")
	return int(w), int(h)


def game_rect(video: Path, aspect: float) -> tuple[int, int, int, int]:
	"""Where the game picture is in the recording (the whole desktop or only the game)."""
	width, height = video_size(video)
	w, h = width // 16, height // 16
	raw = gray_frames(video, f"fps={SAMPLE_FPS},scale={w}:{h}:flags=area")
	counts = [sum(raw[i:i + w * h].count(v) for v in range(WHITE, 256)) for i in range(0, len(raw) - w * h + 1, w * h)]
	first, end = marker_sample(counts, w * h)
	still = lambda sample: gray_frames(video, "null", ["-ss", f"{sample / SAMPLE_FPS:.3f}"], ["-frames:v", "1"])
	rect = white_rect(still((first + end) / 2), still(end + 1), width)
	if rect[2] < 320 or abs(rect[2] / max(rect[3], 1) / aspect - 1.0) > 0.01:
		raise SplitError(f"the white area {rect[2]}x{rect[3]} at {rect[0]},{rect[1]} is not the whole game picture; "
						 "something covers the game window")
	return rect


def probe(video: Path, fps: int, rect: tuple[int, int, int, int]) -> list[int]:
	# The middle of the game picture only: chat lines and the mouse at the edges do not matter.
	x, y, w, h = rect
	return darkest_pixels(gray_frames(video, f"fps={fps},crop={w // 2}:{h // 2}:{x + w // 4}:{y + h // 4},"
											 f"scale={PROBE_W}:{PROBE_H}:flags=area"))


# ---- OBS ----

def obs(*args: str) -> str:
	done = subprocess.run(["obs-cmd", *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60)
	if done.returncode != 0:
		reason = "authentication failed: set OBS_WEBSOCKET_URL" if "uthentication failed" in done.stdout else \
			"is OBS running with the websocket server enabled?"
		raise SplitError(f"obs-cmd {' '.join(args)} failed ({done.returncode}): {reason}")
	return done.stdout


def record_dir_of(text: str) -> Path:
	"""The folder in the output of `obs-cmd record-directory get`."""
	found = re.search(r'(/[^"\n]*)', text)
	if found is None:
		raise SplitError("obs-cmd record-directory get printed no folder; pass --record-dir")
	return Path(found.group(1).strip())


def video_settings_of(text: str) -> tuple[tuple[int, int], tuple[int, int], float]:
	"""Base size, output size and frame rate in the output of `obs-cmd video-settings get`."""
	base, output, fps = (re.search(p, text) for p in (r"Base Resolution: (\d+)x(\d+)", r"Output Resolution: (\d+)x(\d+)",
													  r"FPS: (\d+)/(\d+)"))
	if base is None or output is None or fps is None:
		raise SplitError("obs-cmd video-settings get: output not understood")
	return (int(base[1]), int(base[2])), (int(output[1]), int(output[2])), int(fps[1]) / int(fps[2])


def set_output_size(size: tuple[int, int]) -> None:
	obs("video-settings", "set", "--output-width", str(size[0]), "--output-height", str(size[1]))


def locked_of(text: str) -> bool:
	"""Whether the screen is locked, from the output of the busctl call in require_unlocked."""
	return text.split() == ["b", "true"]


def require_unlocked() -> None:
	"""OBS records the lock screen, not the game behind it."""
	try:
		text = subprocess.run(["busctl", "--user", "call", "org.freedesktop.ScreenSaver", "/ScreenSaver",
							   "org.freedesktop.ScreenSaver", "GetActive"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
							  text=True, timeout=10).stdout
	except (OSError, subprocess.TimeoutExpired):
		return
	if locked_of(text):
		raise SplitError("the screen is locked: unlock it and run the missing scenes again (--only)")


def recordings(folder: Path) -> set[Path]:
	return {p for p in folder.iterdir() if p.suffix.lower() in (".mkv", ".mp4", ".mov", ".flv", ".ts")}


def wait_until_written(path: Path, timeout: float = 60.0) -> None:
	deadline, last = time.monotonic() + timeout, -1
	while time.monotonic() < deadline:
		size = path.stat().st_size
		if size == last and size > 0:
			return
		last = size
		time.sleep(1.0)
	raise SplitError(f"{path} is still growing after the recording was stopped")


# ---- game ----

def scene_env(name: str, fps: int) -> dict:
	_, _, view, start, seconds, extra = SCENES[name]
	path = {"OPENW3D_CAPTURE_PATH": "1"} if view is not None and len(view) > 2 else {}
	# No vsync here and no frame limit (--max-fps 0): held to 60 fps, the game could never catch up after a late frame.
	return {**extra, **path, "OPENW3D_CAPTURE_RECORD": f"{start} {seconds} {fps}", "OPENW3D_CONFIG_INI": INI_NAME, "OPENW3D_VSYNC": "0"}


def views_text(view: tuple) -> str:
	"""The lines of (views file, view, ...), in the order named."""
	lines = {l.split()[0]: l for l in (sbs_video.VISUAL_SET / view[0]).read_text().splitlines() if l.split() and l[0] != "#"}
	return "".join(lines[name] + "\n" for name in view[1:])


def staged_ini(text: str, width: int, height: int, prelit_mode: int) -> str:
	"""The player's INI in a window of that size, with the given lightmap mode."""
	text = rrtest.windowed_ini(text, width, height)
	text, found = re.subn(r"(?m)^PrelitMode=.*$", f"PrelitMode={prelit_mode}", text)
	if found:
		return text
	text, found = re.subn(r"(?mi)^\[System\][ \t]*$", f"[System]\nPrelitMode={prelit_mode}", text, count=1)
	return text if found else text + f"\n[System]\nPrelitMode={prelit_mode}\n"


def stage_save(cfg, save: Path, run: str) -> Path:
	"""A copy of the savegame in the game's save folder for one run; the caller removes it."""
	copy = cfg.game_dir / "Data/save" / f"rrtest_{run}.sav"
	shutil.copyfile(save, copy)
	return copy


def record(cfg, name: str, on: bool, args, record_dir: Path | None, parts: Path) -> None:
	"""One game run into parts/<name>_<side>/; with OBS, the recording beside it as <name>_<side><suffix>."""
	side = "on" if on else "off"
	_, map_name, view, _, seconds, _ = SCENES[name]
	run = f"{args.prefix}_{name}_{side}"
	out = parts / run
	game_args = ["--capture-map", map_name, "--capture-out", "{out}"]
	staged = saved = None
	if shutil.disk_usage(parts).free < MIN_FREE_GB * 1e9:
		raise SplitError(f"less than {MIN_FREE_GB} GB free at {parts}")
	with cfg.lock(f"split_video {run}"):
		try:
			if view is not None:
				views = parts / f"{run}.views"
				views.write_text(views_text(view))
				staged = rrtest.stage_views_file(cfg, views, run)
				game_args += ["--capture-views", staged]
			game_args += sbs_video.game_args(on) + ["--lit-decals", side, "--max-fps", "0"] + (args.on_args.split() if on else [])
			if name in SAVED:
				saved = stage_save(cfg, args.save, run)
			before = recordings(record_dir) if record_dir else set()
			if record_dir:
				require_unlocked()
				obs("recording", "start")
			try:
				env = scene_env(name, args.fps)
				if saved is not None:
					env["OPENW3D_CAPTURE_SAVE"] = saved.name
				if args.shots:
					env["OPENW3D_PLAY_SHOTS"] = args.shots
				code = rrtest.run_game(cfg, args.exe or cfg.exe_name, game_args, env, out,
									   timeout=300.0 + seconds)
			finally:
				if record_dir:
					obs("recording", "stop")
		finally:
			rrtest._unstage(cfg, staged)
			if saved is not None:
				saved.unlink(missing_ok=True)
	manifest = (out / "capture.txt").read_text(errors="replace") if (out / "capture.txt").exists() else ""
	paced = next((l for l in manifest.splitlines() if l.startswith("record ")), None)
	if code != 0 or "result OK" not in manifest or paced is None:
		raise SplitError(f"{run}: the game run failed (exit code {code}), see {out}")
	print(f"split_video: {run}: {paced}", flush=True)
	if record_dir:
		require_unlocked()
		new = recordings(record_dir) - before
		if len(new) != 1:
			raise SplitError(f"{run}: {len(new)} new recordings in {record_dir}, expected 1")
		video = new.pop()
		wait_until_written(video)
		shutil.move(str(video), str(parts / f"{name}_{side}{video.suffix}"))


# ---- merge ----

def text_box(text: str, x: str, y: str, size: int) -> str:
	text = text.replace(":", r"\:").replace("'", "")
	return (f"drawtext=text='{text}':x={x}:y={y}:fontsize={size}:fontcolor=white:"
			"box=1:boxcolor=black@0.5:boxborderw=10")


def split_graph(title: str, off_start: int, on_start: int, frames: int, fps: int, off_rect, on_rect, size) -> str:
	"""Filter graph: left half of input 0, right half of input 1, both cut out of the recording (rect x, y, w, h) and
	at their markers, brought to the same size (w, h); sound of input 1."""
	width, height = size

	def picture(start: int, rect) -> str:
		x, y, w, h = rect
		scale = "" if (w, h) == (width, height) else f"scale={width}:{height}:flags=lanczos,"
		return (f"fps={fps},trim=start_frame={start}:end_frame={start + frames},setpts=PTS-STARTPTS,"
				f"format=yuv444p,crop={w}:{h}:{x}:{y},{scale}setsar=1")
	half = width // 4 * 2
	a = on_start / fps
	font = height // 30
	row = '0.89*h'		# below the cutscenes' picture, above the HUD's lowest lines; subtitles are at the top
	return (f"[0:v]{picture(off_start, off_rect)},crop={half}:{height}:0:0[l];"
			f"[1:v]{picture(on_start, on_rect)},crop={width - half}:{height}:{half}:0[r];"
			f"[l][r]hstack,drawbox=x={half - 1}:y=0:w=2:h=ih:color=white@0.8:t=fill,"
			f"{text_box('Original', '0.3*w-text_w/2', row, font)},{text_box('Redux', '0.7*w-text_w/2', row, font)},"
			f"{text_box(title, '(w-text_w)/2', row, height // 40)},format=yuv420p[v];"
			f"[1:a]atrim=start={a:.6f}:end={a + frames / fps:.6f},asetpts=PTS-STARTPTS,aresample=48000,"
			"aformat=channel_layouts=stereo[a]")


def has_sound(video: Path) -> bool:
	text = subprocess.run(["ffmpeg", "-nostdin", "-hide_banner", "-i", str(video), "-map", "0:a:0", "-af", "volumedetect",
						   "-f", "null", "-"], stderr=subprocess.PIPE, text=True).stderr
	level = re.search(r"max_volume: (-?[\d.]+) dB", text)
	return level is not None and float(level[1]) > -60.0


def recording_of(parts: Path, name: str, side: str) -> Path:
	found = [p for p in recordings(parts) if p.stem == f"{name}_{side}"]
	if len(found) != 1:
		raise SplitError(f"no recording {name}_{side} in {parts}")
	return found[0]


def merge(name: str, args, parts: Path) -> Path:
	videos = {side: recording_of(parts, name, side) for side in ("off", "on")}
	expected = round(SCENES[name][4] * args.fps)
	size = tuple(int(v) for v in args.size.split("x"))
	ranges, rects = {}, {}
	for side, video in videos.items():
		try:
			rects[side] = game_rect(video, size[0] / size[1])
			ranges[side] = scene_range(probe(video, args.fps, rects[side]), args.fps)
		except SplitError as e:
			raise SplitError(f"{video}: {e}") from None
		length = ranges[side][1] - ranges[side][0]
		print(f"split_video: {name} {side}: scene at frame {ranges[side][0]}, {length} frames (expected {expected}), "
			  "game picture {2}x{3} at {0},{1}".format(*rects[side]))
	frames = min(expected, *(r[1] - r[0] for r in ranges.values()))
	out = parts / f"split_{name}.mp4"
	graph = split_graph(SCENES[name][0], ranges["off"][0], ranges["on"][0], frames, args.fps,
						rects["off"], rects["on"], size)
	subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(videos["off"]), "-i", str(videos["on"]),
					"-filter_complex", graph, "-map", "[v]", "-map", "[a]", "-c:v", "libx264", "-preset", "slow",
					"-crf", "18", "-c:a", "aac", "-b:a", "192k", str(out)], check=True)
	if not has_sound(out):
		print(f"split_video: WARNING: {name} is silent (game built without --media, or OBS records no desktop audio?)")
	return out


def outside_repo(path: Path, tree: Path) -> bool:
	return tree.resolve() not in path.resolve().parents


def main() -> int:
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("out", help="output .mp4, outside the repo")
	ap.add_argument("--only", nargs="+", metavar="SCENE", choices=list(SCENES), help="only these scenes: " + ", ".join(SCENES))
	ap.add_argument("--video", choices=list(VIDEOS), default=list(VIDEOS)[-1], help="the scenes of this release's video "
					"(default %(default)s)")
	ap.add_argument("--prefix", default="split", help="run name prefix (default split)")
	ap.add_argument("--fps", type=int, default=60, help="frame rate of game and video (default 60, as OBS records)")
	ap.add_argument("--size", default="1920x1080", help="run the game in a window of this size (default 1920x1080)")
	ap.add_argument("--exe", help="deployed exe to start (default: this tree's)")
	ap.add_argument("--on-args", default="", metavar="ARGS", help="more game arguments for the on side, "
					"e.g. '--render-scale 0.67' where it does not hold 60 fps")
	ap.add_argument("--save", type=Path, help="savegame of the scenes " + ", ".join(f"{k} ({v})" for k, v in SAVED.items()))
	ap.add_argument("--record-dir", type=Path, help="where OBS writes recordings (default: asked from OBS)")
	ap.add_argument("--skip-record", action="store_true", help="only merge the recordings in <out>_parts")
	ap.add_argument("--dry-run", action="store_true", help="run the game scenes without OBS and without a merge (pace check)")
	ap.add_argument("--shots", metavar="'FIRST STEP COUNT'", help="with --dry-run: stills play_NNN.tga of both sides at these "
					"seconds of the scene (-1 is the marker), the same game frames, to judge the seam; each delays the pace a little")
	ap.add_argument("--clean", action="store_true", help="delete the merged scenes' recordings afterwards")
	args = ap.parse_args()
	if not re.fullmatch(r"[1-9]\d*x[1-9]\d*", args.size):
		ap.error("--size is WIDTHxHEIGHT")
	width, height = (int(v) for v in args.size.split("x"))
	if args.shots and not args.dry_run:
		ap.error("--shots needs --dry-run")
	out = Path(args.out).expanduser().resolve()
	if not outside_repo(out, TREE):
		ap.error("the video contains game picture and sound: write it outside the repo")
	names = args.only or VIDEOS[args.video]
	saves = [n for n in names if n in SAVED]
	if saves and not args.skip_record and not (args.save and args.save.is_file()):
		ap.error(f"{', '.join(saves)}: --save FILE is needed")
	parts = out.parent / f"{out.stem}_parts"
	parts.mkdir(parents=True, exist_ok=True)
	try:
		if not args.skip_record:
			record_dir = None
			base = output = None
			if not args.dry_run:
				if "Active: false" not in obs("recording", "status"):
					raise SplitError("OBS is recording already")
				base, output, rate = video_settings_of(obs("video-settings", "get"))
				if abs(rate - args.fps) > 0.1:
					print(f"split_video: note: OBS records {rate:g} fps, the game runs at {args.fps}", flush=True)
				record_dir = (args.record_dir or record_dir_of(obs("record-directory", "get"))).expanduser()
			cfg = rrtest.Config()
			cfg.require_game()
			ini = cfg.game_dir / "openw3d.ini"
			text = ini.read_text(errors="replace") if ini.is_file() else ""
			try:
				if base != output:
					set_output_size(base)
				for name in names:
					(cfg.game_dir / INI_NAME).write_text(staged_ini(text, width, height, 2 if name in LIGHTMAPPED else 0))
					for on in (False, True):
						record(cfg, name, on, args, record_dir, parts)
			finally:
				if base != output:
					set_output_size(output)
				(cfg.game_dir / INI_NAME).unlink(missing_ok=True)
		if args.dry_run:
			return 0
		merged = [merge(name, args, parts) for name in names]
		listing = parts / "parts.txt"
		listing.write_text("".join(f"file '{p}'\n" for p in merged))
		subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", str(listing), "-c", "copy",
						"-movflags", "+faststart", str(out)], check=True)
		if args.clean:
			for name in names:
				for side in ("off", "on"):
					recording_of(parts, name, side).unlink()
	except (SplitError, rrtest.ToolError) as e:
		sys.exit(f"split_video: {e}")
	print(f"split_video: {out}")
	return 0


if __name__ == "__main__":
	sys.exit(main())
