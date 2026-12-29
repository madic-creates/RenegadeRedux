"""Generate per-texture material maps (roughness / metalness / AO) for the Vulkan ray tracer.

No artist data exists for Renegade, so the maps are estimated:
  roughness : name category gives a range [smooth, rough]; within it, each pixel is placed by how
              much local high-frequency detail and luminance variance it has (busy = rough).
              Unknown names stay rough (about 0.9), so nothing turns into a mirror.
  metalness : name category gives a base; pixels that are unsaturated, bright and smooth keep it,
              saturated / dark / busy pixels (paint, rust, grime) lose it. Unknown names can reach
              at most UNKNOWN_METAL_MAX, and only on clearly metal-looking pixels.
  ao        : cavity from a height field derived from luminance (the same idea as the engine's
              generated bump maps): pixels darker than their surroundings are treated as recessed.
  category  : by the name (RULES, OVERRIDES); unknown names, and names whose words match several surface categories,
              take the category of the other textures on the same W3D meshes where most of them agree
              (neighbour_hints; make_hd.py reads the meshes of the game's archives once, material_hints).
  skin      : faces, hands and other bare skin of character pictures (SKIN_CATEGORIES), for the game's skin shading
              (SkinShading, subsurface scattering): skin-coloured pixels (red the largest, then green, then blue; a hue
              of about 2 to 38 degrees, saturation 0.15 to 0.72, not dark), kept only inside coherent areas of them, so
              brown camouflage specks, leather and single texels of hair drop out. 0 for every other picture.
  glass     : every texel of a glass picture (by name), and the windows painted into vehicle atlases (GLASS_REGIONS: listed
              boxes, inside them the dark or blue-tinted texels, not the paint of the frame): roughness GLASS_ROUGHNESS, no
              metal. The game reflects the sky in it (Materials, ffp.frag glass).

Called by make_hd.py: analyse() + write_png() per texture (the HD replacement at full resolution, or the
original texture), materials.txt / materials.json written by make_hd.py.

Output (Data/HD/materials/):
  <stem>_mat.png   RGBA8, R = roughness, G = metalness, B = AO, A = skin on character and skin pictures, glass on all
                   others (0 none; until HD version 11 A was 255 everywhere: the game reads A as skin only from maps
                   whose materials.txt line has a skin share, as glass only from those with a glass share); at most
                   MAX_SIZE px
  materials.txt    one tab-separated line per texture: stem, roughness, metalness, ao, category, skin, glass (HD version
                   22), the averages over its opaque pixels (what the engine's per-instance RT material uses)
  materials.json   the same plus source, size and pixel statistics

"""
import argparse, importlib.util, json, os, struct, sys
import numpy as np
from PIL import Image

try:
    import hd_height
except ImportError:         # loaded by file path (the tests): its neighbour by file path too
    _spec = importlib.util.spec_from_file_location('hd_height', os.path.join(os.path.dirname(__file__), 'hd_height.py'))
    hd_height = importlib.util.module_from_spec(_spec)
    _spec.loader.exec_module(hd_height)

MAX_SIZE = 256
ANALYSIS_SIZE = 512          # textures are analysed at most this large (detail scale stays comparable)
UNKNOWN_METAL_MAX = 0.25
# Pictures that can show bare skin (the name rules' categories): characters (bodies, heads, first person hands) and the
# 'skin' names (faces, heads, hands). Only these get the skin channel; sand, wood or rust of skin colour stay 0.
SKIN_CATEGORIES = ('character', 'skin')

UI_PREFIXES = ('hud_', 'hd_', 'if_', 'pog_', 'loadscreen', 'map_', 'mapicons', 'cursor', 'mul_',
               'i_', 'font', 'button', 'dialog', 'x00_', 'ren_', 'mp_', 'o_emoticons', 'gdilogo',
               'nodlogo', 'nod_logolock', 'credits', 'menu', 'scr_', 'title')

