"""Generates the close-range detail tiles for the Vulkan renderer, procedurally, on the player's PC.

usage: python -I build_detail.py --out "<game>/Data/HD/detail" [--size 256]

Writes seven seamless (tileable) RGB pictures, <out>/<name>.png, in the order of vk_detail.h Detail_Tile_Name:
  gravel    pebbles and dirt (dirt, mud, grass ground, tiberium fields)
  rock      ridged, cracked rock
  sand      fine grain and faint, bent wind ripples
  snow      soft drifts, sparse sparkle, a slight blue
  ice       smooth with thin cracks, blue
  concrete  speckle, pores and blotches (concrete and asphalt)
  polished  faint clouding, thin soft veins and a fine speckle, no pores (polished floors: tiles, marble, terrazzo)
No game data and no downloaded art: noise only, from a fixed seed, so every PC gets the same pictures. The renderer
multiplies the ground by 2 x tile under 15 m (ffp.frag), so each tile averages 0.5 (the picture keeps its brightness) and
carries the detail as contrast around it.

Called by make_hd.py (build() when is_current() is false), with the HD textures and in the quick repair.
"""
import argparse, os, sys
import numpy as np
from PIL import Image, PngImagePlugin

VERSION = 3                 # raise when the pictures change (make_hd.py writes them again)
SIZE = 256
SEED = 0x5EED_DE7A
TILES = ("gravel", "rock", "sand", "snow", "ice", "concrete", "polished")
TEXT_KEY = "build_detail"


# ---------------------------------------------------------------- periodic noise (wraps at the tile edge)

def value_noise(size, period, rng):
    """Smooth value noise on a period x period lattice that wraps, sampled at size x size: seamless."""
    period = max(1, min(int(period), size))
    lattice = rng.random((period, period))
    u = np.arange(size) * period / size
    i0 = np.floor(u).astype(int) % period
    i1 = (i0 + 1) % period
    f = u - np.floor(u)
    f = f * f * (3.0 - 2.0 * f)
    a = lattice[np.ix_(i0, i0)]
    b = lattice[np.ix_(i0, i1)]
    c = lattice[np.ix_(i1, i0)]
    d = lattice[np.ix_(i1, i1)]
    fx, fy = f[None, :], f[:, None]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def fbm(size, period, octaves, rng, gain=0.5, ridged=False):
    total = np.zeros((size, size))
    amp, norm = 1.0, 0.0
    for k in range(octaves):
        n = value_noise(size, period * 2 ** k, rng)
        if ridged:
            n = 1.0 - np.abs(2.0 * n - 1.0)
        total += n * amp
        norm += amp
        amp *= gain
    return total / norm


def worley(size, cells, rng, warp=0.0):
    """Distances to the nearest and second nearest feature point (one per cell, cells x cells, wrapping), in cell units.
    warp > 0 bends the cell borders by periodic noise (that many cells at most): cracks wander instead of running straight."""
    points = rng.random((cells, cells, 2))
    u = np.arange(size) * cells / size
    gx, gy = np.meshgrid(u, u)
    if warp > 0.0:
        gx = gx + (fbm(size, 4, 3, rng) - 0.5) * 2.0 * warp
        gy = gy + (fbm(size, 4, 3, rng) - 0.5) * 2.0 * warp
    cx, cy = np.floor(gx).astype(int), np.floor(gy).astype(int)
    f1 = np.full((size, size), 9.0)
    f2 = np.full((size, size), 9.0)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            nx, ny = cx + dx, cy + dy
            p = points[ny % cells, nx % cells]
            d = np.hypot(nx + p[..., 0] - gx, ny + p[..., 1] - gy)
            f2 = np.where(d < f1, f1, np.minimum(f2, d))
            f1 = np.minimum(f1, d)
    return f1, f2


def sparse(size, rng, chance):
    return rng.random((size, size)) < chance


def normalise(x, std):
    """Mean 0.5, the given standard deviation, within 0.03 .. 0.97."""
    x = (x - x.mean()) / max(float(x.std()), 1e-6) * std + 0.5
    x = np.clip(x, 0.03, 0.97)
    return np.clip(x - x.mean() + 0.5, 0.0, 1.0)


# ---------------------------------------------------------------- the tiles (luminance around 0.5, a tint around 1)

def gravel(size, rng):
    f1, f2 = worley(size, 14, rng)
    stones = np.clip(1.0 - f1 * 1.6, 0.0, 1.0) ** 0.7               # domes
    gaps = np.clip((f2 - f1) * 6.0, 0.0, 1.0)                        # dark seams between pebbles
    stone_tone = value_noise(size, 14, rng)                          # each pebble a little lighter or darker
    small = fbm(size, 48, 3, rng)
    lum = 0.45 * stones * gaps + 0.25 * stone_tone * gaps + 0.30 * small
    return normalise(lum, 0.15), (1.03, 1.0, 0.96)


def rock(size, rng):
    ridges = fbm(size, 4, 5, rng, gain=0.55, ridged=True)
    f1, f2 = worley(size, 5, rng, warp=0.6)
    cracks = np.clip((f2 - f1) * 14.0, 0.0, 1.0) ** 0.5
    grain = fbm(size, 64, 2, rng)
    lum = 0.65 * ridges * (0.75 + 0.25 * cracks) + 0.35 * grain * (0.6 + 0.4 * cracks)
    return normalise(lum, 0.15), (1.0, 1.0, 0.99)


