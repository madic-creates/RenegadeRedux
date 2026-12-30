#!/usr/bin/env python3
"""docs/COMPARISON.md and docs/comparison.html from one shot list (SHOTS and HIGHLIGHTS below).

Usage: python -I tools/linux/comparison_pages.py images <run_prefix> [--results DIR] [--only NAME ...]
       python -I tools/linux/comparison_pages.py pages
       python -I tools/linux/comparison_pages.py readme
       python -I tools/linux/comparison_pages.py check
Example: python -I tools/linux/comparison_pages.py images td-dde4ee_cmp    # runs of tools/linux/comparison_capture.py

images: the pairs of docs/images/comparison, 860 px wide, from the captures (needs Pillow), then jpegoptim over all of them
        ($JPEGOPTIM, default jpegoptim); removes pictures no shot names. --only: just these pictures, the others stay.
pages:  writes the shot parts of both pages. The rest of comparison.html (style, slider) stays as it is.
readme: docs/images/readme_comparison.jpg, the side-by-side picture of README.md, from one pair of docs/images/comparison.
check:  both pages are as `pages` writes them, every picture exists, none is left over (also in the test gate).
"""
from __future__ import annotations

import argparse
import html
import json
import os
import re
import shlex
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

TREE = Path(__file__).resolve().parents[2]
DOCS = TREE / "docs"
IMAGES = "images/comparison"
WIDTH = 860
README_PICTURE = DOCS / "images/readme_comparison.jpg"
README_SHOT = "tib_gdi_near"
README_CROP = (150, 32, 710, 360)		# without the HUD text at the top
SUFFIXES = ("", "_rooms", "_extra")		# run folders of comparison_capture.py per side

INTRO = "Screenshots of the same camera views with the original look (\"Before\") and with everything Renegade Redux adds (\"After\")."
BEFORE = "the original look: every enhancement, ray tracing, the HD textures and the upscaler switched off."
AFTER = ("`main` at `0d45386b` (2026-12-30) with every enhancement on, ray tracing, TAAU at full resolution and "
		 "the HD textures of version 27.")
SETTINGS = ("Both are rendered by the same executable at 3440x1440 with fixed settings, none from a player's `openw3d.ini`; only the "
			"enhancement switches differ. Indoor views use the level's lightmaps (the menu's default). Outdoor views use its vertex "
			"lighting on both sides, because grass does not grow with lightmaps yet: with the default setting the \"After\" pictures "
			"outdoors have no grass blades at the moment.")
ALL_VIEWS = ("The visual test set, then the views of the newer features. In a few views (north beach, view across the map on C&C_Field) "
			 "part of the ground is missing on both sides: the camera stands where a player never does, and the level is not drawn there.")
HOW = """## How these were made

With the Linux test tool (see [LINUX_CROSS_BUILD.md](LINUX_CROSS_BUILD.md)): the captures of both sides, the image pairs (Pillow and jpegoptim), then both pages from the shot list in `comparison_pages.py`. Change texts and shots there, not in the pages; the test gate compares them.

```
python -I tools/linux/comparison_capture.py showcase
python -I tools/linux/comparison_pages.py images showcase
python -I tools/linux/comparison_pages.py pages
```"""