# Name rules: (category, words, roughness range (smooth end, rough end), metal base, metal mode). First match wins, so
# the specific rules come first (effects, characters, screens, wheels and treads, then vehicles; rough "damage" words
# before shiny ones: metal_nod_symbol_rust is rust, not metal; foliage before snow: pine_snow is a tree).
# A word matches anywhere in the stem; "^w" only at its start; "<w" only at a word start (start of the stem or after a
# character that is not a letter: '<log' is a log, not the 'log' of 'gdilogo').
# Metal modes: 'metal' bare metal, paint and rust on it lose most of the metal; 'painted' vehicles and weapons, metal only
# on unpainted (grey, smooth) texels and none on paint; 'tinted' brass and gold trim, metal also on coloured texels.
# The ground words follow vk_detail.h Detail_Surface_For_Name (tests/linux/test_hd_materials.py keeps them in step).
RULES = [
    ('character', ('^c_', '^f_hm_'), (0.55, 0.90), 0.0, None),
    ('fabric',    ('sandbag', 'chair'), (0.85, 1.00), 0.0, None),
    ('effect',    ('smoke', 'smk', 'expl', 'flare', '<flar', 'muzz', 'mzle', 'spark', 'sprk', 'beam', 'glow', 'fire',
                   'flame', 'flash', 'tracer', 'bullet', 'blood', 'shockw', 'halo', 'lightning', 'gradient', 'gradent',
                   '<grad', 'shine', 'reflect', 'reflec', 'bubble', 'part', 'mist', 'cloud', 'dazzle', 'transition',
                   'effect', 'emisv', 'runlight', 'runninglight', 'laser', '<ion_', 'nuke', 'gas', 'volume', 'blob',
                   'glob', 'lava', '<lav', 'blur', 'exst', '<sun', 'moon', 'wake', 'weather', 'projector', 'e_master',
                   '_fx', 'scan', 'chameleon', 'stealth_effect', 'spawntransition', 'deathtransition', 'crack', 'scortch',
                   'scorch'),
     (0.90, 1.00), 0.0, None),
    ('skin',      ('skin', 'face', 'head', 'hand', 'arm_', 'teeth', 'eye', 'hair'), (0.50, 0.75), 0.0, None),
    ('character', ('civ', 'pilot', 'havoc', 'body', 'bod', 'wrist', 'mendoza', 'mend_', 'sakura',
                   'rshaw', 'raveshaw', 'mobius', 'statue', 'skull'),
     (0.55, 0.90), 0.0, None),
    ('screen',    ('scrn', 'screen', 'monitor', 'holo', 'disp', 'cptr', 'terminal', 'blips', 'numbers', 'static',
                   'mainframe', '^mct_', '^com-', 'mviescrn', 'nodscr'), (0.10, 0.35), 0.0, None),
    ('rust',      ('rust', 'dmg', 'damage', 'burn', 'rubble', 'debris'), (0.80, 1.00), 0.15, 'metal'),
    # (bgy_trd, apc_trd, auto_trd: the buggy, APC and car tyre treads, OVERRIDES to rubber that pick this rule)
    ('rubber',    ('whl', 'wheel', 'tire', 'tyre', 'rubber', 'bgy_trd', 'apc_trd', 'auto_trd'), (0.80, 0.95), 0.0, None),
    ('metal',     ('tread', '<trd', '_trd', 'treadz'), (0.50, 0.80), 0.7, 'metal'),
    ('glass',     ('glass', 'glas', 'glss', '<gls', 'windw', 'window', 'windo'), (0.05, 0.20), 0.0, None),
    ('painted',   ('^v_', '^vdx_', '^18v_', '^18_v_', '^w_', '^f_gm_', '^f_cm_', 'humvee', 'orca', 'apache', 'c130',
                   'commanche', 'copter', 'a-10', 'hcraft', 'harv', 'hrvstr', 'buggy', 'mammth', 'medtnk', 'medt_',
                   'gboat', 'trnspt', 'transport', 'trike', '<sam', 'cargo', 'container', 'turret', '<tur_', 'scorp',
                   'tailgun', 'a10bmb'),
     (0.45, 0.75), 0.9, 'painted'),
    ('grass',     ('bush', 'tree', 'leaf', 'leav', 'foliage', 'plant', 'palm', 'fern', 'moss', 'pine', 'juniper',
                   'cactus', 'shrub', 'ivy', 'foxtail'), (0.85, 0.98), 0.0, None),
    ('snow',      ('snow', 'snw', 'snowmts'), (0.55, 0.88), 0.0, None),
    ('ice',       ('<ice',), (0.08, 0.30), 0.0, None),
    ('sand',      ('sand', 'snd', 'beach', 'bch'), (0.85, 1.00), 0.0, None),
    ('concrete',  ('cemnt', 'cement', 'cmnt', 'conc', 'asphalt', 'tarma', 'road', 'sidewalk', 'pave', 'plaster', 'stuc',
                   'wall', 'runway', 'helipad'), (0.75, 0.95), 0.0, None),
    ('dirt',      ('tibgrnd', 'mud', 'drt', 'dirt', 'gravel', 'grvl', 'scree', 'grnd', 'ground', 'earth', 'dust'),
     (0.88, 1.00), 0.0, None),
    ('rock',      ('rock', 'rck', 'cliff', 'mtn', 'mnt', 'mountn', 'mount', 'cave', 'cbble', 'boulder', 'stone', 'brick',
                   'brk', 'limestn', 'stn'), (0.70, 0.95), 0.0, None),
    ('grass',     ('grass', 'gras', 'grs'), (0.85, 0.98), 0.0, None),
    ('roof',      ('shingle', 'shng', 'roof'), (0.80, 0.97), 0.0, None),
    ('fabric',    ('cloth', 'fabric', 'carpet', 'rug', 'flag', 'tent', 'canvas', 'uniform', 'bed', 'couch', 'chair',
                   'book', 'banner', 'bann', 'poster', 'paint', 'mural', 'bags', 'parachute', 'rope'), (0.85, 1.00), 0.0, None),
    ('wood',      ('wood', 'plank', 'plnk', 'crate', 'barrel_w', '<log', 'bark', 'board', 'fence', 'wd', 'oak', 'trunk'),
     (0.65, 0.92), 0.0, None),
    ('water',     ('water', 'wtr', 'watr', 'ocean', 'sea_', 'river', 'lake', 'pool', 'creek'), (0.05, 0.15), 0.0, None),
    ('trim',      ('trim', 'brass', 'gold', 'bronze', 'copper'), (0.25, 0.55), 0.95, 'tinted'),
    ('metal',     ('metal', 'metl', 'mtl', 'steel', 'chrome', 'alum', 'iron', 'pipe', 'plate', 'tank', 'girder', 'grate',
                   'grill', 'rail', 'duct', 'hull', 'deck', 'vent', 'fan', 'grid', 'locker', 'lck', 'elev', 'crane',
                   'ladder', 'barel', 'barrel', 'drum', 'gun', 'cannon', 'cann', 'missile', 'missle', 'rocket', 'shell',
                   'bulet', 'bolt', 'chain', 'razorw', 'cable', 'door', 'lathe', 'oven', 'stove', 'fridge', 'micro',
                   'brushed', 'blade'), (0.25, 0.55), 0.85, 'metal'),
    # painted metal of buildings (wall and roof panels, corrugated sheet; mostly by OVERRIDES): a soft sheen, metal only on
    # bare grey parts, none on the paint (the colours that cover the picture, grey included)
    ('paintmetal', ('corrug',), (0.40, 0.70), 0.6, 'painted'),
    ('polished',  ('tile', 'tle', 'marble', 'marbl', 'polish', 'ceramic', 'porcelain', 'sink', 'toilet', 'terraflr', 'redflr',
                   'alienflr'), (0.35, 0.65), 0.0, None),
    # other floors: worn concrete, linoleum, plates and tiles alike; where they fall in the range goes by their grain
    ('floor',     ('flr', 'flor', 'floor'), (0.40, 0.88), 0.0, None),
    ('plastic',   ('plastic', 'console', 'panel', 'computer', 'comp_', 'cntrl', '^p_'), (0.45, 0.80), 0.0, None),
]
UNKNOWN = ('unknown', (0.80, 0.97), 0.0)
# painted stems that are weapons (first person and third person models), not vehicles
WEAPON_PREFIXES = ('w_', 'f_gm_', 'f_cm_')
WEAPON_ROUGHNESS = (0.35, 0.62)
# Rubber parts of vehicle atlases the pixels cannot tell from bare metal (lower case stem -> regions in texture
# coordinates 0..1, top left origin: ('box', x0, y0, x1, y1) or ('ring', cx, cy, r_in, r_out), radii in units of the width
# and height). The humvee's tyre tread block is mid-grey with black grooves; its tyre's shoulder is painted light grey.
_HUMVEE_TYRE = (('box', 0.0, 0.0, 0.117, 0.107), ('ring', 0.1084, 0.2622, 0.0557, 0.1035))
RUBBER_REGIONS = {
    'v_gdi_humvee': _HUMVEE_TYRE,
    'vdx_gdi_humvee': _HUMVEE_TYRE,     # the damaged humvee, same layout
}
# Windows painted into vehicle atlases (lower case stem -> regions in texture coordinates 0..1, top left origin:
# (look, x0, y0, x1, y1)). Inside a region a texel is glass by its look, so the window's frame (the paint) stays paint:
#   'dark'  near-black texels (the trucks', the pickup's and Nod transport's black windows);
#   'tint'  texels with more blue than red (a tinted canopy, the GDI transport's teal cockpit), or near-black.
# Glass texels get GLASS_ROUGHNESS, no metal and the glass flag (the map's alpha; the game's glass reflection, Materials).
# Picked by eye over the HD atlases (UV islands are the same in the original textures); damaged (vdx_) atlases are left out.
_TRANSPORT_WINDOWS = (('tint', 0.010, 0.678, 0.105, 0.722), ('tint', 0.140, 0.695, 0.232, 0.790),
                      ('tint', 0.003, 0.752, 0.165, 0.840))
