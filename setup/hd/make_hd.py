"""Builds the HD textures, material maps and the Weapons Factory monitor repair from the player's own
C&C Renegade files, on the player's PC.

usage: python -I make_hd.py --game "<target folder>" [--meshes 0|1|2] [--no-textures] [--progress <file>] [--only stem,stem]
                            [--keep-work] [--force]
       python -I make_hd.py --repair "<Data/HD folder>" [--listed] [--meshes 0|1|2] [--progress <file>]

Reads <game>/Data/*.mix|*.dat (always.dat, Always2.dat, maps) and writes
  <game>/Data/HD/<stem>.dds                 HD textures (1239)
  <game>/Data/HD/materials/<stem>_mat.png   material maps (1333) + materials.txt + materials.json
  <game>/Data/HD/normals/<stem>_nrm.png     height and normal maps of the surfaces with relief (hd_height.py, made with the
                                            material maps, CPU only) + normals.txt
  <game>/Data/HD/hud/<stem>.dds              HD HUD pictures (hd_recipe.json hud: 136, make_hud; game option HD HUD)
  <game>/Data/HD/detail/<name>.png          close-range detail tiles (7, procedural: build_detail.py; also without a GPU)
  <game>/Data/HD/meshes/<file>.w3d          smooth vehicle, prop and character meshes and bevelled buildings (the base
                                            structures and the map terrain files with their shells), only with --meshes 1|2 (hd_meshes.py; level 1
                                            or 2, no GPU needed) + meshes.json, the list the game loads
  <game>/Data/HD/version.txt                version of the generator (hd_version.txt), written last
  <game>/Data/mgwep_ag_2.w3d                repaired Weapons Factory monitor
Work files go to <game>/_hd_work (deleted at the end; a rerun after an interruption continues there).

--repair makes only the smaller levels (mipmaps) of the textures with an alpha channel again: version 1 had black patches
there. It takes seconds, needs no GPU and can be interrupted and repeated. It also makes the detail tiles if they are missing. --listed leaves files alone that this generator
does not make. A run with --game does the same first if it finds textures of version 1; if the set is complete, that is all.

--meshes 1|2 makes the smooth vehicle, prop and character meshes and the bevelled buildings (the setup option "Smooth
vehicle, character and building shapes", hd_meshes.py), with --game
before anything else (no GPU needed; a failure costs only the meshes), with --repair after the repair. --no-textures (with
--game) makes only them. Version 5 added only the meshes: textures of version 4 and later are current (TEXTURES_SAME_FROM),
so a complete set of them gets the new version stamp (and the meshes when asked for), without texconv or the upscaler.
Version 6 changed only the material maps (hd_materials.py name rules): a set whose maps are older than MATERIALS_SAME_FROM
gets them made again (remake_materials: from the installed HD textures, the originals where there is none; CPU only, about
half a minute), in --repair and in a --game run of a current set.
Version 7 upscales natural and rough surfaces with 4xLSDIRCompactC3 (hd_recipe.json lsdir) and walls
and concrete with the average of both models (lsdir_blend): only textures of version 7 are current (TEXTURES_SAME_FROM), so the
setup makes older sets again
(REPAIR_FROM 7: no older set is repaired, and the material-only remake never runs over version 6 or older textures).
Version 8 adds only the polished floor detail tile (build_detail.py version 3): textures and material maps of version 7 are
current, so a version 7 set gets the tiles again in the seconds-long repair.
Version 9 compresses the opaque vehicle, weapon, character and logo textures (hd_recipe.json bc7) as BC7 in a DX10 DDS
instead of BC1 (no blocky hue steps on painted gradients; twice the size): the game reads BC7 since this version, and
only textures of version 9 are current, so older sets are made again (REPAIR_FROM 9).
Version 10 changed only the material maps again (near-black vehicle texels, the tyres in the atlases: no metal, matte; buggy,
APC and car tyre treads are rubber; cht_terraflr is polished terrazzo, not dirt): a version 9 set keeps its textures and
gets the maps made again (MATERIALS_SAME_FROM).
Version 11 added only the character meshes (c_*, game option Smooth characters) to --meshes: textures and material maps of
version 10 are current, so a complete version 10 set gets the new stamp and, when asked for, the meshes again.
Version 12 adds the skin channel to the material maps (alpha: faces, hands and other bare skin of character pictures, game
option Skin shading) and the skin share as a sixth column of materials.txt: version 9 textures stay current, the maps are
made again (MATERIALS_SAME_FROM).
Version 13 added only the bevelled buildings (game option Smooth buildings) to --meshes, the same way.
Version 14 adds only the HUD pictures (hd_recipe.json hud, Data/HD/hud/<stem>.dds, make_hud: realesrgan-x4plus-anime, BC7
with alpha; game option HD HUD): textures and material maps of version 13 are current, so a --game run or a --repair of a
version 13 set makes just the HUD pictures (seconds, needs the upscaler) and the new stamp.
Version 15 changed only the material maps (hd_materials.py: on vehicle atlases the colours that cover much of the picture
are paint, also grey, so only small bare parts are metal, and the paint is matte; paint, a clear tint and white on metal
are no metal; floors, decks, walkways and hulls rough, other floors than tiles and marble by their grain): version 9
textures stay current, the maps are made again (MATERIALS_SAME_FROM).
Version 16 changed only --meshes: Smooth buildings also bevels the campaign maps' own buildings, picked by shape
(hd_meshes.campaign_buildings), and no longer M02's mountain top; textures and material maps of version 15 stay current.
Version 17 changed only --meshes: the terrain files with bevelled building shells (multiplayer and campaign maps) are
written as overlays, i.e. only their bevelled meshes (meshes.json "overlays"; the game takes the rest from the original
file): 84 MB instead of 171 MB at level 1; textures and material maps of version 15 stay current.
Version 18 changed only --meshes: the triangles that close the small holes beside bevelled corners take one mapping, that
of the triangle they fill for, so a fill between faces mapped tiles apart no longer smears the picture (M03 3_VILLAGE006);
textures and material maps of version 15 stay current.
Version 19 changed only the material maps: unknown names (and names whose words match several surface categories) take
the category of the other textures on the same W3D meshes where most of them agree (material_hints,
hd_materials.neighbour_hints; 45 of the 293 unknown names); version 9 textures stay current, the maps are made again
(MATERIALS_SAME_FROM).
Version 20 changed only --meshes: a moved bevel corner shared by coplanar triangles mapped with different gradients gets
a vertex per mapping, each mapped by its own triangle, so no face's texture slides (M05 CATH-INT012, 5_VILL_K016), and a
sliver's mapping is never extended across its width (M05 5_VILL_C011: a UV 727 tiles away); textures of version 9 and
material maps of version 19 stay current.
Version 21 changed only the material maps: a name in OVERRIDES takes the rule of its category whose words match it, the
category's general one if none does, no longer its first (steel beams and nod_detail were tank treads, dsp_plastdrum a
tyre); version 9 textures stay current, the maps are made again (MATERIALS_SAME_FROM).
Version 22 changed only the material maps: glass (glass by name, and the windows painted into vehicle atlases,
hd_materials.GLASS_REGIONS) is smooth, not metal and flagged in the maps' alpha (the other pictures than characters), its
share a seventh column of materials.txt (the game's glass reflection, Materials); version 9 textures stay current, the maps
are made again (MATERIALS_SAME_FROM).
Version 23 adds the height and normal maps (Data/HD/normals, hd_height.py: RGB normal, A height, and normals.txt with the
relief depth per texture; game options Generated normal maps and parallax), made with the material maps: version 9
textures stay current, the maps and normals are made again (MATERIALS_SAME_FROM, CPU only).
Version 24 changed only --meshes: two bevelled edges that run on in almost one line at a corner (a corner edge kinked at a
soft bend, the Glacier AGT) take one width, so the corner no longer slides up to a metre along the edge and skews the
face; a bottom rim on the ground pins its corners, so the bevel tapers to nothing at a building's foot and no longer
cuts the footprint away (the bare ground showed as a light wedge at the Islands refinery buttress); at other open rims
the strips' middles stay in the rim's plane and a corner held on a line stays on it; textures of version 9 and material
and normal maps of version 23 stay current.
Version 25 changed only the material maps and normals: roughness per material class (bare metal 0.25 to 0.55, painted
building panels a class of their own, paintmetal 0.40 to 0.70, mostly by name in hd_materials.OVERRIDES; tyres rubber 0.80
to 0.95; rock 0.70 to 0.95), rougher in the cavities of the generated height and smoother on its crests
(hd_materials.ROUGH_CAVITY_GAIN), and maps larger than 256 px no longer come out all zero (the RGBA downscale premultiplied by
the glass/skin alpha); version 9 textures and version 24 meshes stay current, the maps and normals are made
again (MATERIALS_SAME_FROM, CPU only).
Version 26 changed only the material maps: the grey sheet and door panels of the buildings (gdi_trim, the weapons factory's
wall, was brass trim by its name; gd_metl, atr_metal, atr_metal02, nod_tridoor1, nod_dr bare metal) are painted metal, the
Advanced Guard Tower's wall gd_top2 concrete (no broad metallic sheen in sun and lamp light); the maps and normals are made
again (MATERIALS_SAME_FROM, CPU only).
Version 27 changed only the normals and, for concrete, snow and ice, the roughness: the height of concrete has flat slabs
with cut joints instead of its stains as lumps (hd_height.CATEGORY_BANDS, CATEGORY_GROOVES), its fine grain is in the normals
(NORMAL_BANDS), faint snow and ice pictures get a readable relief (LIFT_RELIEF); the roughness follows the height; the maps and normals are made again (MATERIALS_SAME_FROM, CPU only).

Prints "PROGRESS <done> <total> <stage>" lines (also written to --progress <file>, last line only).
Exit code 0: done. 2: no usable Vulkan GPU for the upscaler: the monitor repair is written, no HD
textures or material maps (the game runs with the original textures). 1: error.

Tools (looked up next to this file first, then one folder up):
  realesrgan/realesrgan-ncnn-vulkan.exe, realesrgan/vcomp140.dll, realesrgan/models/realesrgan-x4plus.{param,bin},
  realesrgan/models/4xLSDIRCompactC3.{param,bin}, realesrgan/models/realesrgan-x4plus-anime.{param,bin} (HUD pictures)
  texconv/texconv.exe
Which texture gets which treatment is in hd_recipe.json (names only, no image data).
"""
import argparse, concurrent.futures, ctypes, json, multiprocessing, os, queue, shutil, struct, subprocess, sys, threading, time
import numpy as np
from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_detail, hd_fx, hd_height, hd_materials, hd_meshes, hd_mips, hd_monitor  # noqa: E402