# (section, [(caption, <entry>/<view> of the capture, picture name)])
SHOTS = [
	("Night base (C&C_Field)", [
		("GDI Advanced Guard Tower", "field/field_agt_tower", "field_agt_tower"),
		("View across the map into the distance", "field/field_distance_haze", "field_distance_haze"),
		("GDI refinery", "field/field_gdi_ref_sun", "field_gdi_ref_sun"),
		("Ground close up", "field/field_ground_closeup", "field_ground_closeup"),
		("Nod base corner in shadow", "field/field_nod_shadow_corner", "field_nod_shadow_corner"),
		("Nod base with Obelisk", "field/field_obelisk", "field_obelisk"),
		("Base wall", "field/field_shadow_wall", "field_shadow_wall"),
		("Night sky", "field/field_sky", "field_sky"),
		("Weapons factory from outside", "field/field_wf_exterior", "field_wf_exterior"),
	]),
	("Interiors (C&C_Field)", [
		("Barracks, door to the outside", "interior/int_barracks_door_in", "int_barracks_door_in"),
		("Barracks door from outside", "interior/int_barracks_door_out", "int_barracks_door_out"),
		("Barracks, east side", "interior/int_barracks_e", "int_barracks_e"),
		("Barracks, far end", "interior/int_barracks_far", "int_barracks_far"),
		("Barracks, north side", "interior/int_barracks_n", "int_barracks_n"),
		("Nod refinery control room", "interior/int_nodref_mct", "int_nodref_mct"),
		("Refinery corridor", "interior/int_ref_corridor", "int_ref_corridor"),
		("Refinery control room", "interior/int_ref_mct", "int_ref_mct"),
		("Weapons factory control room", "interior/int_wf_mct", "int_wf_mct"),
		("Hand of Nod, master control terminal", "interior_more/int_hon_mct", "int_hon_mct"),
		("Airstrip tower from the door", "interior_more/int_atr_door", "int_atr_door"),
		("Airstrip tower, master control terminal", "interior_more/int_atr_mct", "int_atr_mct"),
	]),
	("Power plants (C&C_Hourglass)", [
		("GDI power plant, master control terminal", "interior_power/int_gpwr_mct", "int_gpwr_mct"),
		("Nod power plant from the door", "interior_power/int_npwr_door", "int_npwr_door"),
		("Nod power plant, master control terminal", "interior_power/int_npwr_mct", "int_npwr_mct"),
	]),
	("Sunset island (C&C_Islands)", [
		("North beach", "islands/islands_beach_n", "islands_beach_n"),
		("Cliff rock", "islands/islands_cliff_rock", "islands_cliff_rock"),
		("View into the distance", "islands/islands_distance_haze", "islands_distance_haze"),
		("Foliage", "islands/islands_foliage", "islands_foliage"),
		("GDI refinery", "islands/islands_gdi_ref", "islands_gdi_ref"),
		("Nod refinery", "islands/islands_nod_ref", "islands_nod_ref"),
		("GDI base wall", "islands/islands_shadow_wall", "islands_shadow_wall"),
		("Shore and water", "islands/islands_shore_water", "islands_shore_water"),
		("Sky and sun", "islands/islands_sky_sun", "islands_sky_sun"),
		("Weapons factory from outside", "islands/islands_wf_exterior", "islands_wf_exterior"),
	]),
	("Rain (C&C_Islands)", [
		("Cliff rock in the rain", "rain/rain_cliff_rock", "rain_cliff_rock"),
		("Foliage in the rain", "rain/rain_foliage", "rain_foliage"),
		("GDI refinery in the rain", "rain/rain_gdi_ref", "rain_gdi_ref"),
		("Wet ground close up", "rain/rain_ground_closeup", "rain_ground_closeup"),
		("Base wall in the rain", "rain/rain_shadow_wall", "rain_shadow_wall"),
		("Beach and water in the rain", "rain/rain_shore_water", "rain_shore_water"),
		("Weapons factory in the rain", "rain/rain_wf_exterior", "rain_wf_exterior"),
	]),
	("Snow (C&C_Glacier_Flying)", [
		("GDI Advanced Guard Tower", "snow/snow_agt", "snow_agt"),
		("View into the distance", "snow/snow_distance", "snow_distance"),
		("GDI refinery", "snow/snow_gdi_ref", "snow_gdi_ref"),
		("Snow close up", "snow/snow_ground_closeup", "snow_ground_closeup"),
		("Guard tower", "snow/snow_guard_tower", "snow_guard_tower"),
		("Nod refinery wall", "snow/snow_nod_ref", "snow_nod_ref"),
		("Obelisk", "snow/snow_obelisk", "snow_obelisk"),
		("Ice cave overhang", "snow/snow_overhang_light", "snow_overhang_light"),
		("Weapons factory from outside", "snow/snow_wf_exterior", "snow_wf_exterior"),
	]),
	("Waterfall (C&C_Field)", [
		("Foot of the waterfall", "waterfall/fall_base", "fall_base"),
		("Middle of the waterfall", "waterfall/fall_mid", "fall_mid"),
		("Waterfall from the other side", "waterfall/fall_other", "fall_other"),
		("Waterfall from the side", "waterfall/fall_side", "fall_side"),
		("Waterfall from the side, low", "waterfall/fall_side_lo", "fall_side_lo"),
		("Top of the waterfall", "waterfall/fall_top", "fall_top"),
	]),
	("Explosion, frame by frame (C&C_Field)", [
		*[(f"Frame {i + 1}", f"effects/seq_00{i}", "effects_explosion" if i == 5 else f"effects_seq_00{i}") for i in range(8)],
	]),
	("Explosion by day (C&C_Hourglass)", [
		("Explosion in the sun, early", "effects_sun/seq_001", "effects_sun_1"),
		("Explosion in the sun, smoke and dust", "effects_sun/seq_003", "effects_sun_3"),
		("Explosion in the sun, second blast", "effects_sun/seq_005", "effects_sun_5"),
	]),
	("Firing, frame by frame (C&C_Islands)", [
		*[(f"Firing, frame {i + 1}", f"firing/seq_00{i}", f"firing_seq_00{i}") for i in range(8)],
	]),
	("Impacts", [
		("Bullet holes in concrete", "cmp_bullets/seq_002", "cmp_bullets"),
		("Bullets hitting the sea", "impacts_water/seq_006", "impacts_water"),
		("Bullets hitting a river at night", "impacts_water_night/seq_003", "impacts_water_night"),
	]),
	("Aircraft lamps and headlights", [
		("Helicopter over a shadowed meadow, from below (M01)", "cmp_lamps_day/cmp_lamps_under", "cmp_lamps_under"),
		("Helicopter in front of a shadowed cliff (M01)", "cmp_lamps_day/cmp_lamps_cliff", "cmp_lamps_cliff"),
		("Three aircraft over the night base, from the ground (C&C_Field)", "cmp_lamps/cmp_lamps_low", "cmp_lamps_low"),
		("Three aircraft over the night base, from above (C&C_Field)", "cmp_lamps/cmp_lamps_overview", "cmp_lamps_overview"),
		("Vehicle headlights from above (C&C_Field)", "cmp_headlights/cmp_headlights", "cmp_headlights"),
		("Vehicle headlights from the front (C&C_Field)", "cmp_headlights/cmp_headlights_front", "cmp_headlights_front"),
		("Vehicle headlights on the refinery (C&C_Field)", "cmp_headlights/cmp_headlights_beam", "cmp_headlights_beam"),
	]),
	("Rocks (M01)", [
		("Entrance of the gorge", "cmp_rocks/cmp_rocks_entrance", "cmp_rocks_entrance"),
		("Tiberium light in the gorge", "cmp_rocks/cmp_rocks_green", "cmp_rocks_green"),
		("Bend from the shade into the sun", "cmp_rocks/cmp_rocks_bend", "cmp_rocks_bend"),
		("Path between the rock walls", "cmp_rocks/cmp_rocks_sun", "cmp_rocks_sun"),
		("Sunlit wall on the right, shaded wall on the left", "cmp_rocks/cmp_rocks_path", "cmp_rocks_path"),
	]),
	("Grass and plants", [
		("Foot of a gorge wall (M01)", "cmp_grass_m01/cmp_grass_gorge_close", "cmp_grass_gorge_close"),
		("Path through the gorge (M01)", "cmp_grass_m01/cmp_grass_gorge_bend", "cmp_grass_gorge_bend"),
		("Ledge under a green cliff (C&C_Field)", "cmp_grass_field/cmp_grass_ledge", "cmp_grass_ledge"),
		("Meadow in front of a rock (C&C_Islands)", "cmp_grass_islands/cmp_grass_rock_foot", "cmp_grass_rock_foot"),
		("Top of a green rock (C&C_Islands)", "cmp_grass_islands/cmp_grass_top", "cmp_grass_top"),
		("Desert tuft (C&C_Canyon)", "cmp_desert/cmp_desert_tuft", "cmp_desert_tuft"),
		("Cactus (C&C_Canyon)", "cmp_desert/cmp_desert_cactus", "cmp_desert_cactus"),
		("Canyon wall and ground (C&C_Canyon)", "cmp_desert/cmp_desert_wide", "cmp_desert_wide"),
	]),
	("Tiberium (C&C_Islands)", [
		("Tiberium field, near", "tiberium/tib_gdi_near", "tib_gdi_near"),
		("Tiberium field by the GDI base", "tiberium/tib_gdi_mid", "tib_gdi_mid"),
		("Tiberium field by the Nod base", "tiberium/tib_nod_mid", "tib_nod_mid"),
	]),
	("Vehicles by day (C&C_Hourglass)", [
		("Row of vehicles", "geo_vehicles_day/geo_vday_row", "geo_vday_row"),
		("Humvee", "geo_vehicles_day/geo_vday_humvee_wheels", "geo_vday_humvee_wheels"),
		("Mammoth tank", "geo_vehicles_day/geo_vday_mammoth", "geo_vday_mammoth"),
		("Nod buggy", "geo_vehicles_day/geo_vday_buggy", "geo_vday_buggy"),
	]),
	("Surfaces close up", [
		("GDI refinery buttress (C&C_Islands)", "surface_close/sd_isl_gdi_corner", "sd_isl_gdi_corner"),
		("Weapons factory panel (C&C_Islands)", "surface_close/sd_isl_wf_panel", "sd_isl_wf_panel"),
		("Beach sand (C&C_Islands)", "surface_close/sd_isl_sand", "sd_isl_sand"),
		("Barracks wall (C&C_Field)", "surface_close_field/sd_fld_bar_wall", "sd_fld_bar_wall"),
		("Refinery shutter (C&C_Field)", "surface_close_field/sd_fld_ref_wall", "sd_fld_ref_wall"),
		("Concrete slab and gravel (C&C_Field)", "surface_close_field/sd_fld_concrete", "sd_fld_concrete"),
		("Guard tower base (C&C_Glacier_Flying)", "surface_close_snow/sd_snow_agt_wall", "sd_snow_agt_wall"),
	]),
]