_NOD_TRANSPORT_WINDOWS = tuple(('dark',) + r[1:] for r in _TRANSPORT_WINDOWS)
_APACHE_CANOPY = (('tint', 0.865, 0.055, 1.000, 0.128), ('tint', 0.870, 0.132, 1.000, 0.195))
GLASS_REGIONS = {
    'v_gdi_transport': _TRANSPORT_WINDOWS,
    'v_nod_trnspt': _NOD_TRANSPORT_WINDOWS,
    'v_nod_transport': _NOD_TRANSPORT_WINDOWS,      # the same picture
    'v_nod_truck': (('dark', 0.020, 0.018, 0.372, 0.172),),
    'v_pickup_d5': (('dark', 0.385, 0.655, 0.730, 0.760),),
    'v_nod_apache': _APACHE_CANOPY,
    'v_nod_apache_m': _APACHE_CANOPY,
}
GLASS_ROUGHNESS = 0.05
# Roughness follows the generated height (hd_height.picture_height, the relief of the normal maps) in the categories with
# a relief (hd_height.DEPTH_CM > 0): cavities collect dirt and dust, rougher by up to ROUGH_CAVITY_GAIN; worn crests are
# polished by feet, wheels and weather, smoother by up to ROUGH_CREST_GAIN. Full effect at ROUGH_HEIGHT_SPAN from the flat
# height 0.5 (a groove of the 2002 paint's dark lines reaches about 0.2).
ROUGH_CAVITY_GAIN = 0.10
ROUGH_CREST_GAIN = 0.05
ROUGH_HEIGHT_SPAN = 0.3
# grate / grill metal is perforated: keep it rougher; floors, decks, walkways, ramps, ladders and ship hulls are walked on,
# weathered or painted steel: rougher still, and only half metal (no mirror in the ray traced reflections)
ROUGH_METAL_WORDS = ('grate', 'grill', 'mesh', 'diamond', 'tread', 'trd')
FLOOR_METAL_WORDS = ('flr', 'flor', 'floor', 'deck', 'hull', 'walkway', 'ramp', 'hpad', 'stair', 'ladder')
# Single textures the words get wrong (lower case stem -> category; the range, metal and mode of the category's first rule
# whose words match the stem apply, of its general rule if none does: an overridden beam is not a tank tread).
OVERRIDES = {
    'shp_beam': 'metal',            # a steel beam, not a beam effect
    'cht_beamweb': 'metal',
    'cc_lavarck': 'rock',           # rock with lava, not lava
    '0201wdbeams': 'wood',          # wooden beams
    'w_snddisp': 'screen',          # a sound display, not sand
    'v_nod_flame': 'painted',       # the flame tank
    'f_gm_nuke': 'painted',         # the nuke beacon in the hand
    'pwr_mtl_beam01': 'metal',
    'dsp_plastdrum': 'plastic',
    'pwr_fan_shadow': 'effect',
    'star': 'effect',
    'shadowblob': 'effect',
    'l02_snopost': 'wood',
    'gdi_base': 'concrete',
    'nod_detail': 'metal',
    'walkway': 'metal',
    'meter': 'screen',
    'bunkr': 'concrete',
    'bun_pbox': 'concrete',
    '18_03_pbox': 'concrete',
    'l01-redbarn': 'wood',
    'l01-balus01': 'wood',
    'l01-balus02': 'wood',
    'l01-balus03': 'wood',
    'l01-balus04': 'wood',
    'v_nod_bgy_trd': 'rubber',      # buggy, APC and car tyre treads: rubber, not tank tread metal
    'v_nod_apc_trd': 'rubber',
    'v_auto_trd': 'rubber',
    'hpad_floor1': 'metal',         # diamond plate floors
    '17_ramp_floor': 'metal',
    'flrb0003': 'effect',           # a red flare
    # painted metal panels of the buildings (survey of the surface close-ups, ~/renegade-captures/td-fdc127/survey.md):
    # unknown names and metal by neighbours (their relief depth stays 0.4 cm: hd_height.DEPTH_CM; the panelled interior walls
    # named 'wall', concrete at 0.8 cm, stay concrete so their parallax depth does not change)
    'ref_corg': 'paintmetal',       # the refineries' corrugated sheet
    'ref_red': 'paintmetal',
    'ref_side': 'paintmetal',       # Nod refinery panels
    'pwr_band': 'paintmetal',
    'pwr_red': 'paintmetal',        # (concrete by neighbours before, 0.8 cm relief)
    'tpl_front': 'paintmetal',      # Temple of Nod
    'tpl_side': 'paintmetal',
    'gdi_con': 'paintmetal',        # yellow panels with hazard stripes
    'gdi_slt': 'paintmetal',
    'con_01': 'paintmetal',
    'hnd_ceiling': 'paintmetal',
    'ob_ribs': 'paintmetal',
    # grey sheet and door panels of the buildings (HD version 26): metal (or brass trim) by name or by neighbours, they took
    # roughness 0.25 to 0.55 and metal on every grey texel, a broad bright sheen of sun and sky that washed out the WF and AGT
    # walls and the hazard-striped doors in sun and lamp light (gd_metl also crossed the ray tracer's reflection threshold);
    # pipes, beams, elevators, cables and grills of the same buildings stay bare metal
    'gdi_trim': 'paintmetal',       # the WF's scratched grey sheet between gold rails (not brass trim: 'trim' gave metal 0.8)
    'gd_metl': 'paintmetal',        # GDI building walls (grey sheet)
    'gd_top2': 'concrete',          # the Advanced Guard Tower wall: stained, cracked and bolted (as paintmetal its light stains
                                    # read as bare metal and turned to white streaks on the dark wall)
    'atr_metal': 'paintmetal',
    'atr_metal02': 'paintmetal',    # wall bands with vents
    'nod_tridoor1': 'paintmetal',   # the grey doors with hazard stripes
    'nod_dr': 'paintmetal',
}