with open(os.path.join(HERE, 'hd_version.txt')) as _f:
    _v = _f.read().split()
VERSION, REPAIR_FROM = int(_v[0]), int(_v[2])       # textures of REPAIR_FROM .. VERSION - 1 need only a repair
TEXTURES_SAME_FROM = 9          # textures of this version and later are the same as VERSION's (9: BC7 for painted textures)
MATERIALS_SAME_FROM = 27        # material maps of this version and later are the same as VERSION's (27: concrete grain, snow)

SCALE = 4
MAX_OUT = 2048
CHUNK = 96                      # images per upscaler run
IN_FLIGHT = 4                   # chunks in the work folder at once (bounds its size)
MAX_WORKERS = 12
WORKER_MEM = 1.5 * 2**30        # free memory needed per worker process
MAT_SIZE = 256
NO_WINDOW = 0x08000000 | 0x00004000     # CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS
ESRGAN_ARGS = {'pack': ['-j', '2:2:2'], 'redo': ['-j', '1:1:1', '-t', '400'], 'extra': ['-j', '1:1:1', '-t', '600']}
SAFE_ARGS = ['-j', '1:1:1', '-t', '128']
X4PLUS, LSDIR = 'realesrgan-x4plus', '4xLSDIRCompactC3'
UI_NET = 'realesrgan-x4plus-anime'     # HUD pictures: flat UI art with clean lines (same Real-ESRGAN release, BSD-3)
HUD_DIR = 'hud'                         # <HD folder>/hud/<stem>.dds: the game reads them only with HD HUD on (hdtexture.h)
# upscaler networks per model class (hd_recipe.json lsdir / lsdir_blend); blend = per-pixel average of both pictures
MODELS = {'x4plus': (X4PLUS,), 'lsdir': (LSDIR,), 'blend': (X4PLUS, LSDIR)}


def tool(*rel):
    for base in (HERE, os.path.dirname(HERE)):
        p = os.path.join(base, *rel)
        if os.path.exists(p):
            return p
    return None


ESRGAN = tool('realesrgan', 'realesrgan-ncnn-vulkan.exe')
TEXCONV = tool('texconv', 'texconv.exe')


class Progress:
    def __init__(self, path):
        self.path, self.done, self.total = path, 0.0, 1
        self.lock = threading.Lock()

    def __call__(self, stage, step=1):
        self.set(self.done + step, stage)

    def set(self, done, stage):
        self.done = min(max(done, self.done), self.total)
        line = f'PROGRESS {int(self.done)} {self.total} {stage}'
        print(line, flush=True)
        if self.path:
            try:
                with open(self.path, 'w') as f:
                    f.write(line + '\n')
            except OSError:
                pass


def run(cmd, **kw):
    return subprocess.run(cmd, stdin=subprocess.DEVNULL, creationflags=NO_WINDOW if os.name == 'nt' else 0, **kw)


# ---------------------------------------------------------------- archives

def mix_index(path):
    """MIX1 archive (Code/wwlib/mixfile.cpp): header, {crc, offset, size} table, name table (same order)."""
    with open(path, 'rb') as f:
        sig, hoff, noff = struct.unpack('<4sII', f.read(12))
        if sig != b'MIX1':
            raise ValueError('not a MIX1 archive')
        f.seek(hoff)
        (count,) = struct.unpack('<I', f.read(4))
        infos = [struct.unpack_from('<III', b, i * 12) for b in [f.read(count * 12)] for i in range(count)]
        f.seek(noff)
        (ncount,) = struct.unpack('<I', f.read(4))
        names = []
        for _ in range(ncount):
            n = f.read(1)[0]
            names.append(f.read(n).split(b'\0')[0].decode('latin-1'))
    return [(name, off, size) for (crc, off, size), name in zip(infos, names)]


def read_entry(path, off, size):
    with open(path, 'rb') as f:
        f.seek(off)
        return f.read(size)


def archives(data_dir):
    a = sorted((f for f in os.listdir(data_dir) if f.lower().endswith(('.mix', '.dat'))), key=str.lower)
    a.sort(key=lambda f: 0 if f.lower().startswith('always') else 1)    # shared textures first
    return a


def extract(data_dir, src_dir, stems, prog):
    """Top-level .tga/.dds of the wanted stems, first copy found (always*.dat first, then the maps)."""
    os.makedirs(src_dir, exist_ok=True)
    seen = set()
    for arc in archives(data_dir):
        p = os.path.join(data_dir, arc)
        try:
            idx = mix_index(p)
        except Exception as e:
            print('skip', arc, e, flush=True)
            prog('extract')
            continue
        for name, off, size in idx:
            key = name.lower()
            stem, ext = os.path.splitext(key)
            if ext not in ('.tga', '.dds') or '\\' in key or '/' in key or key in seen or stem not in stems:
                continue
            seen.add(key)
            with open(os.path.join(src_dir, key), 'wb') as f:
                f.write(read_entry(p, off, size))
        prog('extract')
    return seen


def monitor_fix(data_dir, out_path):
    raw = None
    for arc in ('always.dat', 'Always2.dat'):        # later archive wins, like the game
        p = os.path.join(data_dir, arc)
        if not os.path.exists(p):
            continue
        for name, off, size in mix_index(p):
            if name.lower() == 'mgwep_ag_2.w3d':
                raw = read_entry(p, off, size)
    if raw is None:
        raise SystemExit('mgwep_ag_2.w3d not found in always.dat / Always2.dat')
    out = hd_monitor.build(raw)
    with open(out_path + '.tmp', 'wb') as f:
        f.write(out)
    os.replace(out_path + '.tmp', out_path)


# ---------------------------------------------------------------- texture helpers

def source_file(src_dir, stem):
    for ext in ('.dds', '.tga'):
        p = os.path.join(src_dir, stem + ext)
        if os.path.exists(p):
            return p
    return None


def load_src(src_dir, stem):
    return np.asarray(Image.open(source_file(src_dir, stem)).convert('RGBA'))


def alpha_kind(a):
    if a.min() >= 250:
        return 'opaque'
    mid = np.count_nonzero((a > 12) & (a < 243)) / a.size
    return 'cutout' if mid < 0.04 else 'blend'