# (section, [(text, picture name of SHOTS)])
HIGHLIGHTS = [
	("Night base lighting (C&C_Field)", [
		("Street lamps light the ground and the cliff around them and glow softly in the night air; the refinery's pipes and buttresses "
		 "throw shadows.", "field_gdi_ref_sun"),
		("Lit clouds and lamp halos fill the night sky behind the Obelisk.", "field_obelisk"),
	]),
	("Interiors", [
		("Nod power plant: a dark room still, but the walls, the floor slabs, the console and the terminal can be made out.", "int_npwr_door"),
		("Hand of Nod: the light is cooler and tints the grey walls blue; walls, floor and terminal show finer surface detail.",
		 "int_hon_mct"),
		("Refinery control room: the light has the colour of the room's lamps and falls off across the walls, instead of one strong "
		 "green tint.", "int_ref_mct"),
		("Barracks: the screens light the wall and the floor in front of them, night light falls in through the door.",
		 "int_barracks_door_in"),
		("Weapons factory: a bright doorway to the next room, the floor emblem and the wall panels have relief.", "int_wf_mct"),
	]),
	("Aircraft lamps and headlights", [
		("A transport helicopter's landing lamp lights the shadowed cliff in front of it, its red position lamp tints the ground. "
		 "Before, the lamps were only bright dots.", "cmp_lamps_under"),
		("Headlights light the ground in front of the vehicles and the refinery wall. Before, they lit nothing.", "cmp_headlights"),
	]),
	("Rocks (M01)", [
		("The rock walls have finer cracks and relief, the far wall stands in the sun and grass lines the path.", "cmp_rocks_sun"),
		("The sunlit wall is bright and the wall across the path lies in shade. Before, both had nearly the same light.", "cmp_rocks_path"),
		("The green light of the Tiberium falls on one part of the wall and the path and leaves the rest dark, instead of "
		 "tinting everything.", "cmp_rocks_green"),
	]),
	("Grass and plants", [
		("Grass blades grow up to the rock and a little way up the green foot of the wall, thinning out with the slope.",
		 "cmp_grass_gorge_close"),
		("Sunlit grass with the shadow of the refinery across it.", "islands_nod_ref"),
		("Desert plants stand in the sun with a shadow on the ground, the soil around them has stones and relief.", "cmp_desert_tuft"),
	]),
	("Tiberium", [
		("Clusters of crystals grow out of cracked ground and light it green.", "tib_gdi_near"),
	]),
	("Explosions", [
		("The fireball keeps its shape and colour instead of clipping to white and yellow, with smoke around it and debris in the air.",
		 "effects_explosion"),
		("By day the dust and smoke take the sunlight and no longer end in a hard line on the ground.", "effects_sun_3"),
	]),
	("Impacts", [
		("Bullet holes are small dark holes in the concrete instead of bright rings.", "cmp_bullets"),
		("A bullet that hits the river leaves a ring on the water. This frame of the original shows nothing yet.", "impacts_water_night"),
	]),
	("Surface relief and HD textures", [
		("Grooves and slabs in the concrete have depth and shade in the low sun, and the texture stays sharp up close.",
		 "sd_isl_gdi_corner"),
		("The shutter is sharp at arm's length.", "sd_fld_ref_wall"),
		("The snow has fine structure and is strewn with small dark stones.", "snow_ground_closeup"),
	]),
	("Vehicles", [
		("Round tyres, a window that reflects the sky, dirt along the lower body and a shadow on the ground.", "geo_vday_humvee_wheels"),
	]),
	("Water and rain", [
		("The falling water has streaks and foam and stands out from the rock.", "fall_side"),
		("Rain leaves puddles and dark wet sand on the beach; the sea reflects the rocks.", "rain_shore_water"),
	]),
	("Snow and ice cave (C&C_Glacier_Flying)", [
		("Light falling through the cave opening scatters in the air.", "snow_overhang_light"),
		("The pipe throws a shadow on the refinery wall.", "snow_nod_ref"),
	]),
]