CATEGORY_NAMES = sorted({r[0] for r in RULES} | {UNKNOWN[0]})
CATEGORY_WORDS = {}
for _cat, _words, *_ in RULES:
    CATEGORY_WORDS.setdefault(_cat, []).extend(_words)
_GENERAL_RULE = {}
for _rule in RULES:
    _GENERAL_RULE[_rule[0]] = _rule     # the last: a category's specific rules (treads, tyres) come before its general one


def word_matches(stem, word):
    if word[0] == '^':
        return stem.startswith(word[1:])
    if word[0] == '<':
        w, i = word[1:], stem.find(word[1:])
        while i >= 0:
            if i == 0 or not stem[i - 1].isalpha():
                return True
            i = stem.find(w, i + 1)
        return False
    return word in stem


def _result(rule, stem):
    cat, words, rng, metal, mode = rule
    if mode == 'metal' and any(w in stem for w in FLOOR_METAL_WORDS):
        return cat, (0.60, 0.85), 0.5, mode
    if mode == 'metal' and any(w in stem for w in ROUGH_METAL_WORDS):
        return cat, (0.50, 0.80), 0.7, mode
    if mode == 'painted' and stem.startswith(WEAPON_PREFIXES):
        # weapons: oiled gunmetal and polished stocks, seen close up; vehicles have matte paint
        return cat, WEAPON_ROUGHNESS, metal, mode
    return cat, rng, metal, mode


def classify_name(stem, hint=None):
    """(category, roughness range, metal base, metal mode) of a lower case texture stem. hint: the category its
    neighbouring usage gives (neighbour_hints); it replaces what the name says, except for the names in OVERRIDES."""
    stem = stem.lower()
    if stem in OVERRIDES:
        cat = OVERRIDES[stem]
        rule = next((r for r in RULES if r[0] == cat and any(word_matches(stem, w) for w in r[1])), _GENERAL_RULE[cat])
        return _result(rule, stem)
    if hint:
        return _result(_GENERAL_RULE[hint], stem)
    for rule in RULES:
        if any(word_matches(stem, w) for w in rule[1]):
            return _result(rule, stem)
    return UNKNOWN + (None,)