def sand(size, rng):
    """Fine grain with faint, bent wind ripples. No feature at the scale of the whole tile and no straight waves: the tile
    repeats every 2 m on the ground, and straight parallel ripples (version 1) read as a regular grid on the beach."""
    warp = fbm(size, 3, 4, rng)
    warp2 = fbm(size, 8, 3, rng)
    x = np.arange(size)[None, :] / size
    y = np.arange(size)[:, None] / size
    # whole waves across the tile (seamless), crests bent by two periodic noises of a few waves' worth
    ripples = np.sin(2 * np.pi * (14 * x + 4 * y + 2.5 * (warp - 0.5) + 2.0 * (warp2 - 0.5)))
    ripples = np.sign(ripples) * np.abs(ripples) ** 0.7
    strength = 0.5 + 0.5 * fbm(size, 8, 3, rng)                     # ripples fade in and out, in small patches
    grain = fbm(size, 64, 3, rng, gain=0.6)
    speck = value_noise(size, size // 2, rng)
    lum = 0.20 * ripples * strength + 0.90 * (grain - 0.5) + 0.70 * (speck - 0.5)
    return normalise(lum, 0.10), (1.03, 1.0, 0.95)


def snow(size, rng):
    drifts = fbm(size, 4, 4, rng)
    crust = value_noise(size, size // 4, rng)
    lum = normalise(0.8 * drifts + 0.2 * crust, 0.06)
    sparkle = sparse(size, rng, 0.004)                               # single crystals catching the light
    lum = np.where(sparkle, 0.95, lum)
    return lum, (0.97, 0.99, 1.05)


def ice(size, rng):
    body = fbm(size, 3, 4, rng)
    f1, f2 = worley(size, 4, rng, warp=0.5)
    cracks = 1.0 - np.clip((f2 - f1) * 30.0, 0.0, 1.0)               # thin lines
    lum = normalise(0.85 * body + 0.6 * cracks, 0.08)
    return lum, (0.94, 1.0, 1.07)


def concrete(size, rng):
    blotches = fbm(size, 4, 3, rng)
    speckle = value_noise(size, size // 2, rng)
    pores = sparse(size, rng, 0.012)
    lum = 0.45 * blotches + 0.55 * speckle
    lum = np.where(pores, lum - 0.6, lum)
    return normalise(lum, 0.09), (1.0, 1.0, 1.0)


def polished(size, rng):
    """Polished floors (tiles, marble, terrazzo): concrete grain and pores look wrong on them. Faint clouding as in polished
    stone, thin soft veins that wander (ridged noise, bent) and a fine speckle like terrazzo chips, at half the concrete's
    contrast: the floor's own picture stays in front."""
    clouds = fbm(size, 3, 4, rng)
    bend = fbm(size, 4, 3, rng)
    veins = fbm(size, 5, 3, rng, ridged=True)
    veins = np.clip((veins + 0.25 * (bend - 0.5) - 0.82) * 6.0, 0.0, 1.0)  # only the ridge tops: thin lines
    speck = value_noise(size, size // 2, rng)
    lum = 0.55 * clouds - 0.30 * veins + 0.30 * speck
    return normalise(lum, 0.045), (1.0, 1.0, 1.0)


MAKERS = {"gravel": gravel, "rock": rock, "sand": sand, "snow": snow, "ice": ice, "concrete": concrete, "polished": polished}


def make(name, size):
    """RGB uint8 array of one tile; the same on every PC (own seed per tile)."""
    rng = np.random.default_rng([SEED, TILES.index(name), size])
    lum, tint = MAKERS[name](size, rng)
    tint = np.array(tint) / np.mean(tint)                            # keeps the average brightness
    rgb = np.clip(lum[..., None] * tint[None, None, :], 0.0, 1.0)
    return np.round(rgb * 255.0).astype(np.uint8)


def stamp(size):
    return f"{VERSION} {size}"


def is_current(out_dir, size=SIZE):
    """True when all seven tiles exist and were made by this version at this size."""
    for name in TILES:
        try:
            with Image.open(os.path.join(out_dir, name + ".png")) as im:
                if im.text.get(TEXT_KEY) != stamp(size) or im.size != (size, size):
                    return False
        except (OSError, ValueError):
            return False
    return True


def build(out_dir, size=SIZE):
    """Writes the seven tiles (each replaced in one step); returns their paths."""
    os.makedirs(out_dir, exist_ok=True)
    info = PngImagePlugin.PngInfo()
    info.add_text(TEXT_KEY, stamp(size))
    written = []
    for name in TILES:
        path = os.path.join(out_dir, name + ".png")
        tmp = path + ".tmp"
        Image.fromarray(make(name, size), "RGB").save(tmp, format="PNG", pnginfo=info, optimize=True)
        os.replace(tmp, path)
        written.append(path)
    return written


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--size", type=int, default=SIZE)
    a = ap.parse_args()
    for p in build(a.out, a.size):
        print(p)
    return 0


if __name__ == "__main__":
    sys.exit(main())