def names() -> list[str]:
	return [name for _, shots in SHOTS for _, _, name in shots]


def pictures() -> set[str]:
	return {f"{name}_{side}.jpg" for name in names() for side in ("before", "after")}


def markdown() -> str:
	def pair(name: str, alt: str) -> list[str]:
		return [f"![{alt}, before]({IMAGES}/{name}_before.jpg)", f"![{alt}, after]({IMAGES}/{name}_after.jpg)"]

	captions = {name: caption for _, shots in SHOTS for caption, _, name in shots}
	out = ["# Before and after: the visual upgrade", INTRO + " The first part shows highlights; [All views](#all-views) lists "
		   "every view. To compare them with a slider, open [comparison.html](comparison.html) in a browser.",
		   f"- Before: {BEFORE}\n- After: {AFTER}", SETTINGS]
	for title, shots in HIGHLIGHTS:
		out.append(f"## {title}")
		for text, name in shots:
			before, after = pair(name, captions[name])
			out += [text, "Before:", before, "After:", after]
	out += ["## All views", ALL_VIEWS]
	for title, shots in SHOTS:
		out.append(f"### {title}")
		for caption, _, name in shots:
			out += [f"{caption}: before / after", *pair(name, caption)]
	return "\n\n".join(out + [HOW]) + "\n"