def name_categories(stem):
    """The categories of every rule whose words match a lower case stem, in rule order (classify_name takes the first)."""
    stem = stem.lower()
    out = []
    for rule in RULES:
        if rule[0] not in out and any(word_matches(stem, w) for w in rule[1]):
            out.append(rule[0])
    return out


# ---------------------------------------------------------------- neighbouring usage
# Textures that share a W3D mesh are mostly of one kind: the unknown names on a vehicle's meshes are its paint, those on
# a bunker's meshes its concrete. neighbour_hints() takes the categories of the other textures of every mesh a texture is
# on (the meshes of the game's .w3d files, mesh_textures) and gives
#   an unknown name   the category most of its neighbours have (NEIGHBOUR_SHARE of the votes of all its named
#                     neighbours or more: a schematic among screens stays unknown, screens do not spread);
#   an ambiguous name (its words match several SURFACE categories, e.g. 'metal_wall': concrete before metal) the one of
#                     those its neighbours have most, with NEIGHBOUR_SHARE of the votes among them and at least
#                     NEIGHBOUR_MIN_AMBIGUOUS votes (it overturns what the name says, so it needs more than one).
# Only categories whose look is a plain surface spread (SURFACE, vehicle paint included); effects, screens, glass, water,
# rust and trim are of single parts (a texture next to glass is not glass), and characters and skin would give a prop
# the skin channel. Names in OVERRIDES keep their
# category; a name whose first match is not a SURFACE category (a vehicle's v_, rust, an effect) is not ambiguous.
# Each different set of textures counts once (the LODs and damage states of a model repeat their meshes).
SURFACE = ('fabric', 'plastic', 'metal', 'painted', 'paintmetal', 'grass', 'snow', 'sand', 'concrete', 'dirt', 'rock',
           'roof', 'wood', 'polished', 'floor')
AMBIGUOUS_SURFACE = ('fabric', 'plastic', 'metal', 'concrete', 'dirt', 'rock', 'roof', 'wood', 'polished', 'floor',
                     'grass', 'snow', 'sand')
NEIGHBOUR_SHARE = 0.6
NEIGHBOUR_MIN_AMBIGUOUS = 2
NEIGHBOUR_ROUNDS = 3

# W3D chunks (Code/ww3d2/w3d_file.h): a mesh, its textures, one texture, the texture's file name
_W3D_MESH, _W3D_TEXTURES, _W3D_TEXTURE, _W3D_TEXTURE_NAME = 0x00, 0x30, 0x31, 0x32


def _chunks(data, off, end):
    while off + 8 <= end:
        t, s = struct.unpack_from('<II', data, off)
        s &= 0x7FFFFFFF
        if off + 8 + s > end:
            return
        yield t, off + 8, off + 8 + s
        off += 8 + s


def texture_stem(name):
    """Lower case stem of a texture file name as a W3D file lists it ('Tex\\V_GDI_Tank.tga' -> 'v_gdi_tank')."""
    name = name.replace('\\', '/').rsplit('/', 1)[-1].lower()
    return os.path.splitext(name)[0]


def mesh_textures(raw):
    """[set of texture stems] per mesh of a .w3d file's bytes (meshes without textures left out)."""
    out = []
    for t, a, b in _chunks(raw, 0, len(raw)):
        if t != _W3D_MESH:
            continue
        stems = set()
        for t2, a2, b2 in _chunks(raw, a, b):
            if t2 != _W3D_TEXTURES:
                continue
            for t3, a3, b3 in _chunks(raw, a2, b2):
                if t3 != _W3D_TEXTURE:
                    continue
                for t4, a4, b4 in _chunks(raw, a3, b3):
                    if t4 == _W3D_TEXTURE_NAME:
                        s = texture_stem(raw[a4:b4].split(b'\0')[0].decode('latin-1'))
                        if s:
                            stems.add(s)
        if stems:
            out.append(stems)
    return out


def neighbour_hints(meshes, stems=None):
    """{stem: category} for the unknown and ambiguous names among stems (default: every texture of the meshes) whose
    neighbours on the same meshes decide (see above). meshes: iterable of sets of lower case texture stems. An unknown
    name decided in one round votes with its new category in the next (NEIGHBOUR_ROUNDS), so a group of unknown names
    on one model follows the named textures of that model; ambiguous names go by the names alone."""
    groups = {frozenset(m) for m in meshes if len(m) > 1}
    by_stem = {}
    for g in groups:
        for s in g:
            by_stem.setdefault(s, []).append(g)
    name_cat = {s: classify_name(s)[0] for g in groups for s in g}
    wanted = sorted(s for s in (by_stem if stems is None else set(stems) & set(by_stem)) if s not in OVERRIDES)

    def decide(s, cats, allowed, need, among):
        """The allowed category with NEIGHBOUR_SHARE of the votes of s's neighbours in among (every named category, or
        only the allowed ones), and at least need of them; UI pictures do not vote."""
        votes = {}
        for g in by_stem[s]:
            for t in g:
                c = cats[t] if t != s and not t.startswith(UI_PREFIXES) else None
                if c is not None and c != UNKNOWN[0] and (among is None or c in among):
                    votes[c] = votes.get(c, 0) + 1
        total = sum(votes.values())
        best = max(sorted(c for c in votes if c in allowed), key=votes.get, default=None)
        if best is None or votes[best] < need or votes[best] < NEIGHBOUR_SHARE * total:
            return None
        return best

    hints = {}
    for s in wanted:
        own = name_cat[s]
        if own in AMBIGUOUS_SURFACE:
            allowed = [c for c in name_categories(s) if c in AMBIGUOUS_SURFACE]
            best = decide(s, name_cat, allowed, NEIGHBOUR_MIN_AMBIGUOUS, allowed) if len(allowed) > 1 else None
            if best and best != own:
                hints[s] = best
    unknown = [s for s in wanted if name_cat[s] == UNKNOWN[0]]
    for _ in range(NEIGHBOUR_ROUNDS):
        cats = dict(name_cat, **{s: c for s, c in hints.items() if name_cat[s] == UNKNOWN[0]})
        found = {}
        for s in unknown:
            if s not in hints:
                best = decide(s, cats, SURFACE, 1, None)
                if best:
                    found[s] = best
        if not found:
            break
        hints.update(found)
    return hints


