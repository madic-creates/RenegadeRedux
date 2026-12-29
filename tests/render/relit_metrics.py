#!/usr/bin/env python3
"""Region numbers for the Relit world checks (docs/specs/relit-world.md, "Checks").

Reads tests/render/relit_regions.json (per view: named rectangles WxH+X+Y in capture pixels, each with a kind) and
prints, per view of one capture-set run (or two: off then on), the frame mean, every region's mean, and the ratios the
spec's checks use:

  band/band_ref   painted band against the wall beside it (gone = within 15 %, ratio 0.85..1.15)
  shade/sun       outdoor shade against open sun (Islands)
  light/wall, light/floor   brightness next to a light source against the room's wall or floor
  unit_contrast   |unit - surround| / surround, luma (readability: at least today's)

Means are the RGB mean (0..255) like the older ratio tables in docs/RHI_DESIGN.md; the unit contrast uses Rec.601 luma.
Regions with a "group" are paired only within that group (e.g. two shade regions against one sun region each). With
two sets the on/off ratio of the frame mean, every region and every ratio is printed as well.

A view whose capture is missing from a run is reported as missing, not an error. Pure standard library: python -I.

  python -I tests/render/relit_metrics.py <set-dir> [<on-set-dir>] [--regions FILE] [--json OUT]
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location("rendiff", HERE / "rendiff.py")
_rendiff = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_rendiff)
read_tga = _rendiff.read_tga

KINDS = {"band", "band_ref", "wall", "floor", "light", "shade", "sun", "unit", "unit_surround"}
# numerator kind, denominator kind, ratio name, use luma contrast instead of a plain ratio
PAIRS = [
    ("band", "band_ref", "band/band_ref", False),
    ("shade", "sun", "shade/sun", False),
    ("light", "wall", "light/wall", False),
    ("light", "floor", "light/floor", False),
    ("unit", "unit_surround", "unit_contrast", True),
]


def parse_rect(text: str) -> tuple[int, int, int, int]:
    """'WxH+X+Y' -> (x, y, w, h)."""
    m = re.fullmatch(r"(\d+)x(\d+)\+(\d+)\+(\d+)", text.strip())
    if not m:
        raise ValueError(f"rectangle {text!r} is not WxH+X+Y")
    w, h, x, y = (int(v) for v in m.groups())
    if w == 0 or h == 0:
        raise ValueError(f"rectangle {text!r} is empty")
    return x, y, w, h


def load_regions(path: Path) -> dict:
    """{view: [ {name, kind, rect (x, y, w, h), group}, ... ]}; refuses unknown kinds and bad rectangles."""
    data = json.loads(Path(path).read_text())
    views = {}
    for view, entry in data.get("views", {}).items():
        regions = []
        for r in entry.get("regions", []):
            if r.get("kind") not in KINDS:
                raise ValueError(f"{view}/{r.get('name')}: unknown kind {r.get('kind')!r} (one of {sorted(KINDS)})")
            regions.append({"name": r["name"], "kind": r["kind"], "rect": parse_rect(r["rect"]), "group": r.get("group", "")})
        views[view] = regions
    return views


def _means(width: int, height: int, rgb: bytes, rect) -> tuple[float, float]:
    """(RGB mean, luma mean) of one rectangle."""
    x0, y0, w, h = rect
    if x0 + w > width or y0 + h > height:
        raise ValueError(f"rectangle {w}x{h}+{x0}+{y0} outside the {width}x{height} frame")
    s = [0, 0, 0]
    for y in range(y0, y0 + h):
        row = rgb[(y * width + x0) * 3:(y * width + x0 + w) * 3]
        s[0] += sum(row[0::3])
        s[1] += sum(row[1::3])
        s[2] += sum(row[2::3])
    n = w * h
    r, g, b = s[0] / n, s[1] / n, s[2] / n
    return (r + g + b) / 3.0, 0.299 * r + 0.587 * g + 0.114 * b


def find_view(set_dir: Path, view: str) -> Path | None:
    """<set>/<entry>/<view>.tga (capture-set layout) or <set>/<view>.tga (a single capture)."""
    direct = set_dir / f"{view}.tga"
    if direct.is_file():
        return direct
    hits = sorted(set_dir.glob(f"*/{view}.tga"))
    return hits[0] if hits else None


def measure_view(path: Path, regions: list) -> dict:
    width, height, rgb = read_tga(path)
    frame = sum(rgb) / len(rgb)
    means, lumas = {}, {}
    for r in regions:
        means[r["name"]], lumas[r["name"]] = _means(width, height, rgb, r["rect"])
    ratios = {}
    groups = sorted({r["group"] for r in regions})
    for group in groups:
        members = [r for r in regions if r["group"] == group]
        for num, den, label, contrast in PAIRS:
            a = [r["name"] for r in members if r["kind"] == num]
            b = [r["name"] for r in members if r["kind"] == den]
            if not a or not b:
                continue
            src = lumas if contrast else means
            va = sum(src[n] for n in a) / len(a)
            vb = sum(src[n] for n in b) / len(b)
            name = label + (f" {group}" if group else "")
            if vb <= 0.0:
                ratios[name] = None
            elif contrast:
                ratios[name] = abs(va - vb) / vb
            else:
                ratios[name] = va / vb
    return {"status": "ok", "file": str(path), "frame": frame, "regions": means, "ratios": ratios}


def measure_set(set_dir: Path, regions: dict) -> dict:
    rows = {}
    for view, regs in regions.items():
        path = find_view(Path(set_dir), view)
        if path is None:
            rows[view] = {"status": "missing"}
            continue
        try:
            rows[view] = measure_view(path, regs)
        except (ValueError, OSError) as e:
            rows[view] = {"status": f"error: {e}"}
    return rows


def _div(a, b):
    return None if a is None or b is None or b == 0 else a / b


def compare(off: dict, on: dict) -> dict:
    """on / off per frame mean, region and ratio."""
    out = {}
    for view in off:
        a, b = off[view], on.get(view, {"status": "missing"})
        if a["status"] != "ok" or b["status"] != "ok":
            out[view] = {"status": f"off {a['status']}, on {b['status']}"}
            continue
        out[view] = {
            "status": "ok",
            "frame": _div(b["frame"], a["frame"]),
            "regions": {k: _div(b["regions"].get(k), v) for k, v in a["regions"].items()},
            "ratios": {k: _div(b["ratios"].get(k), v) for k, v in a["ratios"].items()},
        }
    return out


def _fmt(v, digits=1):
    return "-" if v is None else f"{v:.{digits}f}"


def print_set(label: str, rows: dict) -> None:
    print(f"== {label}")
    for view, row in rows.items():
        if row["status"] != "ok":
            print(f"{view:28s} {row['status']}")
            continue
        regions = "  ".join(f"{k} {_fmt(v)}" for k, v in row["regions"].items())
        ratios = "  ".join(f"{k} {_fmt(v, 2)}" for k, v in row["ratios"].items())
        print(f"{view:28s} frame {_fmt(row['frame'])}  {regions}" + (f"  |  {ratios}" if ratios else ""))


def print_compare(rows: dict) -> None:
    print("== on/off (second set / first set)")
    for view, row in rows.items():
        if row["status"] != "ok":
            print(f"{view:28s} {row['status']}")
            continue
        regions = "  ".join(f"{k} {_fmt(v, 2)}" for k, v in row["regions"].items())
        ratios = "  ".join(f"{k} {_fmt(v, 2)}" for k, v in row["ratios"].items())
        print(f"{view:28s} frame {_fmt(row['frame'], 2)}  {regions}" + (f"  |  {ratios}" if ratios else ""))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("sets", nargs="+", type=Path, help="one capture-set run (off), optionally a second one (on)")
    ap.add_argument("--regions", type=Path, default=HERE / "relit_regions.json")
    ap.add_argument("--json", type=Path, help="also write all numbers to this JSON file")
    args = ap.parse_args()
    if len(args.sets) > 2:
        ap.error("at most two sets (off, on)")
    regions = load_regions(args.regions)
    results = {"sets": {}}
    for s in args.sets:
        rows = measure_set(s, regions)
        results["sets"][str(s)] = rows
        print_set(str(s), rows)
    if len(args.sets) == 2:
        cmp = compare(results["sets"][str(args.sets[0])], results["sets"][str(args.sets[1])])
        results["on/off"] = cmp
        print_compare(cmp)
    if args.json:
        args.json.write_text(json.dumps(results, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