def html_shots() -> list[list[str]]:
	rows = []
	for title, shots in HIGHLIGHTS:
		rows += [[title if i == 0 else "", text, name] for i, (text, name) in enumerate(shots)]
	rows.append(["All views", ALL_VIEWS, ""])
	for title, shots in SHOTS:
		rows += [[title if i == 0 else "", caption, name] for i, (caption, _, name) in enumerate(shots)]
	return rows


def html_page(page: str) -> str:
	def code(text: str) -> str:
		return re.sub(r"`([^`]+)`", r"<code>\1</code>", html.escape(text, quote=False))

	intro = (f"<p>{code(INTRO)} Left of the slider is before, right of it after. Drag the slider, or focus an image and use the "
			 f"arrow keys.</p>\n<p>Before: {code(BEFORE)} After: {code(AFTER)}</p>\n<p>{code(SETTINGS)}</p>\n")
	shots = "const shots = [\n" + "".join(f"  {json.dumps(row, ensure_ascii=False)},\n" for row in html_shots()) + "];\n"
	page, a = re.subn(r"(<h1>[^\n]*</h1>\n).*?(<div id=\"list\">)", lambda m: m[1] + intro + m[2], page, count=1, flags=re.S)
	page, b = re.subn(r"const shots = \[\n.*?\n\];\n", lambda m: shots, page, count=1, flags=re.S)
	if a != 1 or b != 1:
		raise SystemExit("comparison_pages: comparison.html lacks the intro or the shot list")
	return page


def write_pages() -> None:
	(DOCS / "COMPARISON.md").write_text(markdown())
	page = DOCS / "comparison.html"
	page.write_text(html_page(page.read_text()))


def problems() -> list[str]:
	"""What is wrong with the pages and their pictures; empty if all is well."""
	found = []
	all_names = names()
	found += [f"{n}: listed twice" for n in sorted({n for n in all_names if all_names.count(n) > 1})]
	found += [f"{name}: a highlight that is not in SHOTS" for _, shots in HIGHLIGHTS for _, name in shots if name not in all_names]
	if found:
		return found
	md, page = (DOCS / "COMPARISON.md").read_text(), (DOCS / "comparison.html").read_text()
	if md != markdown():
		found.append("COMPARISON.md is not what `comparison_pages.py pages` writes")
	if page != html_page(page):
		found.append("comparison.html is not what `comparison_pages.py pages` writes")
	there, wanted = {p.name for p in (DOCS / IMAGES).iterdir()}, pictures()
	linked = set(re.findall(rf"\({IMAGES}/([^)]+)\)", md))
	found += [f"{IMAGES}/{n} missing" for n in sorted((wanted | linked) - there)]
	found += [f"{IMAGES}/{n} is not used" for n in sorted(there - (wanted & linked))]
	return found