def rubber_region_mask(stem, shape):
    """Boolean mask (shape h, w) of the texture's listed rubber regions (RUBBER_REGIONS)."""
    h, w = shape
    mask = np.zeros(shape, bool)
    regions = RUBBER_REGIONS.get(stem.lower(), ())
    if not regions:
        return mask
    v, u = (np.mgrid[:h, :w] + 0.5) / np.array([h, w], np.float32)[:, None, None]
    for kind, *a in regions:
        if kind == 'box':
            x0, y0, x1, y1 = a
            mask |= (u >= x0) & (u < x1) & (v >= y0) & (v < y1)
        else:
            cx, cy, r0, r1 = a
            d = np.hypot(u - cx, v - cy)
            mask |= (d >= r0) & (d < r1)
    return mask


def glass_mask(stem, cat, rgb, lum, r):
    """Glass weight 0..1 per texel: every texel of a glass picture (by name), the glass look inside the listed regions of
    a vehicle atlas (GLASS_REGIONS), 0 elsewhere. r: the small blur radius (noise in a window does not punch holes)."""
    if cat == 'glass':
        return np.ones_like(lum)
    regions = GLASS_REGIONS.get(stem.lower(), ())
    out = np.zeros_like(lum)
    if not regions:
        return out
    h, w = lum.shape
    v, u = (np.mgrid[:h, :w] + 0.5) / np.array([h, w], np.float32)[:, None, None]
    near = blur(lum, r)
    tint_rb = blur(rgb[..., 2] - rgb[..., 0], r)
    dark = _ramp(near, 0.16, 0.10)
    for look, x0, y0, x1, y1 in regions:
        inside = (u >= x0) & (u < x1) & (v >= y0) & (v < y1)
        weight = dark if look == 'dark' else np.maximum(dark, _ramp(tint_rb, 0.0, 0.04) * _ramp(near, 0.65, 0.5))
        out = np.where(inside, np.maximum(out, weight), out)
    return out.astype(np.float32)


def box_blur(a, r):
    """Box blur with wrap-around (most world textures tile), radius r, via an integral image."""
    if r < 1:
        return a.copy()
    p = np.pad(a, r + 1, mode='wrap').astype(np.float64)
    c = p.cumsum(0).cumsum(1)
    k = 2 * r + 1
    h, w = a.shape
    s = (c[k:k + h, k:k + w] - c[0:h, k:k + w] - c[k:k + h, 0:w] + c[0:h, 0:w])
    return (s / (k * k)).astype(np.float32)


def blur(a, r):
    # three box passes ~ gaussian
    for _ in range(3):
        a = box_blur(a, r)
    return a


def load(path):
    im = Image.open(path)
    im.load()
    return im.convert('RGBA')


def _ramp(x, lo, hi):
    """0 at lo, 1 at hi, linear between (hi may be below lo: then falling)."""
    return np.clip((x - lo) / (hi - lo), 0.0, 1.0)


