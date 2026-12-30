"""Generate per-texture height and normal maps for the game's bump maps, parallax and RT surface detail.

No artist data exists for Renegade, so the relief is estimated from the picture, better than the game's run-time bump
(vk_resources.cpp Texture::Get_Normal_Map: luminance as height):
  albedo    : painted colour areas are colour, not shape. The luminance is taken as a log ratio (contrast, not
              brightness: a dark texture gets the same relief as a bright one; the plan's "luminance divided by its large
              blur") and a median of about 17 px (at the 512 px analysis size) is its albedo: it keeps areas and their
              borders as they are and drops what is thinner than about 8 px (grain, mortar, panel lines, rivets). The
              rest is the relief, so a border between two colours is no cliff and a colour area no plateau.
  relief    : a weighted band-pass of that rest at about 1, 4 and 16 px (BANDS). Concrete has its own weights
              (CATEGORY_BANDS): its 4 and 16 px are stains, and the parallax marches the height about 15 times deeper
              (vk_parallax.h), which turned a stained slab into cobbles. Its joints are grooves (below) and
              stay; lines too faint for a joint are stains as well (CATEGORY_GROOVES).
  grooves   : thin dark lines (a morphological black-hat of 5 px) sink further for the categories with joints and panel
              lines (GROOVE_CATEGORIES): dark lines in the paint become grooves, as the 2002 art suggests, not ridges.
  lift      : a faint picture of LIFT_CATEGORIES (snow, ice) has its signal raised to a relief of LIFT_RELIEF, at most
              LIFT_MAX times: snow is painted with hardly any contrast, so its map would be flat although real snow is not.
              A picture with contrast (snowy mountains) stays as it is.
  height    : 0.5 + 0.5 tanh(HEIGHT_GAIN * signal): a picture without relief stays at 0.5 everywhere (no normalisation
              by the range, which would turn noise into relief).
  normal    : Sobel gradients of the height (as the run-time map), slope from the relief depth of the category
              (DEPTH_CM) over the texels of TILE_M metres.
  grain     : categories in NORMAL_BANDS (concrete) add the picture's fine detail to the height the normals are made
              of, not to the written height: seen in the light, but not marched by the parallax.
Every filter wraps around: the textures tile.

Called by make_hd.py: analyse() per texture with the material maps (the same picture and category as hd_materials).

Output (Data/HD/normals/):
  <stem>_nrm.png   RGBA8, RGB = tangent-space normal stored 0..1 (x along +u, y along +v, z out, as the run-time map),
                   A = height (1 = highest); at most NRM_SIZE px, never larger than the source; only textures whose
                   category has a relief depth (DEPTH_CM > 0)
  normals.txt      one tab-separated line per such texture: stem, depth_cm, relief (standard deviation of the height)
"""
import math
import numpy as np
from PIL import Image, ImageFilter

NRM_SIZE = 512               # largest side of a written map
ANALYSIS_SIZE = 512          # the relief is estimated at this size (largest side), so the filter sizes mean the same
TILE_M = 2.0                 # metres one repeat of a world texture covers, about (walls, floors, ground): depth -> slope
HEIGHT_GAIN = 2.0            # signal (log luminance ratio) -> height
ALBEDO_PX = 17               # median window of the albedo (odd)
BANDS = ((1, 0.5), (4, 1.0), (16, 0.6))     # (blur radius px, weight) of the band-pass; each band is blur(prev) - blur(r)
CATEGORY_BANDS = {'concrete': ((1, 0.4), (4, 0.25))}    # instead of BANDS
NORMAL_BANDS = {'concrete': ((1, 1.1), (4, 0.55))}   # more of these in the normals only: slopes about the luminance bump's
GROOVE_PX = 5                # black-hat window (odd): dark lines up to about 4 px wide
GROOVE_WEIGHT = 0.6
# Concrete: its own window (joints up to about 8 px, which its bands no longer carry); a line fainter than the second value
# (log contrast) is a stain, from the third on a joint in full.
CATEGORY_GROOVES = {'concrete': (9, 0.15, 0.45)}
GROOVE_CATEGORIES = ('rock', 'concrete', 'floor', 'polished', 'metal', 'paintmetal', 'rust', 'roof', 'unknown')
LIFT_CATEGORIES = ('snow', 'ice')
LIFT_RELIEF = 0.08           # relief (standard deviation of the height) a faint picture is raised to
LIFT_MAX = 5.0               # at most this much: the 8-bit steps of an almost even picture are no relief
GRAIN_MAX = 0.15             # soft limit of what NORMAL_BANDS add (log contrast): lines are relief already
LOG_EPS = 0.05               # log(lum + eps): dark noise does not explode