def capture_file(results: Path, prefix: str, side: str, view: str) -> Path:
	for suffix in SUFFIXES:
		path = results / f"{prefix}_{side}{suffix}" / f"{view}.tga"
		if path.is_file():
			return path
	raise SystemExit(f"comparison_pages: no capture {view} ({side}) of {prefix} in {results}")


def write_images(prefix: str, results: Path, only: list[str] | None = None) -> None:
	from PIL import Image
	out = DOCS / IMAGES
	out.mkdir(parents=True, exist_ok=True)
	def convert(job: tuple[Path, Path]) -> None:
		img = Image.open(job[0]).convert("RGB")
		img = img.resize((WIDTH, round(img.height * WIDTH / img.width)), Image.LANCZOS)
		img.save(job[1], quality=82, optimize=True, progressive=True)

	jobs = [(capture_file(results, prefix, side, view), out / f"{name}_{side}.jpg")
			for _, shots in SHOTS for _, view, name in shots if not only or name in only for side in ("before", "after")]
	with ThreadPoolExecutor(max_workers=8) as pool:
		list(pool.map(convert, jobs))
	for path in out.iterdir():
		if path.name not in pictures():
			path.unlink()
	size = sum(p.stat().st_size for p in out.iterdir())
	optim = shlex.split(os.environ.get("JPEGOPTIM", "jpegoptim"))
	subprocess.run([*optim, "--strip-all", "--quiet", *sorted(target.name for _, target in jobs)], cwd=out, check=True)
	after = sum(p.stat().st_size for p in out.iterdir())
	print(f"{len(pictures())} pictures, {size / 1e6:.2f} MB, {after / 1e6:.2f} MB after jpegoptim")


def write_readme_picture() -> None:
	from PIL import Image, ImageDraw, ImageFont
	width, height = README_CROP[2] - README_CROP[0], README_CROP[3] - README_CROP[1]
	gap = 6
	sheet = Image.new("RGB", (2 * width + gap, height), "white")
	draw = ImageDraw.Draw(sheet)
	font = ImageFont.load_default(24)
	for x, side, label in ((0, "before", "Original"), (width + gap, "after", "Renegade Redux")):
		with Image.open(DOCS / IMAGES / f"{README_SHOT}_{side}.jpg") as img:
			sheet.paste(img.crop(README_CROP), (x, 0))
		draw.text((x + 14, 10), label, font=font, fill="white", stroke_width=2, stroke_fill="black")
	sheet.save(README_PICTURE, quality=82, optimize=True, progressive=True)
	optim = shlex.split(os.environ.get("JPEGOPTIM", "jpegoptim"))
	subprocess.run([*optim, "--strip-all", "--quiet", README_PICTURE.name], cwd=README_PICTURE.parent, check=True)
	print(f"{README_PICTURE.name}: {README_PICTURE.stat().st_size / 1e3:.0f} kB")


def main() -> int:
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	sub = ap.add_subparsers(dest="command", required=True)
	p = sub.add_parser("images")
	p.add_argument("prefix", help="run prefix given to comparison_capture.py")
	p.add_argument("--results", type=Path, help="folder of the runs (default: rrtest.py's results folder)")
	p.add_argument("--only", nargs="+", metavar="NAME", choices=names(), help="only these pictures")
	sub.add_parser("pages")
	sub.add_parser("readme")
	sub.add_parser("check")
	args = ap.parse_args()
	if args.command == "images":
		results = args.results
		if results is None:
			sys.path.insert(0, str(TREE / "tools/linux"))
			import rrtest
			results = Path(rrtest.Config().results_dir)
		write_images(args.prefix, results, args.only)
	elif args.command == "pages":
		write_pages()
	elif args.command == "readme":
		write_readme_picture()
	else:
		found = problems()
		print("\n".join(found) or "comparison pages: OK")
		return 1 if found else 0
	return 0


if __name__ == "__main__":
	sys.exit(main())
