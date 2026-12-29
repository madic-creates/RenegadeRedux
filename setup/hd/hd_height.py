"""Generate per-texture height and normal maps for the game's bump maps, parallax and RT surface detail.

No artist data exists for Renegade, so the relief is estimated from the picture, better than the game's run-time bump
(vk_resources.cpp Texture::Get_Normal_Map: luminance as height):
  albedo    : painted colour areas are colour, not shape. The luminance is taken as a log ratio (contrast, not
              brightness: a dark texture gets the same relief as a bright one; the plan's "luminance divided by its large
              blur") and a median of about 17 px (at the 512 px analysis size) is its albedo: it keeps areas and their
              borders as they are and drops what is thinner than about 8 px (grain, mortar, panel lines, rivets). The
              rest is the relief, so a border between two colours is no cliff and a colour area no plateau.
  relief    : a weighted band-pass of that rest at about 1, 4 and 16 px.
  grooves   : thin dark lines (a morphological black-hat of 5 px) sink further for the categories with joints and panel
              lines (GROOVE_CATEGORIES): dark lines in the paint become grooves, as the 2002 art suggests, not ridges.
  height    : 0.5 + 0.5 tanh(HEIGHT_GAIN * signal): a picture without relief stays at 0.5 everywhere (no normalisation
              by the range, which would turn noise into relief).
  normal    : Sobel gradients of the height (as the run-time map), slope from the relief depth of the category
              (DEPTH_CM) over the texels of TILE_M metres.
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
GROOVE_PX = 5                # black-hat window (odd): dark lines up to about 4 px wide
GROOVE_WEIGHT = 0.6
GROOVE_CATEGORIES = ('rock', 'concrete', 'floor', 'polished', 'metal', 'paintmetal', 'rust', 'roof', 'unknown')
LOG_EPS = 0.05               # log(lum + eps): dark noise does not explode

# Relief depth in cm per hd_materials category (0 = flat: no map, no parallax). Starting values of the plan
# (docs/plans/2026-12-29-surface-detail.md Task 2), tuned against the close-ups in its Tasks 3 and 4.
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


def height_field(rgb, category):
    """Height 0..1 (float32, 1 = highest) of an RGB picture (HxWx3, 0..1) at the analysis size."""
    lum = np.asarray(rgb, np.float32)[..., :3] @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    lg = np.log(lum + LOG_EPS).astype(np.float32)
    rest = lg - rank(lg, ImageFilter.MedianFilter, ALBEDO_PX)
    signal = np.zeros_like(rest)
    prev = rest
    for r, wgt in BANDS:
        nxt = blur(rest, r)
        signal += wgt * (prev - nxt)
        prev = nxt
    if category in GROOVE_CATEGORIES:
        closing = rank(rank(lg, ImageFilter.MaxFilter, GROOVE_PX), ImageFilter.MinFilter, GROOVE_PX)
        signal -= GROOVE_WEIGHT * (closing - lg)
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


def picture_height(im, category):
    """Height field 0..1 (float32) of a texture (PIL picture) at the analysis size (ANALYSIS_SIZE on its largest side,
    so the filter sizes mean the same for an original and an HD picture). hd_materials takes it for the roughness."""
    im = im.convert('RGB')
    w, h = im.size
    s = ANALYSIS_SIZE / max(w, h)
    aw, ah = max(4, round(w * s)), max(4, round(h * s))
    if (aw, ah) != (w, h):
        im = resize_wrap(im, (aw, ah), Image.LANCZOS if s < 1 else Image.BICUBIC)
    return height_field(np.asarray(im).astype(np.float32) / 255.0, category)


def analyse(im, stem, category, hf=None):
    """(RGBA uint8 HxWx4 map or None, stats {depth_cm, relief}) of a texture (PIL picture) of an hd_materials category.
    None when the category is flat (DEPTH_CM 0): no map is written for it. hf: its picture_height, if already made."""
    depth = float(DEPTH_CM.get(category, 0.0))
    if depth <= 0.0:
        return None, {'depth_cm': 0.0, 'relief': 0.0}
    w, h = im.size
    hf = picture_height(im, category) if hf is None else hf
    ah, aw = hf.shape
    o = min(1.0, NRM_SIZE / max(w, h))
    ow, oh = max(1, round(w * o)), max(1, round(h * o))
    if (ow, oh) != (aw, ah):
        hf = np.asarray(Image.fromarray(hf, 'F').resize((ow, oh), Image.BOX), np.float32)
    # relief depth in texels of the written map: TILE_M metres across its largest side
    n = normal_map(hf, depth * 0.01 * max(ow, oh) / TILE_M)
    rgba = np.concatenate([n * 0.5 + 0.5, hf[..., None]], -1)
    out = np.clip(rgba * 255 + 0.5, 0, 255).astype(np.uint8)
    return out, {'depth_cm': depth, 'relief': float(hf.std())}