# Relief depth in cm per hd_materials category (0 = flat: no map, no parallax). Starting values of the plan
# (docs/plans/2026-12-29-surface-detail.md Task 2), kept by the tuning against the close-ups: the parallax marches them
# times PARALLAX_RELIEF_GAIN (vk_parallax.h), so a deeper class also shifts more; the bands and LIFT_RELIEF tune the relief
# without that.
DEPTH_CM = {
    'rock': 3.0, 'dirt': 1.2, 'sand': 0.6, 'snow': 0.8, 'ice': 0.3, 'concrete': 0.8, 'floor': 0.5, 'polished': 0.15,
    'roof': 1.2, 'wood': 0.6, 'metal': 0.4, 'paintmetal': 0.4, 'rust': 0.6, 'trim': 0.2, 'plastic': 0.2, 'rubber': 0.2,
    'fabric': 0.4,
    'grass': 0.0,            # grass draws are the grass system's
    'painted': 0.0, 'character': 0.0, 'skin': 0.0, 'glass': 0.0, 'screen': 0.0, 'effect': 0.0, 'water': 0.0,
    'unknown': 0.4,
}


def box_blur(a, r):
    """Box blur with wrap-around, radius r, via an integral image (as hd_materials.box_blur)."""
    if r < 1:
        return a.copy()
    p = np.pad(a, r + 1, mode='wrap').astype(np.float64)
    c = p.cumsum(0).cumsum(1)
    k = 2 * r + 1
    h, w = a.shape
    s = (c[k:k + h, k:k + w] - c[0:h, k:k + w] - c[k:k + h, 0:w] + c[0:h, 0:w])
    return (s / (k * k)).astype(np.float32)


def blur(a, r):
    for _ in range(3):      # three box passes ~ gaussian
        a = box_blur(a, r)
    return a


def rank(a, flt, size):
    """A PIL rank filter (median, min, max) of a float array, wrapping around."""
    p = size // 2
    h, w = a.shape
    padded = np.pad(a, p, mode='wrap')
    out = np.asarray(Image.fromarray(np.ascontiguousarray(padded, np.float32), 'F').filter(flt(size)))
    return out[p:p + h, p:p + w].astype(np.float32)


def log_detail(rgb):
    """(log luminance, the same without its albedo) of an RGB picture (HxWx3, 0..1) at the analysis size."""
    lum = np.asarray(rgb, np.float32)[..., :3] @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    lg = np.log(lum + LOG_EPS).astype(np.float32)
    return lg, lg - rank(lg, ImageFilter.MedianFilter, ALBEDO_PX)


def band_pass(rest, bands):
    """Weighted sum of the bands ((blur radius px, weight), ...) of a picture."""
    signal = np.zeros_like(rest)
    prev = rest
    for r, wgt in bands:
        nxt = blur(rest, r)
        signal += wgt * (prev - nxt)
        prev = nxt
    return signal


def fine_grain(rgb, category):
    """What the normals of a category in NORMAL_BANDS add to the height (float32, around 0), or None."""
    bands = NORMAL_BANDS.get(category)
    if not bands:
        return None
    return (GRAIN_MAX * np.tanh(band_pass(log_detail(rgb)[1], bands) / GRAIN_MAX)).astype(np.float32)


def height_field(rgb, category):
    """Height 0..1 (float32, 1 = highest) of an RGB picture (HxWx3, 0..1) at the analysis size."""
    lg, rest = log_detail(rgb)
    signal = band_pass(rest, CATEGORY_BANDS.get(category, BANDS))
    if category in GROOVE_CATEGORIES:
        size, low, high = CATEGORY_GROOVES.get(category, (GROOVE_PX, 0.0, 0.0))
        lines = rank(rank(lg, ImageFilter.MaxFilter, size), ImageFilter.MinFilter, size) - lg
        if high > low:
            t = np.clip((lines - low) / (high - low), 0.0, 1.0)
            lines = lines * t * t * (3.0 - 2.0 * t)
        signal -= GROOVE_WEIGHT * lines
    if category in LIFT_CATEGORIES:
        # (a faint signal's height is 0.5 + 0.5 * HEIGHT_GAIN * signal)
        relief = 0.5 * HEIGHT_GAIN * float(signal.std())
        signal *= min(max(LIFT_RELIEF / max(relief, 1e-6), 1.0), LIFT_MAX)
    return (0.5 + 0.5 * np.tanh(HEIGHT_GAIN * signal)).astype(np.float32)


