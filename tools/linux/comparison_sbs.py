"""Before/after image pairs from two rrtest capture-set runs, for docs/COMPARISON.md and docs/comparison.html.

Usage: python -I tools/linux/comparison_sbs.py <before_run_dir> <after_run_dir> <out_dir> <key/view[=name]> [...]
Example: python -I tools/linux/comparison_sbs.py build/rrtest/showcase_orig build/rrtest/showcase_new docs/images/comparison field/field_obelisk effects/seq_005=effects_explosion

Needs Pillow. Writes <out_dir>/<name>_before.jpg and <name>_after.jpg (name defaults to the view), scaled to 1720 px wide.
"""
import os
import sys

from PIL import Image

WIDTH = 1720


def main():
    before, after, out = sys.argv[1], sys.argv[2], sys.argv[3]
    os.makedirs(out, exist_ok=True)
    for arg in sys.argv[4:]:
        kv, _, name = arg.partition("=")
        key, view = kv.split("/")
        name = name or view
        for run, suffix in ((before, "before"), (after, "after")):
            img = Image.open(f"{run}/{key}/{view}.tga").convert("RGB")
            img = img.resize((WIDTH, round(img.height * WIDTH / img.width)), Image.LANCZOS)
            path = f"{out}/{name}_{suffix}.jpg"
            img.save(path, quality=82, optimize=True, progressive=True)
            print(path, os.path.getsize(path) // 1024, "KB")


if __name__ == "__main__":
    main()