def pad_for(w, h):
    return max(4, min(16, w // 4, h // 4))


def context_pad(w, h):
    return max(16, (192 - min(w, h) + 1) // 2)


MIN_IN = 32     # smaller upscaler inputs come out black (and can lose the Vulkan device): more wrap context


def pads(kind, w, h):
    """(pad y, pad x) of the wrap-padded upscaler input."""
    p = pad_for(w, h) if kind == 'pack' else context_pad(w, h)
    return max(p, -(-(MIN_IN - h) // 2)), max(p, -(-(MIN_IN - w) // 2))


def pot(v):
    return 1 << int(np.ceil(np.log2(v) - 0.01))


def match_tone(up, src):
    """Make the upscale's box-filtered average equal the source, per channel (bicubic-upsampled difference)."""
    up = up.astype(np.float32)
    sh, sw = src.shape[:2]
    oh, ow = up.shape[:2]
    out = np.empty_like(up)
    for c in range(up.shape[2]):
        down = np.asarray(Image.fromarray(up[..., c], 'F').resize((sw, sh), Image.BOX))
        diff = Image.fromarray(src[..., c].astype(np.float32) - down, 'F').resize((ow, oh), Image.BICUBIC)
        out[..., c] = up[..., c] + np.asarray(diff)
    return np.clip(out + 0.5, 0, 255).astype(np.uint8)


def bicubic_alpha(src, ow, oh, cutout):
    a = np.asarray(Image.fromarray(src[..., 3]).resize((ow, oh), Image.BICUBIC))
    return np.where(a >= 128, 255, 0).astype(np.uint8) if cutout else a


def fit(img):
    w, h = img.size
    if max(w, h) > MAX_OUT:
        f = MAX_OUT / max(w, h)
        img = img.resize((int(w * f), int(h * f)), Image.LANCZOS)
    return img


def lum(a):
    return a[..., :3].astype(np.float32) @ np.array([.299, .587, .114], np.float32)


def rough(a):
    x = lum(a)
    return np.abs(np.diff(x, axis=0)).mean() + np.abs(np.diff(x, axis=1)).mean()


def is_bad_output(src_png, out_png):
    """ncnn-vulkan occasionally returns an all-black image (GPU contention); detect those."""
    try:
        u = np.asarray(Image.open(out_png).convert('L'))
    except Exception:
        return True
    if u.max() >= 5:
        return False
    return np.asarray(Image.open(src_png).convert('L')).max() > 20


def model_for(recipe, stem):
    """Model class of a texture: lsdir (natural and rough surfaces), blend (walls, concrete) or x4plus (all others)."""
    if stem in recipe.get('lsdir', ()):
        return 'lsdir'
    if stem in recipe.get('lsdir_blend', ()):
        return 'blend'
    return 'x4plus'


def missing_models(models_dir):
    return [n + e for n in (X4PLUS, LSDIR, UI_NET) for e in ('.param', '.bin')
            if not os.path.exists(os.path.join(models_dir, n + e))]


def esrgan_cmd(inp, dst_dir, net, extra, fmt='png'):
    models = os.path.join(os.path.dirname(ESRGAN or ''), 'models')
    return [ESRGAN, '-i', inp, '-o', dst_dir, '-n', net, '-s', '4', '-m', models, '-f', fmt] + extra


def esrgan(src_dir, dst_dir, args, log, tick=None, retries=3, checker=None, net=X4PLUS, fmt='png'):
    """Upscales every PNG of src_dir into dst_dir with the network net. Black or missing outputs are retried one image per
    run with safe settings (one bad image can make the Vulkan device fail for the rest of its run). fmt: format of the
    outputs, png or jpg. checker: thread or process pool that looks for the black ones."""
    os.makedirs(dst_dir, exist_ok=True)
    names = sorted(f for f in os.listdir(src_dir) if f.endswith('.png'))
    out = lambda f: os.path.join(dst_dir, f'{f[:-4]}.{fmt}')
    done = lambda: sum(os.path.exists(out(f)) for f in names)

    def once(files, extra):
        if len(files) == len(names):
            inp = src_dir
        else:                       # the upscaler's directory mode takes the whole folder: stage the rest
            inp = src_dir + '_todo'
            shutil.rmtree(inp, ignore_errors=True)
            os.makedirs(inp)
            for f in files:
                shutil.copy2(os.path.join(src_dir, f), os.path.join(inp, f))
        cmd = esrgan_cmd(inp, dst_dir, net, extra, fmt)
        with open(log, 'ab') as lf:
            p = subprocess.Popen(cmd, cwd=os.path.dirname(ESRGAN), stdin=subprocess.DEVNULL, stdout=lf,
                                 stderr=lf, creationflags=NO_WINDOW if os.name == 'nt' else 0)
            seen = done()
            while p.poll() is None:
                time.sleep(0.25)
                n = done()
                if tick and n > seen:
                    tick(n - seen)
                seen = n
        if inp != src_dir:
            shutil.rmtree(inp, ignore_errors=True)
        outs = [f for f in files if os.path.exists(out(f))]
        check = lambda f: is_bad_output(os.path.join(src_dir, f), out(f))
        bad = [f for f, b in zip(outs, (checker.map(check, outs) if checker else map(check, outs))) if b]
        for f in bad:
            os.remove(out(f))
        if tick and bad:
            tick(-len(bad))

    todo = [f for f in names if not os.path.exists(out(f))]
    if todo:
        once(todo, args)
    for attempt in range(retries):
        todo = [f for f in names if not os.path.exists(out(f))]
        if not todo:
            break
        print(f'upscale: {len(todo)} missing or black outputs, retrying one by one with safe settings', flush=True)
        for f in todo:
            once([f], SAFE_ARGS)
    return [f[:-4] for f in names if not os.path.exists(out(f))]


def gpu_check(work):
    """Runs the upscaler on a small generated image: False if there is no usable Vulkan device."""
    if not ESRGAN or not os.path.exists(os.path.join(os.path.dirname(ESRGAN), 'models', X4PLUS + '.bin')):
        print('upscaler not found next to make_hd.py', flush=True)
        return False
    d_in, d_out = os.path.join(work, 'probe_in'), os.path.join(work, 'probe_out')
    for d in (d_in, d_out):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
    y, x = np.mgrid[0:32, 0:32]
    img = np.dstack([x * 8, y * 8, ((x // 4 + y // 4) % 2) * 255]).astype(np.uint8)
    Image.fromarray(img, 'RGB').save(os.path.join(d_in, 'probe.png'))
    try:
        missing = esrgan(d_in, d_out, ['-j', '1:1:1'], os.path.join(work, 'esrgan.log'), retries=0)
    except OSError as e:
        print('upscaler failed to start:', e, flush=True)
        return False
    ok = not missing and Image.open(os.path.join(d_out, 'probe.png')).size == (128, 128)
    for d in (d_in, d_out):
        shutil.rmtree(d, ignore_errors=True)
    return ok


def compress_format(recipe, stem, levels):
    """texconv format of a finished texture: BC3 with an alpha channel (levels made by hd_mips), else BC7 for the painted
    classes (hd_recipe.json bc7) and BC1 for all others."""
    if levels:
        return 'BC3_UNORM'
    return 'BC7_UNORM' if stem in recipe.get('bc7', ()) else 'BC1_UNORM'


def texconv(files, out_dir, levels, fmt='BC1_UNORM'):
    """levels: 0 = opaque PNGs, texconv makes the levels (fmt BC1_UNORM or BC7_UNORM); otherwise DDS files that have them
    (hd_mips.save, BC3). BC7 has no DX9 FourCC: it gets the DX10 header, which the game reads since version 9."""
    if levels:
        return hd_mips.compress(TEXCONV, files, out_dir, levels, NO_WINDOW)
    header = '-dx10' if fmt == 'BC7_UNORM' else '-dx9'
    cmd = [TEXCONV, '-nologo', '-y', header, '-f', fmt, '-m', '0', '-if', 'FANT', '-o', out_dir]
    r = run(cmd + ['--'] + files, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if r.returncode:
        raise RuntimeError('texconv failed: ' + r.stderr.decode('latin-1', 'replace')[-500:])


# ---------------------------------------------------------------- material maps

def material_hints(data_dir, stems):
    """{stem: category} by neighbouring usage (hd_materials.neighbour_hints) of the wanted stems: the textures of every
    mesh of the .w3d files in the game's archives (always*.dat and the maps). A few seconds' read, no decoding; an archive
    that cannot be read is left out, and any other failure costs only the hints ({}), never the maps."""
    t0 = time.time()
    meshes = []
    try:
        for arc in archives(data_dir):
            p = os.path.join(data_dir, arc)
            try:
                idx = mix_index(p)
            except (ValueError, OSError, struct.error):
                continue
            with open(p, 'rb') as f:
                for name, off, size in idx:
                    if name.lower().endswith('.w3d'):
                        f.seek(off)
                        meshes += hd_materials.mesh_textures(f.read(size))
        hints = hd_materials.neighbour_hints(meshes, stems)
    except Exception as e:      # noqa: BLE001
        print('WARNING: material categories by neighbouring usage not found:', type(e).__name__, e, flush=True)
        return {}
    print(f'make_hd: {len(hints)} material categories by neighbouring usage ({len(meshes)} meshes), '
          f'{time.time() - t0:.1f} s', flush=True)
    return hints


def normals_dir(mat_dir):
    """<HD folder>/normals beside <HD folder>/materials."""
    return os.path.join(os.path.dirname(os.path.abspath(mat_dir)), 'normals')


def normal(im, stem, nrm_dir, stat_dir, category, hf=None):
    """The height and normal map of one texture (hd_height.py; hf: its height field, if already made) and its stats in
    <stat_dir>/<stem>.json. A flat category writes no map (and removes one of an older category)."""
    arr, stats = hd_height.analyse(im, stem, category, hf)
    os.makedirs(nrm_dir, exist_ok=True)
    os.makedirs(stat_dir, exist_ok=True)
    png = os.path.join(nrm_dir, stem + '_nrm.png')
    if arr is None:
        if os.path.exists(png):
            os.remove(png)
    else:
        tmp = os.path.join(nrm_dir, stem + '_nrm.tmp.png')
        Image.fromarray(arr, 'RGBA').save(tmp)
        os.replace(tmp, png)
        stats['size'] = [arr.shape[1], arr.shape[0]]
    with open(os.path.join(stat_dir, stem + '.json'), 'w') as f:
        json.dump(stats, f)


def material(im, stem, mat_dir, stat_dir, kind, source, hint=None):
    """The material map of one texture, its height and normal map (normals_dir, stats in <stat_dir>_nrm), then its stats
    in <stat_dir>/<stem>.json (last: a resumed run takes the texture as done). A failed normal map costs only that map."""
    # the height field once, for the roughness (cavities, crests) and the normal map; a failed one costs only both uses
    hf = None
    category = hd_materials.classify_name(stem, hint)[0]
    if hd_height.DEPTH_CM.get(category, 0.0) > 0.0:
        try:
            hf = hd_height.picture_height(im, category)
        except Exception as e:      # noqa: BLE001
            print('WARNING: no height field for', stem, type(e).__name__, e, flush=True)
    arr, stats = hd_materials.analyse(im, stem, hint, hf)
    tmp = os.path.join(mat_dir, stem + '_mat.tmp.png')
    size = hd_materials.write_png(arr, MAT_SIZE, tmp)
    os.replace(tmp, os.path.join(mat_dir, stem + '_mat.png'))
    try:
        normal(im, stem, normals_dir(mat_dir), stat_dir + '_nrm', stats['category'], hf)
    except Exception as e:      # noqa: BLE001
        print('WARNING: no normal map for', stem, type(e).__name__, e, flush=True)
    stats.update(source=source, kind=kind, size=list(size), mtime=0)
    with open(os.path.join(stat_dir, stem + '.json'), 'w') as f:
        json.dump(stats, f)


# ---------------------------------------------------------------- GAN jobs

def prepare(kind, stem, src, d_rgb, d_alpha):
    h, w = src.shape[:2]
    py, px = pads(kind, w, h)
    if kind == 'pack':
        padded = np.pad(src, ((py, py), (px, px), (0, 0)), mode='wrap')
        Image.fromarray(padded[..., :3], 'RGB').save(os.path.join(d_rgb, stem + '.png'))
        if alpha_kind(src[..., 3]) == 'cutout':
            a = padded[..., 3]
            Image.fromarray(np.stack([a, a, a], -1), 'RGB').save(os.path.join(d_alpha, stem + '.png'))
    else:
        Image.fromarray(np.pad(src[..., :3], ((py, py), (px, px), (0, 0)), mode='wrap')).save(os.path.join(d_rgb, stem + '.png'))


def load_upscale(f, f2):
    """The upscaler's RGB picture; with f2 (blend class) the per-pixel average of both networks'. None if one is missing."""
    if not os.path.exists(f) or (f2 and not os.path.exists(f2)):
        return None
    up = np.asarray(Image.open(f).convert('RGB'))
    if not f2:
        return up
    up2 = np.asarray(Image.open(f2).convert('RGB'))
    return ((up.astype(np.uint16) + up2 + 1) // 2).astype(np.uint8)


def finish(kind, stem, src, u_rgb, u_alpha, u_rgb2=None):
    """RGBA result at full resolution, or None if the upscale is missing. u_rgb2: the second network's pictures (blend)."""
    h, w = src.shape[:2]
    ow, oh = w * SCALE, h * SCALE
    up_full = load_upscale(os.path.join(u_rgb, stem + '.png'), u_rgb2 and os.path.join(u_rgb2, stem + '.png'))
    if up_full is None:
        return None
    ak = alpha_kind(src[..., 3])
    py, px = (p * SCALE for p in pads(kind, w, h))
    if kind == 'pack':
        rgb = match_tone(up_full[py:py + oh, px:px + ow], src[..., :3])
        if ak == 'opaque':
            a = np.full((oh, ow), 255, np.uint8)
        elif ak == 'blend':
            a = bicubic_alpha(src, ow, oh, False)
        else:
            fa = os.path.join(u_alpha, stem + '.png')
            if not os.path.exists(fa):
                return None
            a = np.asarray(Image.open(fa).convert('L'))[py:py + oh, px:px + ow]
            a = np.where(a >= 128, 255, 0).astype(np.uint8)
        return fit(Image.fromarray(np.dstack([rgb, a]), 'RGBA'))
    gan = match_tone(up_full[py:py + oh, px:px + ow], src[..., :3])
    if kind == 'redo':
        a = np.full((oh, ow), 255, np.uint8) if ak == 'opaque' else bicubic_alpha(src, ow, oh, ak == 'cutout')
        img = Image.fromarray(np.dstack([gan, a]), 'RGBA')
        size = fit(Image.new('L', (ow, oh))).size
        return img if img.size == size else img.resize(size, Image.LANCZOS)
    # extra: where the upscaler only adds noise, mix its picture with a plain sharp upscale
    im = Image.fromarray(src, 'RGBA')
    plain = im.convert('RGB').resize((ow, oh), Image.LANCZOS).filter(ImageFilter.UnsharpMask(3, 90, 2))
    noise = rough(gan) / max(rough(np.asarray(plain)), 1e-3)
    k = float(np.clip((2.4 - noise) / 1.4, 0.25, 1.0))
    rgb = gan * k + np.asarray(plain).astype(np.float32) * (1 - k)
    al = bicubic_alpha(src, ow, oh, ak == 'cutout')
    o = Image.fromarray(np.dstack([np.clip(rgb + 0.5, 0, 255).astype(np.uint8), al]), 'RGBA')
    size = (min(pot(w) * 4, MAX_OUT), min(pot(h) * 4, MAX_OUT))
    return o if o.size == size else o.resize(size, Image.LANCZOS)


def gan_jobs(recipe, only):
    hd, mats = recipe['hd'], recipe['materials']
    jobs = []
    for stem in sorted(set(hd) | set(mats)):
        if only and stem not in only:
            continue
        if hd.get(stem) == 'pack' or mats.get(stem) == 'hd':
            jobs.append(('pack', stem))
        if hd.get(stem) in ('redo', 'extra'):
            jobs.append((hd[stem], stem))
    return jobs


def job_done(kind, stem, recipe, hd_dir, stat_dir):
    need_dds = recipe['hd'].get(stem) == kind
    need_mat = kind == 'pack' and recipe['materials'].get(stem) == 'hd'
    return ((not need_dds or os.path.exists(os.path.join(hd_dir, stem + '.dds'))) and
            (not need_mat or os.path.exists(os.path.join(stat_dir, stem + '.json'))))



# ---------------------------------------------------------------- worker processes (one task per texture)

def worker_init():
    if os.name == 'nt':
        k32 = ctypes.windll.kernel32
        k32.SetPriorityClass(k32.GetCurrentProcess(), 0x00004000)      # BELOW_NORMAL_PRIORITY_CLASS


def w_alpha_kind(src_dir, stem):
    return alpha_kind(load_src(src_dir, stem)[..., 3])


def w_prepare(kind, stem, src_dir, d_rgb, d_alpha):
    prepare(kind, stem, load_src(src_dir, stem), d_rgb, d_alpha)


def w_finish(kind, stem, src_dir, u_rgb, u_alpha, rgba_dir, mat_dir, stat_dir, want_dds, want_mat, u_rgb2=None,
             hint=None):
    """Returns (stem, picture for texconv or None, its levels as in texconv(), failed)."""
    src = load_src(src_dir, stem)
    img = finish(kind, stem, src, u_rgb, u_alpha, u_rgb2)
    srcname = os.path.basename(source_file(src_dir, stem))
    if img is None:
        if want_mat:            # material from the original instead
            material(Image.fromarray(src, 'RGBA'), stem, mat_dir, stat_dir, 'original', 'original:' + srcname, hint)
        return stem, None, 0, True
    if want_mat:
        material(img, stem, mat_dir, stat_dir, 'hd', 'upscale:' + srcname, hint)
    if not want_dds:
        return stem, None, 0, False
    ak = alpha_kind(src[..., 3])
    if ak != 'opaque':
        dds = os.path.join(rgba_dir, stem + '.dds')
        return stem, dds, hd_mips.save(dds, np.asarray(img), ak == 'cutout'), False
    png = os.path.join(rgba_dir, stem + '.png')
    img.save(png)
    return stem, png, 0, False


def w_fx(task, src_dir, out_dir, tc):
    hd_fx.SRC_DIR, hd_fx.OUT_DIR, hd_fx.TEXCONV, hd_fx.CREATIONFLAGS = src_dir, out_dir, tc, NO_WINDOW
    if task == 'e_master01':
        return [hd_fx.build()]
    if task == 'flares':
        return hd_fx.build_ion_flares()
    return hd_fx.build_all_fx({task})


def w_material_remake(stem, kind, hd_dir, src_dir, mat_dir, stat_dir, hint=None):
    """The material map of one texture again: from the installed HD texture (kind 'hd'), else from the original. True when
    made; on False the old map stays."""
    if kind == 'hd':
        p = os.path.join(hd_dir, stem + '.dds')
        try:
            if os.path.exists(p):
                material(hd_materials.load(p), stem, mat_dir, stat_dir, 'hd', 'installed:' + stem + '.dds', hint)
                return True
        except Exception:       # noqa: BLE001  (not a picture: try the original)
            pass
    p = source_file(src_dir, stem)
    if p:
        try:
            material(hd_materials.load(p), stem, mat_dir, stat_dir, 'original', 'original:' + os.path.basename(p), hint)
            return True
        except Exception:       # noqa: BLE001
            pass
    return False


def w_material_orig(stem, src_dir, mat_dir, stat_dir, hint=None):
    p = source_file(src_dir, stem)
    if p:
        material(hd_materials.load(p), stem, mat_dir, stat_dir, 'original', 'original:' + os.path.basename(p), hint)
    return []


def free_memory():
    if os.name != 'nt':
        return None

    class MS(ctypes.Structure):
        _fields_ = [('len', ctypes.c_ulong), ('load', ctypes.c_ulong)] + \
                   [(n, ctypes.c_ulonglong) for n in ('total', 'avail', 'tpage', 'apage', 'tvirt', 'avirt', 'aext')]
    m = MS()
    m.len = ctypes.sizeof(MS)
    return m.avail if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)) else None


def make_pool():
    n = min((os.cpu_count() or 2) - 1, MAX_WORKERS)
    mem = free_memory()
    if mem:
        n = min(n, int(mem // WORKER_MEM))
    n = max(1, n)
    ctx = multiprocessing.get_context('spawn')
    w = os.path.join(os.path.dirname(sys.executable), 'pythonw.exe')
    if os.name == 'nt' and os.path.exists(w):
        ctx.set_executable(w)       # workers without a console window
    return concurrent.futures.ProcessPoolExecutor(n, mp_context=ctx, initializer=worker_init), n


def results(futs):
    """Results of a list of futures; a crashed worker raises (BrokenProcessPool) instead of hanging."""
    return [f.result() for f in futs]


def plan_chunks(todo, recipe, kinds):
    """[(kind, tile128, model, stems)]: one upscaler setting and model per chunk; cutouts together (fewer alpha runs)."""
    tile128 = set(recipe.get('tile128', ()))
    groups = {}
    for kind, s in todo:
        groups.setdefault((kind, kind == 'pack' and s in tile128, model_for(recipe, s)), []).append(s)
    chunks = []
    for (kind, t128, model), stems in groups.items():
        stems.sort(key=lambda s: (kinds.get(s) != 'cutout', s))
        chunks += [(kind, t128, model, stems[i:i + CHUNK]) for i in range(0, len(stems), CHUNK)]
    return chunks


def run_gan(todo, recipe, src_dir, work, hd_dir, mat_dir, stat_dir, prog, pool, hints=None):
    """GPU and CPU overlap: while the upscaler works on chunk n, the workers finish chunk n-1 and prepare n+1.
    One upscaler process at a time; at most IN_FLIGHT chunks in the work folder."""
    gan = os.path.join(work, 'gan')
    shutil.rmtree(gan, ignore_errors=True)
    packs = [s for k, s in todo if k == 'pack']
    kinds = dict(zip(packs, results([pool.submit(w_alpha_kind, src_dir, s) for s in packs])))
    chunks = plan_chunks(todo, recipe, kinds)
    failed, errors = [], []
    slots = threading.Semaphore(IN_FLIGHT)
    fin_q = queue.Queue()
    log = os.path.join(work, 'esrgan.log')
    checker = concurrent.futures.ThreadPoolExecutor(8)
    tconv = concurrent.futures.ThreadPoolExecutor(4)

    def dirs(i):
        return {n: os.path.join(gan, str(i), n) for n in ('in', 'in_a', 'up', 'up2', 'up_a', 'rgba', 'dds')}

    def prep(i):
        while not slots.acquire(timeout=1):
            if errors:
                raise errors[0]
        kind, t128, model, stems = chunks[i]
        d = dirs(i)
        for p in d.values():
            os.makedirs(p)
        return [pool.submit(w_prepare, kind, s, src_dir, d['in'], d['in_a']) for s in stems]

    def finisher():
        while True:
            i = fin_q.get()
            if i is None:
                return
            try:
                kind, t128, model, stems = chunks[i]
                d = dirs(i)
                futs = [pool.submit(w_finish, kind, s, src_dir, d['up'], d['up_a'], d['rgba'], mat_dir, stat_dir,
                                    recipe['hd'].get(s) == kind, kind == 'pack' and recipe['materials'].get(s) == 'hd',
                                    d['up2'] if len(MODELS[model]) > 1 else None, (hints or {}).get(s))
                        for s in stems]
                batches = {}
                for f in futs:
                    stem, picture, levels, bad = f.result()
                    prog('finish ' + kind, 0.5)
                    if bad:
                        failed.append(stem)
                    elif picture:
                        batches.setdefault((levels, compress_format(recipe, stem, levels)), []).append(picture)
                results([tconv.submit(texconv, files[j:j + 16], d['dds'], levels, fmt)
                         for (levels, fmt), files in batches.items() for j in range(0, len(files), 16)])
                for f in os.listdir(d['dds']):
                    os.replace(os.path.join(d['dds'], f), os.path.join(hd_dir, f.lower()))
                shutil.rmtree(os.path.join(gan, str(i)), ignore_errors=True)
            except BaseException as e:
                errors.append(e)
            finally:
                slots.release()

    th = threading.Thread(target=finisher, daemon=True)
    th.start()
    try:
        pending = {0: prep(0)} if chunks else {}
        for i, (kind, t128, model, stems) in enumerate(chunks):
            results(pending.pop(i))
            if i + 1 < len(chunks):
                pending[i + 1] = prep(i + 1)
            if errors:
                raise errors[0]
            d = dirs(i)
            nets = MODELS[model]
            tick = lambda n: prog('upscale ' + kind, n * 0.5 / len(nets))
            for net, up in zip(nets, (d['up'], d['up2'])):
                esrgan(d['in'], up, SAFE_ARGS if t128 else ESRGAN_ARGS[kind], log, tick, checker=checker, net=net)
            if os.listdir(d['in_a']):       # alpha masks always with realesrgan-x4plus (clean cutout edges)
                esrgan(d['in_a'], d['up_a'], ESRGAN_ARGS[kind], log, checker=checker)
            fin_q.put(i)
        fin_q.put(None)
        while th.is_alive():
            th.join(1)
        if errors:
            raise errors[0]
    finally:
        fin_q.put(None)
        checker.shutdown()
        tconv.shutdown()
    return failed


def side_tasks(pool, limit, fx, orig, src_dir, work, hd_dir, mat_dir, stat_dir, prog, hints=None):
    """Effect textures and the material maps of the textures without an HD source (CPU only)."""
    fx_dir = os.path.join(work, 'fx')
    os.makedirs(fx_dir, exist_ok=True)
    fx_todo = [s for s in fx if not os.path.exists(os.path.join(hd_dir, s + '.dds'))]
    prog('effects', len(fx) - len(fx_todo))
    flares = [s for s in fx_todo if s.startswith('19_bmflare')]
    tasks = [('e_master01', ['e_master01'])] if 'e_master01' in fx_todo else []
    tasks += [('flares', flares)] if flares else []
    tasks += [(s, [s]) for s in fx_todo if s != 'e_master01' and s not in flares]
    todo_m = [s for s in orig if not os.path.exists(os.path.join(stat_dir, s + '.json'))]
    prog('materials', len(orig) - len(todo_m))

    gate = threading.Semaphore(limit)       # leave workers free for the upscaler's chunks
    futs = []

    def callback(names, stage):
        def cb(f):
            gate.release()
            if f.exception() is None:
                for p in f.result():
                    s = os.path.splitext(os.path.basename(p))[0].lower()
                    if s in fx_todo:
                        os.replace(p, os.path.join(hd_dir, s + '.dds'))
                prog(stage, len(names))
        return cb

    def feeder():
        try:
            for fn, args, names, stage in [(w_fx, (t, src_dir, fx_dir, TEXCONV), n, 'effects') for t, n in tasks] +                                           [(w_material_orig, (s, src_dir, mat_dir, stat_dir, (hints or {}).get(s)), [s], 'materials')
                                            for s in todo_m]:
                gate.acquire()
                f = pool.submit(fn, *args)
                futs.append(f)
                f.add_done_callback(callback(names, stage))
        except Exception as e:          # broken pool: reported by main through the futures / run_gan
            futs.append(e)
    th = threading.Thread(target=feeder, daemon=True)
    th.start()
    return th, futs


# ---------------------------------------------------------------- repair

def made_version(hd_dir, recipe):
    """Version of the generator that made the textures in hd_dir; without a stamp it was 1. None = there are none."""
    try:
        with open(os.path.join(hd_dir, 'version.txt')) as f:
            return int(f.read())
    except (OSError, ValueError):
        return 1 if any(os.path.exists(os.path.join(hd_dir, s + '.dds')) for s in recipe['hd']) else None


def detail_tiles(hd_dir):
    """The close-range detail tiles (build_detail.py) in <hd_dir>/detail, unless they are up to date. Procedural, no game
    data and no GPU: a second or so. A failure only costs the detail (the renderer leaves the ground as before)."""
    out = os.path.join(hd_dir, 'detail')
    try:
        if not build_detail.is_current(out):
            build_detail.build(out)
            print('make_hd: detail tiles written to', out, flush=True)
    except Exception as e:      # noqa: BLE001
        print('WARNING: detail tiles not made:', type(e).__name__, e, flush=True)


def is_complete(hd_dir, recipe, hud=True, normals=True):
    """Every file of the set is there; hud=False leaves the HUD pictures out (make_hud makes them on their own), normals=False
    the normal maps (the material remake makes them, so a set of an older version is complete enough to be remade)."""
    want = [s + '.dds' for s in recipe['hd']] + [f'materials/{s}_mat.png' for s in recipe['materials']]
    want += [f'detail/{n}.png' for n in build_detail.TILES]
    if normals:
        want.append('normals/normals.txt')
    return (all(os.path.exists(os.path.join(hd_dir, f)) for f in want + ['materials/materials.txt', 'materials/materials.json'])
            and (not hud or hud_done(hd_dir, recipe)))


def write_version(hd_dir):
    with open(os.path.join(hd_dir, 'version.txt'), 'w') as f:
        f.write(f'{VERSION}\n')


def repair(hd_dir, recipe, listed, prog):
    """Returns (textures repaired, names that failed). A texture that fails stays as it was."""
    t0 = time.time()
    names = [f for f in sorted(os.listdir(hd_dir)) if f.lower().endswith('.dds') and (not listed or f[:-4].lower() in recipe['hd'])]
    prog.total = max(1, len(names))
    work = os.path.join(hd_dir, '_repair')              # same drive: each finished file is moved into place in one step
    shutil.rmtree(work, ignore_errors=True)
    made = os.path.join(work, 'made')
    os.makedirs(made)
    failed, batches, count = [], {}, 0
    pool, n = make_pool()
    try:
        # effect textures are never cutouts; None = look at the alpha
        futs = [(f, pool.submit(hd_mips.repair_make, os.path.join(hd_dir, f), work,
                                False if recipe['hd'].get(f[:-4].lower()) == 'fx' else None)) for f in names]
        for f, fut in futs:
            try:
                levels = fut.result()
            except Exception as e:
                print('repair:', f, type(e).__name__, e, flush=True)
                failed.append(f)
                levels = 0
            if levels:
                batches.setdefault(levels, []).append(f)
            else:
                prog('repair')

        def compress(files, levels):
            bad = []
            try:
                texconv([os.path.join(work, f) for f in files], made, levels)
            except Exception as e:
                print('repair:', e, flush=True)
            for f in files:
                try:
                    hd_mips.repair_put(os.path.join(hd_dir, f), os.path.join(made, f))
                except Exception as e:
                    print('repair:', f, type(e).__name__, e, flush=True)
                    bad.append(f)
            return bad
        with concurrent.futures.ThreadPoolExecutor(max(1, min(8, n))) as tp:
            parts = [(files[i:i + 4], levels) for levels, files in batches.items() for i in range(0, len(files), 4)]
            for (files, levels), fut in [(p, tp.submit(compress, *p)) for p in parts]:
                bad = fut.result()
                failed += bad
                count += len(files) - len(bad)
                prog('repair', len(files))
    finally:
        pool.shutdown()
        shutil.rmtree(work, ignore_errors=True)
    print(f'make_hd: repaired {count} of {len(names)} HD textures, {len(failed)} failed, {time.time() - t0:.0f} s', flush=True)
    return count, failed


def write_materials_index(mat_dir, manifest):
    """materials.json and materials.txt (what the game reads) of a {stem: stats} manifest."""
    with open(os.path.join(mat_dir, 'materials.json.tmp'), 'w') as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
    with open(os.path.join(mat_dir, 'materials.txt.tmp'), 'w', newline='\n') as f:
        f.write('# stem<TAB>roughness<TAB>metalness<TAB>ao<TAB>category<TAB>skin<TAB>glass  (hd_materials.py; averages of '
                '<stem>_mat.png)\n')
        for stem in sorted(manifest):
            s = manifest[stem]
            # skin: share of skin texels (the map's alpha, HD version 12), glass: share of glass texels (the alpha of the
            # other maps, HD version 22); 0 for an entry kept from an older map
            f.write('%s\t%.3f\t%.3f\t%.3f\t%s\t%.3f\t%.3f\n' % (stem, s['roughness'], s['metalness'], s['ao'], s['category'],
                                                          s.get('skin', 0.0), s.get('glass', 0.0)))
    for name in ('materials.json', 'materials.txt'):
        os.replace(os.path.join(mat_dir, name + '.tmp'), os.path.join(mat_dir, name))


def collect_stats(stat_dir):
    """{stem: stats} of the <stem>.json files in stat_dir (none: {})."""
    out = {}
    if os.path.isdir(stat_dir):
        for f in sorted(os.listdir(stat_dir)):
            if f.endswith('.json'):
                with open(os.path.join(stat_dir, f)) as fh:
                    out[f[:-5]] = json.load(fh)
    return out


def read_normals_index(nrm_dir):
    """{stem: {depth_cm, relief}} of an existing normals.txt ({} without one)."""
    out = {}
    try:
        with open(os.path.join(nrm_dir, 'normals.txt')) as f:
            for line in f:
                p = line.rstrip('\n').split('\t')
                if len(p) == 3 and not line.startswith('#'):
                    try:
                        out[p[0]] = {'depth_cm': float(p[1]), 'relief': float(p[2])}
                    except ValueError:
                        pass
    except OSError:
        pass
    return out


def write_normals_index(nrm_dir, manifest):
    """normals.txt (what the game reads): the textures of a {stem: stats} manifest that have a relief depth."""
    os.makedirs(nrm_dir, exist_ok=True)
    tmp = os.path.join(nrm_dir, 'normals.txt.tmp')
    with open(tmp, 'w', newline='\n') as f:
        f.write('# stem<TAB>depth_cm<TAB>relief  (hd_height.py; <stem>_nrm.png: RGB normal, A height)\n')
        for stem in sorted(manifest):
            s = manifest[stem]
            if s.get('depth_cm', 0.0) > 0.0:
                f.write('%s\t%.3f\t%.4f\n' % (stem, s['depth_cm'], s.get('relief', 0.0)))
    os.replace(tmp, os.path.join(nrm_dir, 'normals.txt'))


def materials_current(hd_dir, recipe):
    """Whether the material maps in hd_dir are of a version whose maps are the same as this one's."""
    return MATERIALS_SAME_FROM <= (made_version(hd_dir, recipe) or 0) <= VERSION


def remake_materials(hd_dir, recipe, prog):
    """The material maps of a set whose textures are current but whose maps are older (MATERIALS_SAME_FROM): made again
    from the installed HD textures (the upscale compressed, close enough at the analysis size), and from the originals in
    the game's archives where a texture has no HD version. CPU only, no upscaler, no texconv. A map that cannot be made
    keeps its old version (and its line in materials.txt). Returns (made, failed names)."""
    t0 = time.time()
    mat_dir = os.path.join(hd_dir, 'materials')
    data = os.path.dirname(os.path.abspath(hd_dir))
    work = os.path.join(hd_dir, '_materials')
    shutil.rmtree(work, ignore_errors=True)
    src_dir, stat_dir = os.path.join(work, 'src'), os.path.join(work, 'mat')
    os.makedirs(stat_dir)
    os.makedirs(mat_dir, exist_ok=True)
    mats = recipe['materials']
    need_orig = {s for s, k in mats.items() if k != 'hd' or not os.path.exists(os.path.join(hd_dir, s + '.dds'))}
    arcs = archives(data) if need_orig and os.path.exists(os.path.join(data, 'always.dat')) else []
    prog.total = max(1, len(arcs) + len(mats))
    failed, made = [], 0
    hints = material_hints(data, mats) if os.path.exists(os.path.join(data, 'always.dat')) else {}
    try:
        if arcs:
            extract(data, src_dir, need_orig, prog)
        pool, n = make_pool()
        try:
            futs = [(s, pool.submit(w_material_remake, s, mats[s], hd_dir, src_dir, mat_dir, stat_dir, hints.get(s)))
                    for s in sorted(mats)]
            for s, fut in futs:
                if fut.result():
                    made += 1
                else:
                    failed.append(s)
                prog('materials')
        finally:
            pool.shutdown()
        if made:
            try:
                with open(os.path.join(mat_dir, 'materials.json')) as f:
                    manifest = json.load(f)
                if not isinstance(manifest, dict):
                    manifest = {}
            except (OSError, ValueError):
                manifest = {}
            manifest.update(collect_stats(stat_dir))
            write_materials_index(mat_dir, manifest)
        # normals: the old lines of the maps that were not made again, the new ones over them (always written, so the
        # set is complete also when no map could be made)
        nrm = read_normals_index(normals_dir(mat_dir))
        nrm.update(collect_stats(stat_dir + '_nrm'))
        write_normals_index(normals_dir(mat_dir), nrm)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print(f'make_hd: material maps made again: {made} of {len(mats)}, {len(failed)} kept as they were, '
          f'{time.time() - t0:.0f} s', flush=True)
    return made, failed


def textures_current(hd_dir, recipe):
    """Whether the textures in hd_dir are of a version whose textures are the same as this one's."""
    return TEXTURES_SAME_FROM <= (made_version(hd_dir, recipe) or 0) <= VERSION


def make_meshes(game, level, prog):
    """Smooth vehicle meshes (hd_meshes.py) into <game>/Data/HD/meshes; True when done. No GPU needed. A failure costs
    only the meshes: the game then loads the original models (an interrupted run leaves none it would load)."""
    if not level:
        return True

    def progress(done, total):
        prog.total = max(1, total)
        prog.set(done, 'meshes')
    try:
        rep = hd_meshes.make(game, os.path.join(game, 'Data', 'HD', 'meshes'), level, progress=progress)
    except Exception as e:      # noqa: BLE001
        print('WARNING: smooth vehicle meshes not made:', type(e).__name__, e, flush=True)
        return False
    files = sum(1 for f in rep['files'].values() if f['written'])
    skipped = ', '.join(f'{n} {k}' for k, n in sorted(rep['skipped'].items())) or 'none'
    print(f'make_hd: smooth meshes level {level}: {files} files, {rep["meshes_changed"]} meshes changed, skipped: {skipped}; '
          f'{rep["bytes"] / 1e6:.1f} MB, {rep["seconds"]:.1f} s', flush=True)
    return True


def repair_set(hd_dir, recipe, listed, prog, meshes=0):
    """Exit code. The stamp is for complete sets only: the setup takes a set with a stamp for complete. Textures that are
    current already (textures_current) are left as they are: only the detail tiles, the meshes and the stamp."""
    if not os.path.isdir(hd_dir):
        print('ERROR: no folder ' + hd_dir, flush=True)
        return 1
    current = textures_current(hd_dir, recipe)
    if not current and not TEXCONV:
        print('ERROR: texconv.exe not found next to make_hd.py', flush=True)
        return 1
    detail_tiles(hd_dir)
    if not current:
        failed = repair(hd_dir, recipe, listed, prog)[1]
        if failed:
            print('ERROR: these HD textures could not be repaired and stay as they were:', ' '.join(failed), flush=True)
            return 1
    if not materials_current(hd_dir, recipe):
        remake_materials(hd_dir, recipe, Progress(prog.path))
    make_meshes(os.path.dirname(os.path.dirname(os.path.abspath(hd_dir))), meshes, Progress(prog.path))
    data = os.path.dirname(os.path.abspath(hd_dir))
    if (not hud_done(hd_dir, recipe) and is_complete(hd_dir, recipe, hud=False, normals=False)
            and os.path.exists(os.path.join(data, 'always.dat'))):
        # e.g. a version 12 or 13 set: everything but the HUD pictures (a failure keeps the old stamp; the next update tries again)
        make_hud(data, hd_dir, recipe, os.path.join(os.path.dirname(data), '_hd_work'), Progress(prog.path))
    if is_complete(hd_dir, recipe):
        write_version(hd_dir)
    return 0


# ---------------------------------------------------------------- HUD pictures (game option HD HUD)

def hud_path(hd_dir, stem):
    return os.path.join(hd_dir, HUD_DIR, stem + '.dds')


def hud_done(hd_dir, recipe):
    return all(os.path.exists(hud_path(hd_dir, s)) for s in recipe.get('hud', ()))


def hud_pad(w, h):
    """Edge padding of the upscaler input (each side): context for the network at the border, at least MIN_IN in all."""
    return max(8, -(-(MIN_IN - min(w, h)) // 2))


def hud_prepare(stem, src, d):
    """<stem>.png (RGB) and, unless opaque, <stem>_alpha.png (the alpha as a grey picture) for the upscaler. The edge is
    repeated outward: UI art does not tile, so the wrap padding of the world textures would bleed the opposite side in."""
    h, w = src.shape[:2]
    p = hud_pad(w, h)
    padded = np.pad(src, ((p, p), (p, p), (0, 0)), mode='edge')
    Image.fromarray(padded[..., :3], 'RGB').save(os.path.join(d, stem + '.png'))
    if alpha_kind(src[..., 3]) != 'opaque':
        a = padded[..., 3]
        Image.fromarray(np.stack([a, a, a], -1), 'RGB').save(os.path.join(d, stem + '_alpha.png'))


def hud_finish(stem, src, d):
    """RGBA picture at exactly 4x the original (the HUD's pixel coordinates scale with it), or None if an upscale is
    missing. RGB keeps the original's tone; the alpha is the network's, so the rims stay as sharp as the colours."""
    h, w = src.shape[:2]
    p = hud_pad(w, h) * SCALE
    oh, ow = h * SCALE, w * SCALE
    f = os.path.join(d, stem + '.png')
    if not os.path.exists(f):
        return None
    up = np.asarray(Image.open(f).convert('RGB'))[p:p + oh, p:p + ow]
    rgb = match_tone(up, src[..., :3])
    if alpha_kind(src[..., 3]) == 'opaque':
        a = np.full((oh, ow), 255, np.uint8)
    else:
        fa = os.path.join(d, stem + '_alpha.png')
        if not os.path.exists(fa):
            return None
        a = np.asarray(Image.open(fa).convert('L'))[p:p + oh, p:p + ow]
        a = match_tone(a[..., None], src[..., 3:4])[..., 0]
        a[a < 3] = 0                    # no faint veil where the original is clear
    return Image.fromarray(np.dstack([rgb, a]), 'RGBA')


def make_hud(data, hd_dir, recipe, work, prog, gpu_checked=False):
    """The HUD pictures (hd_recipe.json hud) into <hd_dir>/hud: realesrgan-x4plus-anime, BC7 with alpha in a DX10 DDS.
    Returns 0 when all are there, 2 without a usable GPU, 1 on an error. Each file is moved into place in one step; the
    game uses whichever are there (the rest keep the originals)."""
    stems = sorted(s for s in recipe.get('hud', ()) if not os.path.exists(hud_path(hd_dir, s)))
    if not stems:
        return 0
    t0 = time.time()
    if not ESRGAN or not TEXCONV:
        print('HUD pictures skipped: upscaler or texconv not found next to make_hd.py', flush=True)
        return 1
    missing = missing_models(os.path.join(os.path.dirname(ESRGAN), 'models'))
    if missing:
        print('ERROR: upscaler model files missing next to make_hd.py:', ' '.join(missing), flush=True)
        return 1
    hwork = os.path.join(work, 'hud')
    shutil.rmtree(hwork, ignore_errors=True)
    d_src, d_in, d_up, d_png, d_dds = (os.path.join(hwork, n) for n in ('src', 'in', 'up', 'png', 'dds'))
    for p in (d_in, d_up, d_png, d_dds, os.path.join(hd_dir, HUD_DIR)):
        os.makedirs(p, exist_ok=True)
    prog.total = len(archives(data)) + 3
    try:
        extract(data, d_src, set(stems), prog)
        stems = [s for s in stems if source_file(d_src, s)]
        if not stems:
            return 0
        if not gpu_checked and not gpu_check(hwork):
            print('HUD pictures skipped: the upscaler found no usable Vulkan GPU.', flush=True)
            return 2
        srcs = {s: load_src(d_src, s) for s in stems}
        for s, src in srcs.items():
            hud_prepare(s, src, d_in)
        failed = esrgan(d_in, d_up, ['-j', '1:1:1'], os.path.join(hwork, 'esrgan.log'), net=UI_NET)
        prog('hud upscale')
        pngs = []
        for s, src in srcs.items():
            img = hud_finish(s, src, d_up)
            if img is None:
                continue
            png = os.path.join(d_png, s + '.png')
            img.save(png)
            pngs.append(png)
        for i in range(0, len(pngs), 16):
            texconv(pngs[i:i + 16], d_dds, 0, 'BC7_UNORM')
        prog('hud compress')
        made = 0
        for s in stems:
            f = os.path.join(d_dds, s + '.dds')
            if os.path.exists(f):
                os.replace(f, hud_path(hd_dir, s))
                made += 1
        prog('hud')
    except Exception as e:      # noqa: BLE001
        print('ERROR: HUD pictures:', type(e).__name__, e, flush=True)
        return 1
    finally:
        shutil.rmtree(hwork, ignore_errors=True)
    if failed:
        print('WARNING: HUD upscale failed (original kept) for:', ' '.join(sorted(set(failed))), flush=True)
    print(f'make_hd: {made} HD HUD pictures of {len(stems)}, {time.time() - t0:.0f} s', flush=True)
    return 0 if hud_done(hd_dir, recipe) else 1


# ---------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser()
    what = ap.add_mutually_exclusive_group(required=True)
    what.add_argument('--game')
    what.add_argument('--repair', metavar='HD_FOLDER')
    ap.add_argument('--listed', action='store_true', help='with --repair: only textures that this generator makes')
    ap.add_argument('--progress')
    ap.add_argument('--only', help='comma separated stems (testing)')
    ap.add_argument('--keep-work', action='store_true')
    ap.add_argument('--force', action='store_true', help='start over (deletes the work folder)')
    ap.add_argument('--meshes', type=int, choices=(0, 1, 2), default=0,
                    help='smooth vehicle, prop and character meshes at subdivision level 1 or 2 and bevelled buildings '
                         '(level 1: 25 cm, 2: 45 cm; 0: none, the default)')
    ap.add_argument('--no-textures', action='store_true', help='with --game: only the meshes of --meshes')
    a = ap.parse_args()
    t0 = time.time()
    with open(os.path.join(HERE, 'hd_recipe.json')) as f:
        recipe = json.load(f)
    if a.repair:
        return repair_set(os.path.abspath(a.repair), recipe, a.listed, Progress(a.progress), a.meshes)
    game = os.path.abspath(a.game)
    data = os.path.join(game, 'Data')
    if not os.path.exists(os.path.join(data, 'always.dat')):
        print('no Data/always.dat in', game, flush=True)
        return 1
    # The meshes first: they need no GPU, so players whose GPU cannot run the upscaler get them too.
    meshes_ok = make_meshes(game, a.meshes, Progress(a.progress))
    if a.no_textures:
        return 0 if meshes_ok else 1
    only = set(s.strip().lower() for s in a.only.split(',')) if a.only else None
    hd = {k: v for k, v in recipe['hd'].items() if not only or k in only}
    mats = {k: v for k, v in recipe['materials'].items() if not only or k in only}
    work = os.path.join(game, '_hd_work')
    if a.force:
        shutil.rmtree(work, ignore_errors=True)
    # Textures of an older version that only need a repair: that is all for a complete set; otherwise the rest is made below.
    hd_dir = os.path.join(data, 'HD')
    detail_tiles(hd_dir)                        # first: also players whose GPU cannot run the upscaler get them
    marker = os.path.join(work, 'version')      # the textures made with this work folder are of this version
    if (not only and not a.force and not os.path.exists(marker) and textures_current(hd_dir, recipe)
            and is_complete(hd_dir, recipe, hud=False, normals=False) and os.path.exists(os.path.join(data, 'mgwep_ag_2.w3d'))):
        if not materials_current(hd_dir, recipe):
            remake_materials(hd_dir, recipe, Progress(a.progress))  # e.g. version 5: the maps of the new name rules
        rc = make_hud(data, hd_dir, recipe, work, Progress(a.progress))     # e.g. version 12 or 13: only the HUD pictures
        if not a.keep_work:
            shutil.rmtree(work, ignore_errors=True)
        if rc:      # the world set stays as it is (a failed run would make the setup remove it); no new stamp, so
            print('WARNING: HD HUD pictures not made; the game keeps the original HUD', flush=True)   # the next one tries again
            return 0
        write_version(hd_dir)                   # e.g. a complete version 4 set: same textures, new stamp
        print('make_hd: the HD textures are current; nothing else to make', flush=True)
        return 0
    if not TEXCONV:
        print('texconv.exe not found next to make_hd.py', flush=True)
        return 1
    if not only and not os.path.exists(marker) and REPAIR_FROM <= (made_version(hd_dir, recipe) or 0) < VERSION:
        complete = is_complete(hd_dir, recipe) and os.path.exists(os.path.join(data, 'mgwep_ag_2.w3d'))
        rc = repair_set(hd_dir, recipe, True, Progress(a.progress))
        if rc or complete:
            return rc
    os.makedirs(work, exist_ok=True)
    with open(marker, 'w') as f:
        f.write(f'{VERSION}\n')
    src_dir, stat_dir = os.path.join(work, 'src'), os.path.join(work, 'mat')
    mat_dir = os.path.join(hd_dir, 'materials')
    for p in (stat_dir, hd_dir, mat_dir):
        os.makedirs(p, exist_ok=True)

    jobs = gan_jobs(recipe, only)
    fx = sorted(s for s, m in hd.items() if m == 'fx')
    orig = sorted(s for s, m in mats.items() if m == 'original')
    arcs = archives(data)
    prog = Progress(a.progress)
    prog.total = len(arcs) + 1 + len(jobs) + len(fx) + len(orig) + 1

    # 1. original textures
    stems = set(hd) | set(mats)
    if not os.path.exists(os.path.join(src_dir, '_done')):
        extract(data, src_dir, stems, prog)
        open(os.path.join(src_dir, '_done'), 'w').close()
    else:
        prog('extract', len(arcs))
    # 2. monitor repair (no GPU needed)
    monitor_fix(data, os.path.join(data, 'mgwep_ag_2.w3d'))
    prog('monitor')
    # 3. GAN upscales (+ their material maps), effect textures and the other material maps, in parallel
    todo = [(k, s) for k, s in jobs if not job_done(k, s, recipe, hd_dir, stat_dir)]
    prog('upscale', len(jobs) - len(todo))
    missing = todo and ESRGAN and missing_models(os.path.join(os.path.dirname(ESRGAN), 'models'))
    if missing:
        print('ERROR: upscaler model files missing next to make_hd.py:', ' '.join(missing), flush=True)
        return 1
    if todo and not gpu_check(work):
        print('HD textures skipped: the upscaler (Real-ESRGAN ncnn-vulkan) found no usable Vulkan GPU. '
              'The game runs with the original textures; the monitor repair is installed.', flush=True)
        for p in (mat_dir, hd_dir):
            try:
                os.rmdir(p)         # only if empty
            except OSError:
                pass
        if not a.keep_work:
            shutil.rmtree(work, ignore_errors=True)
        return 2
    hints = material_hints(data, mats)
    pool, n = make_pool()
    print(f'make_hd: {n} worker processes', flush=True)
    try:
        th, side = side_tasks(pool, max(1, n // 3) if todo else n, fx, orig, src_dir, work, hd_dir, mat_dir, stat_dir, prog,
                              hints)
        failed = run_gan(todo, recipe, src_dir, work, hd_dir, mat_dir, stat_dir, prog, pool, hints) if todo else []
        th.join()
        for f in side:
            if isinstance(f, Exception):
                raise f
            f.result()
    except concurrent.futures.process.BrokenProcessPool:
        print('ERROR: a worker process ended unexpectedly (out of memory?). Run the HD step again to continue.', flush=True)
        pool.shutdown(wait=False, cancel_futures=True)
        return 1
    except Exception as e:
        print('ERROR:', type(e).__name__, e, flush=True)
        pool.shutdown(wait=False, cancel_futures=True)
        return 1
    pool.shutdown()
    if failed:
        print('WARNING: upscale failed (original texture kept) for:', ' '.join(sorted(set(failed))), flush=True)
    manifest = collect_stats(stat_dir)
    write_materials_index(mat_dir, manifest)
    # a run with --only keeps the lines of the other textures
    nrm = read_normals_index(normals_dir(mat_dir)) if only else {}
    nrm.update(collect_stats(stat_dir + '_nrm'))
    write_normals_index(normals_dir(mat_dir), nrm)
    hud = {'hud': [s for s in recipe.get('hud', ()) if not only or s in only]}
    rc = make_hud(data, hd_dir, hud, work, Progress(a.progress), gpu_checked=bool(todo))
    if rc:
        print('WARNING: HD HUD pictures not complete; the game uses the original HUD where one is missing', flush=True)
    if not only and not rc:     # the setup makes or repairs the textures when this differs from its own version
        write_version(hd_dir)
    prog('done')
    if not a.keep_work:
        shutil.rmtree(work, ignore_errors=True)
    n_dds = sum(1 for f in os.listdir(hd_dir) if f.endswith('.dds'))
    print(f'make_hd: {n_dds} HD textures, {len(manifest)} material maps, {time.time() - t0:.0f} s', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