def normal_map(h, depth_texels):
    """Unit normals (HxWx3 float32, -1..1; store * 0.5 + 0.5) of a height field 0..1 whose full range is depth_texels
    texels deep. Sobel with wrap-around, n = normalize(-dh/du * depth, -dh/dv * depth, 1): vk_resources.cpp
    Texture::Get_Normal_Map's convention (x along +u = columns, y along +v = rows)."""
    def at(ox, oy):
        return np.roll(h, (-oy, -ox), (0, 1))
    gx = ((at(1, -1) + 2 * at(1, 0) + at(1, 1)) - (at(-1, -1) + 2 * at(-1, 0) + at(-1, 1))) / 8.0
    gy = ((at(-1, 1) + 2 * at(0, 1) + at(1, 1)) - (at(-1, -1) + 2 * at(0, -1) + at(1, -1))) / 8.0
    n = np.stack([-gx * depth_texels, -gy * depth_texels, np.ones_like(h)], -1)
    return (n / np.linalg.norm(n, axis=-1, keepdims=True)).astype(np.float32)


def resize_wrap(im, size, resample):
    """Resize a tiling picture: the filter sees the opposite edge, not a clamped one."""
    w, h = im.size
    p = max(4, math.ceil(3 * max(w / size[0], h / size[1])) + 2)
    a = np.asarray(im)
    pad = ((p, p), (p, p)) + ((0, 0),) * (a.ndim - 2)
    big = Image.fromarray(np.pad(a, pad, mode='wrap'), im.mode)
    return big.resize(size, resample, box=(p, p, p + w, p + h))


def analysis_picture(im):
    """RGB (HxWx3 float32, 0..1) of a texture (PIL picture) at the analysis size (ANALYSIS_SIZE on its largest side, so
    the filter sizes mean the same for an original and an HD picture)."""
    im = im.convert('RGB')
    w, h = im.size
    s = ANALYSIS_SIZE / max(w, h)
    aw, ah = max(4, round(w * s)), max(4, round(h * s))
    if (aw, ah) != (w, h):
        im = resize_wrap(im, (aw, ah), Image.LANCZOS if s < 1 else Image.BICUBIC)
    return np.asarray(im).astype(np.float32) / 255.0


def picture_height(im, category):
    """Height field 0..1 (float32) of a texture (PIL picture) at the analysis size. hd_materials takes it for the
    roughness."""
    return height_field(analysis_picture(im), category)


def analyse(im, stem, category, hf=None):
    """(RGBA uint8 HxWx4 map or None, stats {depth_cm, relief}) of a texture (PIL picture) of an hd_materials category.
    None when the category is flat (DEPTH_CM 0): no map is written for it. hf: its picture_height, if already made."""
    depth = float(DEPTH_CM.get(category, 0.0))
    if depth <= 0.0:
        return None, {'depth_cm': 0.0, 'relief': 0.0}
    w, h = im.size
    hf = picture_height(im, category) if hf is None else hf
    grain = fine_grain(analysis_picture(im), category) if NORMAL_BANDS.get(category) else None
    relief = hf if grain is None else hf + grain        # what the normals show; the written height stays hf
    ah, aw = hf.shape
    o = min(1.0, NRM_SIZE / max(w, h))
    ow, oh = max(1, round(w * o)), max(1, round(h * o))
    if (ow, oh) != (aw, ah):
        def fit(a):
            return np.asarray(Image.fromarray(a, 'F').resize((ow, oh), Image.BOX), np.float32)
        relief = fit(relief)
        hf = fit(hf) if grain is not None else relief
    # relief depth in texels of the written map: TILE_M metres across its largest side
    n = normal_map(relief, depth * 0.01 * max(ow, oh) / TILE_M)
    rgba = np.concatenate([n * 0.5 + 0.5, hf[..., None]], -1)
    out = np.clip(rgba * 255 + 0.5, 0, 255).astype(np.uint8)
    return out, {'depth_cm': depth, 'relief': float(hf.std())}