def skin_mask(rgb):
    """Skin weight 0..1 per pixel of an RGB array (0..1): skin-coloured pixels inside a coherent area of them."""
    r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
    mx, mn = rgb.max(-1), rgb.min(-1)
    c = mx - mn
    sat = np.where(mx > 1e-3, c / np.maximum(mx, 1e-3), 0.0)
    # hue in degrees where red is the largest (skin of every tone: red over green over blue)
    hue = np.where((mx == r) & (c > 1e-4), 60.0 * (g - b) / np.maximum(c, 1e-4), -100.0)
    tone = _ramp(hue, 2.0, 8.0) * _ramp(hue, 38.0, 30.0) * _ramp(sat, 0.15, 0.24) * _ramp(sat, 0.72, 0.62) * \
        _ramp(mx, 0.20, 0.30)
    # coherent areas only: the share of skin-coloured texels around a texel (about 1/64 of the picture) must be about
    # half or more (camouflage specks, leather seams and stray hair texels are below)
    near = blur(tone, max(2, max(tone.shape) // 64))
    return (tone * _ramp(near, 0.45, 0.70)).astype(np.float32)


PAINT_LEVELS = 12            # colour quantisation of paint_coat (per channel)


def paint_coat(rgb, mask, r):
    """Weight 0..1 per texel of belonging to the paint of a vehicle atlas: the colours that cover much of the picture.
    The colours (blurred a little, so grime and noise stay with their coat) are counted in a 3D histogram of PAINT_LEVELS
    per channel; a texel's share is that of its bin and the bins next to it, over the opaque texels. A coat colour has
    10 % of the picture or more (the paint of a GDI tank, each grey of a Nod camouflage); bare parts (guns, pipes, hatches,
    rims) are small and of several greys, well below."""
    n = PAINT_LEVELS
    sm = np.stack([blur(rgb[..., c], r) for c in range(3)], -1)
    q = np.clip((sm * n).astype(np.int32), 0, n - 1)
    idx = (q[..., 0] * n + q[..., 1]) * n + q[..., 2]
    hist = np.bincount(idx[mask].ravel(), minlength=n ** 3).astype(np.float32).reshape(n, n, n)
    p = np.pad(hist, 1)
    near = sum(p[i:i + n, j:j + n, k:k + n] for i in range(3) for j in range(3) for k in range(3))
    share = near.ravel()[idx] / max(1, int(mask.sum()))
    return _ramp(share, 0.12, 0.24).astype(np.float32)


def height_roughness(im, cat, shape, hf=None):
    """Roughness offset per texel (float32, shape h, w) from the generated height of a texture (PIL picture; hf: its
    hd_height.picture_height if already made): positive in cavities, negative on crests (ROUGH_CAVITY_GAIN,
    ROUGH_CREST_GAIN); zeros for categories without relief."""
    if (ROUGH_CAVITY_GAIN <= 0 and ROUGH_CREST_GAIN <= 0) or hd_height.DEPTH_CM.get(cat, 0.0) <= 0.0:
        return np.zeros(shape, np.float32)
    if hf is None:
        try:
            hf = hd_height.picture_height(im, cat)
        except Exception as e:      # noqa: BLE001  (the height costs only this term, never the map)
            print('WARNING: no height field for the roughness:', type(e).__name__, e, flush=True)
            return np.zeros(shape, np.float32)
    if hf.shape != shape:
        hf = np.asarray(Image.fromarray(hf, 'F').resize((shape[1], shape[0]), Image.BOX if hf.shape[0] > shape[0]
                                                         else Image.BILINEAR), np.float32)
    d = (hf - 0.5) / ROUGH_HEIGHT_SPAN
    return (ROUGH_CAVITY_GAIN * np.clip(-d, 0, 1) - ROUGH_CREST_GAIN * np.clip(d, 0, 1)).astype(np.float32)


def analyse(im, stem, hint=None, height=None):
    """(RGBA float map, stats) of a texture; hint: its category by neighbouring usage (neighbour_hints) or None; height:
    its hd_height.picture_height for the category classify_name(stem, hint) gives, if already made (make_hd.material
    makes it once for this and the normal map)."""
    source = im
    w, h = im.size
    scale = min(1.0, ANALYSIS_SIZE / max(w, h))
    if scale < 1.0:
        im = im.resize((max(4, round(w * scale)), max(4, round(h * scale))), Image.LANCZOS)
    a = np.asarray(im).astype(np.float32) / 255.0
    rgb, alpha = a[..., :3], a[..., 3]
    lum = rgb @ np.array([0.2126, 0.7152, 0.0722], np.float32)
    mx, mn = rgb.max(-1), rgb.min(-1)
    sat = np.where(mx > 1e-3, (mx - mn) / np.maximum(mx, 1e-3), 0.0)
    # detail scale is relative to texture size (an HD 2048 and an original 128 should agree)
    n = max(lum.shape)
    r1 = max(1, n // 256)
    r2 = max(2, n // 64)
    # high-frequency detail: |lum - blur(lum)| averaged locally
    hf = blur(np.abs(lum - blur(lum, r1)), r1)
    # local luminance variance (std) over a larger window
    m = blur(lum, r2)
    var = np.sqrt(np.maximum(blur(lum * lum, r2) - m * m, 0.0))
    # busy-ness 0..1 (thresholds picked so a clean painted panel ~0.1, gravel/grass ~0.8+)
    busy = np.clip(0.5 * np.clip(hf / 0.05, 0, 1) + 0.5 * np.clip(var / 0.12, 0, 1), 0, 1)
    smooth = 1.0 - busy

    cat, (lo, hi), metal_base, mode = classify_name(stem, hint)
    rough = hi - (hi - lo) * smooth
    # very dark texels read as grime/shadowed cavities: a bit rougher
    rough = np.clip(rough + 0.08 * np.clip(0.15 - lum, 0, 0.15) / 0.15, 0.02, 1.0)
    # cavities of the generated height rougher, worn crests smoother (on top of the busy-ness: a groove's edges are busy
    # already, so it may pass the rough end of the class range)
    rough = np.clip(rough + height_roughness(source, cat, lum.shape, height), 0.02, 1.0)

    # metal-looking pixels: neutral grey (steel's faint blue tint still counts; a clear tint is paint), mid-bright, not
    # white (white is paint, plastic or a light: the metals' albedo in these pictures is a mid grey) and smooth
    neutral = _ramp(sat, 0.24, 0.12)
    not_white = _ramp(lum, 0.92, 0.80)
    look = neutral * not_white * np.clip((lum - 0.15) / 0.35, 0, 1) * np.clip((smooth - 0.3) / 0.5, 0, 1)
    if mode == 'painted':
        # vehicles and weapons: paint (any clear colour, camouflage) has no metal; bare grey parts (guns, pipes,
        # hatches, often dark) do, and are a bit smoother than the paint
        # (edges and highlights make bare parts read busy, so smoothness only weakens it).
        # On vehicles near-black grey is rubber (the tyres in the atlas) or shadowed grime, not metal (a metal's albedo
        # is its f0, never that dark); the brightness is taken over a small neighbourhood so light speckles in a tyre
        # stay out too. Weapons have no tyres and their gunmetal is dark: they keep the low threshold.
        # Rubber is also matte: those texels go to rubber roughness instead of the glossy paint range.
        grey = np.clip(1.0 - (sat - 0.10) / 0.12, 0, 1) * not_white
        rubber = np.zeros_like(lum)
        coat = np.zeros_like(lum)
        if stem.lower().startswith(WEAPON_PREFIXES):
            bright = np.clip((lum - 0.04) / 0.12, 0, 1)
        elif cat == 'paintmetal':
            # building panels: the paint coats as on vehicles; no tyres, dark texels are panel lines and grime
            coat = paint_coat(rgb, alpha > 0.5, r1)
            bright = np.clip((blur(lum, r1) - 0.12) / 0.12, 0, 1)
        else:
            # the colours that cover much of a vehicle's atlas are its paint, also when they are grey (Nod's grey and its
            # grey camouflage); bare metal is in the small parts (guns, pipes, hatches) of other greys
            coat = paint_coat(rgb, alpha > 0.5, r1)
            near = blur(lum, r1)
            bright = np.clip((near - 0.12) / 0.12, 0, 1)
            # (dark pixels have noisy saturation: rubber goes by the absolute chroma instead)
            rubber = np.clip(1.0 - (mx - mn - 0.04) / 0.06, 0, 1) * np.clip((0.18 - near) / 0.08, 0, 1)
        bare = grey * bright * np.clip((smooth + 0.15) / 0.45, 0, 1) * (1.0 - rubber) * (1.0 - coat)
        region = rubber_region_mask(stem, lum.shape)
        bare = np.where(region, 0.0, bare)
        rubber = np.where(region, 1.0, rubber)
        metal = metal_base * bare
        rough = rough - 0.15 * bare
        rough = rough + (0.90 - rough) * rubber
    elif mode == 'tinted':
        # brass and gold trim: coloured metal (f0 = albedo), so saturation does not count against it
        shiny = np.clip((lum - 0.08) / 0.25, 0, 1) * np.clip((smooth - 0.15) / 0.45, 0, 1)
        metal = metal_base * (0.4 + 0.6 * shiny)
    elif metal_base > 0:
        # metal category: keep the base on metal-looking texels; grey texels that are not (dark, busy) keep a quarter of
        # it, paint (a clear colour) and white lose it
        metal = metal_base * (0.25 * neutral * not_white + 0.75 * look)
        # rust tint (orange-brown, saturated) is not metallic
        rust = (rgb[..., 0] > rgb[..., 1] * 1.15) & (rgb[..., 1] > rgb[..., 2] * 1.1) & (sat > 0.3)
        metal = np.where(rust, metal * 0.2, metal)
        rough = np.where(rust, np.maximum(rough, 0.85), rough)
    elif cat == 'unknown':
        # only clearly specular-looking texels, and only a little
        strong = np.clip((look - 0.6) / 0.4, 0, 1)
        metal = UNKNOWN_METAL_MAX * strong
        rough = rough - 0.15 * strong      # never below ~0.65 for unknown names
    else:
        metal = np.zeros_like(lum)

    # AO / cavity from a luminance height field (wide minus narrow blur)
    height = blur(lum, r1)
    cavity = blur(lum, r2 * 2) - height
    ao = np.clip(1.0 - 2.5 * np.maximum(cavity, 0.0), 0.4, 1.0)

    # glass: smooth, no metal, flagged in the alpha (pictures with skin keep the alpha for it: none of them has glass)
    glass = glass_mask(stem, cat, rgb, lum, r1) if cat not in SKIN_CATEGORIES else np.zeros_like(lum)
    if cat != 'glass':
        rough = rough + (GLASS_ROUGHNESS - rough) * glass
        metal = metal * (1.0 - glass)

    rough = np.clip(rough, 0.0, 1.0)
    metal = np.clip(metal, 0.0, 1.0)
    skin = skin_mask(rgb) if cat in SKIN_CATEGORIES else np.zeros_like(lum)
    mask = alpha > 0.5
    if mask.sum() < 16:
        mask = np.ones_like(mask)
    stats = {
        'category': cat,
        'roughness': float(rough[mask].mean()),
        'metalness': float(metal[mask].mean()),
        'ao': float(ao[mask].mean()),
        'skin': float(skin[mask].mean()),
        'glass': float(glass[mask].mean()),
        'busy': float(busy[mask].mean()),
        'opaque': float(mask.mean()),
    }
    if hint and stem.lower() not in OVERRIDES:
        stats['category_from'] = 'neighbours'      # the name alone says classify_name(stem)
    out = np.stack([rough, metal, ao, skin if cat in SKIN_CATEGORIES else glass], -1)
    return out, stats


def write_png(arr, size, path):
    h, w = arr.shape[:2]
    scale = min(1.0, size / max(w, h))
    img = Image.fromarray(np.clip(arr * 255 + 0.5, 0, 255).astype(np.uint8), 'RGBA')
    if scale < 1.0:
        # each channel on its own: Pillow premultiplies RGBA by its alpha when it resizes, and the alpha here is the glass
        # or skin flag (0 on most pictures), which turned roughness, metalness and AO to 0 in every downscaled map
        # (until HD version 25)
        size = (max(1, round(w * scale)), max(1, round(h * scale)))
        img = Image.merge('RGBA', [c.resize(size, Image.BOX) for c in img.split()])
    img.save(path, optimize=True)
    return img.size
