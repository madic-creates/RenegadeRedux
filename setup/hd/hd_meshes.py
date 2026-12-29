#!/usr/bin/env python3
"""Smooth vehicle and character meshes for the HD generator (GEO-02, docs/plans/2026-12-27-visual-geometry-improvements.md
Task 2; characters: docs/RHI_DESIGN.md "Smooth characters"): offline subdivision of the round parts of vehicles, props and
characters, made on the player's PC from the player's own files.

make() is what setup/hd/make_hd.py --meshes 1|2 runs: it reads the vehicle, prop and character models (v_*, dsp_*, p_*,
w_rock*, c_*)
from <game>/Data/always.dat and Always2.dat, subdivides their render meshes and writes the changed files to
<game>/Data/HD/meshes/<file>.w3d plus meshes.json, the index the game reads (Code/ww3d2/hdmesh.h). It also bevels the
base buildings (bevel(), docs/RHI_DESIGN.md "Smooth buildings"): the structure files of always.dat (mg<xxx>_*,
mn<xxx>_*), the building shells in the multiplayer terrain files (mp_field.w3d ...) and the buildings of the campaign
levels, picked by shape (campaign_buildings). The terrain files among them are written as overlays (overlay()): only
their bevelled meshes, listed under "overlays"; the game loads the original file and takes those meshes in place of its
own. Nothing of the game's data goes into the repo or the setup.

The command line is the subdivision probe this grew from (docs/geometry-audit.md), kept for measurements:

  python -I setup/hd/hd_meshes.py --game "<game dir>" --out build/subdiv_probe --only "v_*.w3d,rock*.w3d"
  python -I setup/hd/hd_meshes.py --files a.w3d b.w3d --out build/subdiv_probe --levels 2

Per level each triangle becomes four (Loop subdivision):
  - positions are smoothed on the mesh welded by position, so vertices the exporter split at UV seams or
    smoothing groups get the same new position (no cracks);
  - sharp creases (edge midpoint, corner or crease-curve vertex rules) at edges whose dihedral angle exceeds
    --crease-deg, at authored normal splits (smoothing groups), at open and non-manifold edges, and at lone folds
    between flat plates (angular armour; lone_folds, --fold-ratio), found once on the input mesh and kept through
    every level;
  - per-vertex arrays (UVs of every stage, vertex colours DCG/DIG/SCG) are interpolated on the unwelded mesh, so
    UV seams stay boundaries; per-vertex ids take an endpoint's id; per-triangle arrays (surface type, shader and
    texture ids) are carried to the children (four per triangle; fewer in a skin, see below);
  - by default a vertex only moves along its normal (flat parts keep their texture mapping; --full-loop for
    classic Loop);
  - normals are recomputed, smooth inside each smoothing group.
Skipped meshes (reason in report.json, bytes left unchanged): any collision flag in the mesh header (collision and
hit tests stay as they are; with --split-collision such a mesh is kept hidden and gets a render-only copy instead),
meshes the engine sorts with --skip-blended (first pass blends without alpha test, or a static sort level: reason
"blended"; make() always uses it, docs/BENCHMARK.md "Where the 48 ms went") unless at most half of their triangles
blend (blended_share: tyres with a blended hub decal are subdivided; their blended triangles are split only along
edges they share with opaque ones, so a separate hub decal keeps its few triangles and the depth sort stays short),
skins whose hierarchy is not found or that use weighted influences (skins are subdivided in the bind pose; only
edges whose ends follow the same bone are split, since a new vertex can follow one bone only and would stretch an
edge between two bones in motion: docs/BENCHMARK.md "Subdivided skins"; --no-skins leaves every skin as it is,
--skins-only v_*,dsp_*,c_* subdivides skins only in the vehicle, prop and character files, as make() does),
non-normal geometry types (camera aligned, boxes), chunks this probe does not understand, and meshes whose
triangle count would exceed --max-tris. A file in which no mesh changed is not written.
"""
import argparse
import fnmatch
import hashlib
import json
import os
import re
import struct
import sys
import time

import numpy as np

# -------------------------------------------------------------- chunks (as setup/hd/hd_monitor.py)


def chunks(data, off=0, end=None):
    end = len(data) if end is None else end
    while off + 8 <= end:
        t, s = struct.unpack_from('<II', data, off)
        s &= 0x7FFFFFFF
        yield t, off, s
        off += 8 + s


def chunk(typ, body, sub=False):
    return struct.pack('<II', typ, len(body) | (0x80000000 if sub else 0)) + body


def cstr(b):
    return b.split(b'\0')[0].decode('latin-1')


# Chunks that hold sub-chunks (some exporters leave the size's high bit clear on them, so it is not relied on).
CONTAINERS = {0x00, 0x23, 0x24, 0x25, 0x26, 0x2A, 0x2B, 0x30, 0x31, 0x38, 0x48, 0x700, 0x702, 0x705, 0x706}


class Node:
    """One chunk: payload bytes for a leaf, children for a container; the size's high bit is written back as read."""

    def __init__(self, typ, flag, data=None, kids=None):
        self.typ, self.flag, self.data, self.kids = typ, flag, data, kids

    @property
    def sub(self):
        return self.kids is not None

    def bytes(self):
        body = b''.join(k.bytes() for k in self.kids) if self.kids is not None else self.data
        return chunk(self.typ, body, self.flag)


def _well_formed(data, off, end):
    while off + 8 <= end:
        s = struct.unpack_from('<I', data, off + 4)[0] & 0x7FFFFFFF
        off += 8 + s
    return off == end


def parse(data, off=0, end=None):
    end = len(data) if end is None else end
    out = []
    for t, o, s in chunks(data, off, end):
        flag = bool(struct.unpack_from('<I', data, o + 4)[0] & 0x80000000)
        if (flag or t in CONTAINERS) and _well_formed(data, o + 8, o + 8 + s):
            out.append(Node(t, flag, kids=parse(data, o + 8, o + 8 + s)))
        else:
            out.append(Node(t, flag, data=bytes(data[o + 8:o + 8 + s])))
    return out


# W3D mesh chunks (Code/ww3d2/w3d_file.h)
MESH, VERTICES, NORMALS, USER_TEXT, INFLUENCES, HEADER3, TRIANGLES, SHADE = 0x00, 0x02, 0x03, 0x0C, 0x0E, 0x1F, 0x20, 0x22
PRELIT = (0x23, 0x24, 0x25, 0x26)
MATINFO, SHADERS, VMATS, TEXTURES, PASS, PS2_SHADERS, AABTREE = 0x28, 0x29, 0x2A, 0x30, 0x38, 0x80, 0x90
VMAT_IDS, SHADER_IDS, DCG, DIG, SCG, STAGE, TEX_IDS, TEXCOORDS = 0x39, 0x3A, 0x3B, 0x3C, 0x3E, 0x48, 0x49, 0x4A
MESH_KEEP = {USER_TEXT, MATINFO, SHADERS, VMATS, TEXTURES, PS2_SHADERS}
FLAG_COLLISION_MASK = 0x00000FF0
VERTEX_CHANNEL_SMOOTHSKIN, VERTEX_CHANNEL_SUPERSMOOTHSKIN = 0x80, 0x100
FLAG_GEOMETRY_MASK = 0x00FF0000
GEOMETRY_SKIN = 0x00020000
# W3dShaderStruct (16 bytes): DestBlend at byte 3, AlphaTest at byte 12; W3dMeshHeader3Struct SortLevel at byte 56.
SHADER_SIZE, SHADER_DEST_BLEND, SHADER_ALPHA_TEST, HEADER_SORT_LEVEL = 16, 3, 12, 56
TRI_DTYPE = np.dtype([('v', '<u4', 3), ('a', '<u4'), ('n', '<f4', 3), ('d', '<f4')])


class Unsupported(Exception):
    pass


def _passes(nodes):
    """Material pass nodes of a mesh, including those inside prelit wrappers."""
    for n in nodes:
        if n.typ == PASS:
            yield n
        elif n.typ in PRELIT and n.sub:
            yield from _passes(n.kids)


def read_mesh(raw):
    """A mesh chunk (with its 8-byte header) as a dict of numpy arrays plus the chunk tree for write_mesh."""
    (root,) = parse(raw)
    kids = {n.typ: n for n in root.kids}
    hdr = kids[HEADER3].data
    attr, = struct.unpack_from('<I', hdr, 4)
    ntri, nvert = struct.unpack_from('<II', hdr, 40)
    tri = np.frombuffer(kids[TRIANGLES].data, TRI_DTYPE) if TRIANGLES in kids else np.zeros(0, TRI_DTYPE)
    m = {"node": root, "name": cstr(hdr[8:24]), "container": cstr(hdr[24:40]), "attr": attr,
         "header_tris": ntri, "header_verts": nvert,
         "pos": np.frombuffer(kids[VERTICES].data, '<f4').reshape(-1, 3).astype(np.float64) if VERTICES in kids else np.zeros((0, 3)),
         "nrm": np.frombuffer(kids[NORMALS].data, '<f4').reshape(-1, 3).astype(np.float64) if NORMALS in kids else None,
         "tris": tri['v'].astype(np.int64), "surface": tri['a'].copy(),
         "shade": np.frombuffer(kids[SHADE].data, '<u4') if SHADE in kids else None,
         "uv": [], "dcg": [], "tex_ids": []}
    for p in _passes(root.kids):
        for n in p.kids:
            if n.typ == DCG:
                m["dcg"].append(np.frombuffer(n.data, np.uint8).reshape(-1, 4))
            elif n.typ == STAGE and n.sub:
                for s in n.kids:
                    if s.typ == TEXCOORDS:
                        m["uv"].append(np.frombuffer(s.data, '<f4').reshape(-1, 2))
                    elif s.typ == TEX_IDS:
                        m["tex_ids"].append(np.frombuffer(s.data, '<u4'))
    return m


def write_mesh(m):
    return m["node"].bytes()


# -------------------------------------------------------------- subdivision


def _weld(pos):
    """Welded vertex id per vertex (same position, to 1e-5)."""
    _, pid = np.unique(np.round(pos, 5), axis=0, return_inverse=True)
    return pid.reshape(-1)


def _canonical_normals(nrm, pid):
    """Normals that are equal within export noise at one position become bit-identical, so 'same smoothing
    group' is an exact comparison afterwards."""
    key = np.hstack([pid[:, None].astype(np.float64), np.round(nrm * 512)])
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    return nrm[first[inv.reshape(-1)]]


def _face_normals(pos, tris):
    return np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])


def _edges(pos, nrm, tris, crease_deg):
    """Welded edge topology of a mesh and its creases: not exactly two faces, a dihedral angle above the limit,
    or the two faces use different normals at the edge's ends (an authored smoothing-group split).

    Tri-edge rows: edge j of triangle i runs tris[i,j] -> tris[i,(j+1)%3], opposite corner tris[i,(j+2)%3];
    wid maps a row to its welded edge, r1/r2 are the two rows of the welded edges in `two`."""
    pid = _weld(pos)
    nrm = _canonical_normals(nrm, pid)
    a = tris.reshape(-1)
    b = tris[:, [1, 2, 0]].reshape(-1)
    c = tris[:, [2, 0, 1]].reshape(-1)
    face = np.repeat(np.arange(len(tris)), 3)
    wa, wb = pid[a], pid[b]
    wkey = np.stack([np.minimum(wa, wb), np.maximum(wa, wb)], 1)
    wedges, wid = np.unique(wkey, axis=0, return_inverse=True)
    wid = wid.reshape(-1)
    ne = len(wedges)
    count = np.bincount(wid, minlength=ne)
    crease = count != 2
    fn = _face_normals(pos, tris)
    fn_unit = fn / np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-30)
    order = np.argsort(wid, kind='stable')
    two = np.where(count == 2)[0]
    start = np.concatenate([[0], np.cumsum(count)[:-1]])
    r1, r2 = order[start[two]], order[start[two] + 1]
    cosang = np.clip((fn_unit[face[r1]] * fn_unit[face[r2]]).sum(1), -1, 1)
    angle = np.full(ne, np.nan)
    angle[two] = np.degrees(np.arccos(cosang))
    dihedral = cosang < np.cos(np.radians(crease_deg))
    # Match the ends: row r2 may run the edge the other way round.
    same_dir = pid[a[r1]] == pid[a[r2]]
    r2_at_a = np.where(same_dir, a[r2], b[r2])
    r2_at_b = np.where(same_dir, b[r2], a[r2])
    split = (np.any(nrm[a[r1]] != nrm[r2_at_a], 1)) | (np.any(nrm[b[r1]] != nrm[r2_at_b], 1))
    crease[two] = dihedral | split
    return dict(pid=pid, nrm=nrm, a=a, b=b, c=c, face=face, wedges=wedges, wid=wid, crease=crease, fn=fn,
                two=two, r1=r1, r2=r2, angle=angle)


def lone_folds(pos, nrm, tris, crease_deg, ratio=0.5, flat_deg=1.0):
    """Edges bent less than crease_deg that are folds between flat plates (angular armour), not facets of a
    round surface; returned as (k,2) vertex index pairs, to be kept as creases.

    Faces joined by edges bent under flat_deg form plates. A soft edge (bent between flat_deg and the crease
    limit, same smoothing group) between plates P and Q is a facet of a round surface when both P and Q have
    another soft edge, to a plate other than Q resp. P, bent at least ratio times as much: a tyre tread strip
    bends the same way on both sides, a sphere's triangle on all three. A turret front's cheek plate has the
    fold to the front plate and otherwise only hard creases or nearly flat edges, so that fold stays hard.
    ratio <= 0 turns the rule off."""
    if ratio <= 0 or len(tris) == 0:
        return np.zeros((0, 2), np.int64)
    e = _edges(pos, nrm, tris, crease_deg)
    two, r1, r2, face, ang = e["two"], e["r1"], e["r2"], e["face"], e["angle"]
    soft_two = ~e["crease"][two]
    f1, f2 = face[r1], face[r2]
    # Plates: union-find over the faces through flat edges.
    parent = np.arange(len(tris))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    flat = soft_two & (ang[two] < flat_deg)
    for x, y in zip(f1[flat], f2[flat]):
        rx, ry = find(x), find(y)
        if rx != ry:
            parent[rx] = ry
    plate = np.array([find(x) for x in range(len(tris))])
    bent = np.where(soft_two & ~flat)[0]          # indices into two
    p1, p2 = plate[f1[bent]], plate[f2[bent]]
    by_plate = {}
    for k, x, y in zip(bent, p1, p2):
        by_plate.setdefault(x, []).append((y, ang[two[k]]))
        by_plate.setdefault(y, []).append((x, ang[two[k]]))

    def supported(p, q, a):
        return any(o != q and o != p and oa >= ratio * a for o, oa in by_plate[p])
    out = []
    for k, x, y in zip(bent, p1, p2):
        if x == y:
            continue
        a = ang[two[k]]
        if not (supported(x, y, a) and supported(y, x, a)):
            out.append((e["a"][r1[k]], e["b"][r1[k]]))
    return np.array(out, np.int64).reshape(-1, 2)


def subdivide(pos, nrm, tris, crease_deg, vert_avg=(), vert_first=(), normal_only=True, hard=None, split_ids=None,
              keep=None):
    """One Loop level. normal_only: a vertex only moves along its surface normal (the welded vertex's area-weighted
    face normal; an edge point along the mean of its ends'), so flat regions keep their vertices exactly where the
    texture maps them and only curved parts round; full Loop also slides vertices along the surface while UVs are
    interpolated linearly, which makes textures swim on coarse meshes. pos/nrm (n,3), tris (t,3); vert_avg / vert_first: per-vertex arrays (first axis n) that are
    averaged / take an endpoint's value at new edge vertices; hard: (k,2) vertex pairs of edges that are creases
    in any case (lone_folds). split_ids: per-vertex ids (a skin's bones); when given, only edges whose ends have
    the same id (on every copy of the welded edge) get a new vertex, and triangles with one or two split edges
    become two or three (no T-junctions). keep: per-triangle bools (a sorted mesh's blended triangles); an edge
    whose every copy belongs to a kept triangle gets no new vertex, so kept triangles are only split along edges they
    share with other triangles (both conditions apply when split_ids is given too). Returns pos, nrm, tris,
    vert_avg, vert_first, hard of the result (hard:
    the halves of the input's split hard edges, the unsplit ones as they are) and parent, the input triangle of
    each child triangle (children of one triangle are consecutive; with every edge split 4i..4i+3)."""
    n, t = len(pos), len(tris)
    e = _edges(pos, nrm, tris, crease_deg)
    pid, nrm, a, b, c = e["pid"], e["nrm"], e["a"], e["b"], e["c"]
    wedges, wid, crease, fn = e["wedges"], e["wid"], e["crease"], e["fn"]
    ne = len(wedges)
    P = np.zeros((pid.max() + 1, 3))
    P[pid] = pos
    is_hard = np.zeros(ne, bool)
    if hard is not None and len(hard):
        hk = np.stack([np.minimum(pid[hard[:, 0]], pid[hard[:, 1]]), np.maximum(pid[hard[:, 0]], pid[hard[:, 1]])], 1)
        code = wedges[:, 0] * (len(P) + 1) + wedges[:, 1]
        is_hard = np.isin(code, hk[:, 0] * (len(P) + 1) + hk[:, 1])
        crease = crease | is_hard
    # Edge points.
    opp = np.zeros((ne, 3))
    np.add.at(opp, wid, P[pid[c]])
    ends = P[wedges[:, 0]] + P[wedges[:, 1]]
    edge_pt = np.where(crease[:, None], ends / 2, ends * 3 / 8 + opp / 8)
    # Vertex points.
    nv = len(P)
    valence = np.bincount(wedges.reshape(-1), minlength=nv)
    nsum = np.zeros((nv, 3))
    np.add.at(nsum, wedges[:, 0], P[wedges[:, 1]])
    np.add.at(nsum, wedges[:, 1], P[wedges[:, 0]])
    ce = wedges[crease]
    ccount = np.bincount(ce.reshape(-1), minlength=nv)
    csum = np.zeros((nv, 3))
    np.add.at(csum, ce[:, 0], P[ce[:, 1]])
    np.add.at(csum, ce[:, 1], P[ce[:, 0]])
    k = np.maximum(valence, 1).astype(np.float64)
    beta = np.where(k == 3, 3 / 16, 3 / (8 * k))
    vert_pt = (1 - k * beta)[:, None] * P + beta[:, None] * nsum
    vert_pt = np.where((ccount == 2)[:, None], P * 3 / 4 + csum / 8, vert_pt)
    vert_pt = np.where((ccount > 2)[:, None], P, vert_pt)
    if normal_only:
        vn = np.zeros((nv, 3))
        for j in range(3):
            np.add.at(vn, pid[tris[:, j]], fn)
        vn /= np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-30)
        vert_pt = P + ((vert_pt - P) * vn).sum(1, keepdims=True) * vn
        en = vn[wedges[:, 0]] + vn[wedges[:, 1]]
        en /= np.maximum(np.linalg.norm(en, axis=1, keepdims=True), 1e-30)
        mid = ends / 2
        edge_pt = mid + ((edge_pt - mid) * en).sum(1, keepdims=True) * en
    # Edges that get a new vertex: all, or with split_ids only welded edges whose every copy joins equal ids, and
    # with keep only those that touch a triangle that is not kept.
    split_w = np.ones(ne, bool)
    if split_ids is not None:
        split_ids = np.asarray(split_ids)
        np.logical_and.at(split_w, wid, split_ids[a] == split_ids[b])
    if keep is not None:
        touch = np.zeros(ne, bool)
        np.logical_or.at(touch, wid, ~np.asarray(keep, bool)[e["face"]])
        split_w &= touch
    # New vertices: one per split unwelded edge (UV seams and smoothing groups keep their own copies).
    ukey = np.stack([np.minimum(a, b), np.maximum(a, b)], 1)
    uedges, ufirst, uid = np.unique(ukey, axis=0, return_index=True, return_inverse=True)
    uid = uid.reshape(-1)
    split_u = split_w[wid[ufirst]]
    new_index = np.full(len(uedges), -1, np.int64)
    new_index[split_u] = n + np.arange(split_u.sum())
    lo, hi = uedges[split_u, 0], uedges[split_u, 1]
    ufw = wid[ufirst][split_u]
    new_pos = np.vstack([vert_pt[pid], edge_pt[ufw]])
    new_nrm = np.vstack([nrm, (nrm[lo] + nrm[hi]) / 2])
    avg = [np.concatenate([x, ((x[lo].astype(np.float64) + x[hi]) / 2).round().astype(x.dtype)
                           if np.issubdtype(x.dtype, np.integer) else ((x[lo] + x[hi]) / 2).astype(x.dtype)])
           for x in vert_avg]
    # Per-vertex ids (a skin's bone) come from the end with the lower welded id, not the lower index: the copies
    # of a split edge (UV seam, smoothing group) may be numbered the other way round, and their midpoints, which
    # share one spot, must follow the same end or they pull apart when the bones move.
    take = np.where(pid[lo] <= pid[hi], lo, hi)
    first = [np.concatenate([x, x[take]]) for x in vert_first]
    hard_u = is_hard[wid[ufirst]]
    uh = np.where(hard_u[split_u])[0]
    mid_h = n + uh
    keep_h = uedges[hard_u & ~split_u]
    new_hard = np.vstack([np.stack([lo[uh], mid_h], 1), np.stack([mid_h, hi[uh]], 1), keep_h]).astype(np.int64)
    # Child triangles. m: new vertex of edges 0-1, 1-2, 2-0 (-1: not split); each triangle is turned so that its
    # split edges come first (one split: edge 0-1; two: edges 0-1 and 1-2), which keeps the winding.
    m = new_index[uid].reshape(t, 3)
    s_mask = m >= 0
    cnt = s_mask.sum(1)
    pattern = s_mask[:, 0] * 1 + s_mask[:, 1] * 2 + s_mask[:, 2] * 4
    # Rotation r: corner j of the turned triangle is corner (j + r) % 3 of the input.
    rot = np.zeros(t, np.int64)
    rot[pattern == 2], rot[pattern == 4] = 1, 2                  # one split edge: 1-2 resp. 2-0 to the front
    rot[pattern == 6], rot[pattern == 5] = 1, 2                  # two split edges: unsplit 0-1 resp. 1-2 to the back
    idx = (np.arange(3)[None, :] + rot[:, None]) % 3
    tv = np.take_along_axis(tris, idx, 1)
    tm = np.take_along_axis(m, idx, 1)
    v0, v1, v2 = tv[:, 0], tv[:, 1], tv[:, 2]
    m01, m12, m20 = tm[:, 0], tm[:, 1], tm[:, 2]
    ti = np.arange(t)
    parts, parents = [], []

    def add(sel, *kids):
        for k in kids:
            parts.append(np.stack(k, 1)[sel])
            parents.append(ti[sel])
    s0, s1, s2, s3 = cnt == 0, cnt == 1, cnt == 2, cnt == 3
    add(s0, (v0, v1, v2))
    add(s1, (v0, m01, v2), (m01, v1, v2))
    add(s2, (m01, v1, m12), (v0, m01, m12), (v0, m12, v2))
    add(s3, (v0, m01, m20), (m01, v1, m12), (m20, m12, v2), (m01, m12, m20))
    parent = np.concatenate(parents)
    order = np.argsort(parent, kind='stable')
    new_tris = np.concatenate(parts)[order]
    parent = parent[order]
    return new_pos, new_nrm, new_tris, avg, first, new_hard, parent


def smooth_normals(pos, nrm, tris):
    """Area-weighted face normals summed per smoothing group (same position and same interpolated normal)."""
    pid = _weld(pos)
    nrm = _canonical_normals(nrm, pid)
    key = np.hstack([pid[:, None].astype(np.float64), nrm])
    _, group = np.unique(key, axis=0, return_inverse=True)
    group = group.reshape(-1)
    fn = _face_normals(pos, tris)
    acc = np.zeros((group.max() + 1, 3))
    for j in range(3):
        np.add.at(acc, group[tris[:, j]], fn)
    out = acc[group]
    ln = np.linalg.norm(out, axis=1, keepdims=True)
    fallback = nrm / np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-30)
    return np.where(ln > 1e-20, out / np.maximum(ln, 1e-30), fallback)


# -------------------------------------------------------------- mesh rewrite


def _check_supported(root, nv, nt, skin=False):
    """Raises Unsupported for chunks this probe cannot carry through a subdivision."""
    for n in root.kids:
        if n.typ in (HEADER3, VERTICES, NORMALS, TRIANGLES, SHADE, AABTREE) or n.typ in MESH_KEEP:
            continue
        if n.typ == INFLUENCES:
            if not skin:
                raise Unsupported("vertex influences on a mesh that is not a skin")
            if len(n.data) != 8 * nv:
                raise Unsupported("vertex influences size")
            continue
        if n.typ == PASS or (n.typ in PRELIT and n.sub):
            continue
        raise Unsupported(f"unsupported chunk 0x{n.typ:X}")
    for p in _passes(root.kids):
        for n in p.kids:
            if n.typ in (VMAT_IDS, SHADER_IDS):
                if len(n.data) not in (4, 4 * (nv if n.typ == VMAT_IDS else nt)):
                    raise Unsupported(f"chunk 0x{n.typ:X} size")
            elif n.typ in (DCG, DIG, SCG):
                if len(n.data) != 4 * nv:
                    raise Unsupported(f"chunk 0x{n.typ:X} size")
            elif n.typ == STAGE and n.sub:
                for s in n.kids:
                    if s.typ == TEX_IDS and len(s.data) not in (4, 4 * nt):
                        raise Unsupported("texture ids size")
                    elif s.typ == TEXCOORDS and len(s.data) != 8 * nv:
                        raise Unsupported("texcoord count")
                    elif s.typ not in (TEX_IDS, TEXCOORDS):
                        raise Unsupported(f"unsupported stage chunk 0x{s.typ:X}")
            else:
                raise Unsupported(f"unsupported pass chunk 0x{n.typ:X}")
    for n in root.kids:
        if n.typ in PRELIT and n.sub:
            for k in n.kids:
                if k.typ not in MESH_KEEP and k.typ != PASS:
                    raise Unsupported(f"unsupported prelit chunk 0x{k.typ:X}")


# Sorted meshes with at most this share of blended triangles are subdivided (td-74b06e): the tyres of the Nod buggy,
# the Nod truck and the mobile artillery (opaque tread, a blended hub decal of 4 to 20 triangles in the same first pass)
# and the medium tank's hatch. The sorting pool draws their opaque triangles first, one draw each (td-b90689), so only
# the small blended part goes through the depth sort. Meshes that are mostly or wholly blended (decals, logos, glass,
# shadow cards, muzzle flashes, the medium tank's gun) stay as they are: flat, nothing to round, and their blended
# triangles, interleaved with other sorted meshes, are what split the pool into many small draws.
MAX_BLENDED_SHARE = 0.5


def blended_tris(root):
    """Per-triangle bools: the triangles the engine draws sorted (MeshModelClass::read_shader_ids: a shader of the
    first pass blends, i.e. its destination blend is not ZERO, without alpha test). All True with a static sort level
    in the header, which sorts the whole mesh. Sorted triangles go through SortingRendererClass."""
    hdr = next(n for n in root.kids if n.typ == HEADER3).data
    nt, = struct.unpack_from('<I', hdr, 40)
    if len(hdr) >= HEADER_SORT_LEVEL + 4 and struct.unpack_from('<i', hdr, HEADER_SORT_LEVEL)[0] != 0:
        return np.ones(nt, bool)
    sh = next((n for n in root.kids if n.typ == SHADERS), None)
    first = next(_passes(root.kids), None)
    if sh is None or first is None:
        return np.zeros(nt, bool)
    ids = next((n for n in first.kids if n.typ == SHADER_IDS), None)
    ids = np.frombuffer(ids.data, '<u4') if ids is not None else np.zeros(1, np.uint32)
    count = len(sh.data) // SHADER_SIZE
    blends = np.array([sh.data[i * SHADER_SIZE + SHADER_DEST_BLEND] != 0 and sh.data[i * SHADER_SIZE + SHADER_ALPHA_TEST] == 0
                       for i in range(count)] + [False], bool)
    b = blends[np.minimum(ids, count)]
    return np.resize(b, nt) if len(b) == 1 else b


def blended_share(root):
    """Share of the triangles the engine draws sorted (blended_tris): 0 when the mesh is not sorted at all, 1 with a
    static sort level."""
    b = blended_tris(root)
    return float(b.mean()) if len(b) else 0.0


def subdivide_mesh(raw, levels, crease_deg, max_tris, normal_only=True, fold_ratio=0.5, bones=None, skins=True,
                   skip_blended=False):
    """Returns (bytes, info) for one mesh chunk; the input bytes unchanged when the mesh is skipped.

    bones: bind-pose bone transforms [(R 3x3, t 3)] of the mesh's hierarchy (bind_pose), needed for skins: their
    vertices are stored in the space of their bone (MeshModelClass::get_deformed_vertices), so they are moved to
    model space, subdivided there and moved back into the space of the bone each new vertex follows. The engine
    links a vertex to exactly one bone (W3dVertInfStruct), so only edges whose ends share a bone get a new vertex
    (it takes that bone); edges between two bones stay as they are at every level, as in the original mesh.
    skins=False leaves every skin as it is (reason "skin"); skip_blended leaves meshes the engine sorts as they are
    unless their blended part is small (reason "blended", blended_share, MAX_BLENDED_SHARE)."""
    m = read_mesh(raw)
    root = m["node"]
    nt, nv = len(m["tris"]), len(m["pos"])
    info = {"tris_in": nt, "tris_out": nt, "skipped": None}

    def skip(reason):
        info["skipped"] = reason
        return raw, info
    if levels <= 0:
        return skip("levels 0")
    if m["attr"] & FLAG_COLLISION_MASK:
        return skip(f"collision flags 0x{m['attr'] & FLAG_COLLISION_MASK:X}")
    keep = None
    if skip_blended:
        keep = blended_tris(root)
        if len(keep) and keep.mean() > MAX_BLENDED_SHARE:
            return skip("blended")
        if len(keep) != nt or not keep.any():
            keep = None
    geo = m["attr"] & FLAG_GEOMETRY_MASK
    skin = geo == GEOMETRY_SKIN
    if geo != 0 and not skin:
        return skip(f"geometry type 0x{geo >> 16:X}")
    if skin and not skins:
        return skip("skin")
    if nt == 0 or m["nrm"] is None or len(m["nrm"]) != nv:
        return skip("no triangles or normals")
    if nt * 4 ** levels > max_tris:
        return skip(f"triangle cap ({nt * 4 ** levels} > {max_tris})")
    try:
        _check_supported(root, nv, nt, skin)
    except Unsupported as e:
        return skip(str(e))
    infl = next((n for n in root.kids if n.typ == INFLUENCES), None)
    if skin:
        channels, = struct.unpack_from('<I', next(n for n in root.kids if n.typ == HEADER3).data, 68)
        if infl is None:
            return skip("skin without vertex influences")
        if channels & (VERTEX_CHANNEL_SMOOTHSKIN | VERTEX_CHANNEL_SUPERSMOOTHSKIN):
            return skip("skin with weighted influences")
        if bones is None:
            return skip("skin: hierarchy not found")
        bone = np.frombuffer(infl.data, '<u2').reshape(-1, 4)[:, 0]
        if bone.max() >= len(bones):
            return skip("skin: bone index outside the hierarchy")

    # Collect the per-vertex and per-triangle arrays of all passes (by node, to write them back).
    v_avg, v_first, t_rep = [], [], []
    for p in _passes(root.kids):
        for n in p.kids:
            if n.typ == VMAT_IDS and len(n.data) == 4 * nv and nv != 1:
                v_first.append(n)
            elif n.typ == SHADER_IDS and len(n.data) == 4 * nt and nt != 1:
                t_rep.append(n)
            elif n.typ in (DCG, DIG, SCG):
                v_avg.append(n)
            elif n.typ == STAGE and n.sub:
                for s in n.kids:
                    if s.typ == TEXCOORDS:
                        v_avg.append(s)
                    elif s.typ == TEX_IDS and len(s.data) == 4 * nt and nt != 1:
                        t_rep.append(s)

    def as_array(node):
        if node.typ == TEXCOORDS:
            return np.frombuffer(node.data, '<f4').reshape(-1, 2).astype(np.float64)
        if node.typ in (DCG, DIG, SCG):
            return np.frombuffer(node.data, np.uint8).reshape(-1, 4)
        return np.frombuffer(node.data, '<u4')
    avg = [as_array(x) for x in v_avg]
    first = [as_array(x) for x in v_first]
    pos, nrm, tris = m["pos"], m["nrm"], m["tris"]
    if skin:
        R = np.array([r for r, _ in bones])
        T = np.array([t for _, t in bones])
        first.append(np.frombuffer(infl.data, np.uint8).reshape(-1, 8))
        pos = np.einsum('nij,nj->ni', R[bone], pos) + T[bone]
        nrm = np.einsum('nij,nj->ni', R[bone], nrm)
    hard = lone_folds(pos, nrm, tris, crease_deg, fold_ratio)
    orig = np.arange(nt)
    for _ in range(levels):
        ids = np.ascontiguousarray(first[-1]).view('<u2')[:, 0] if skin else None
        pos, nrm, tris, avg, first, hard, parent = subdivide(pos, nrm, tris, crease_deg, avg, first, normal_only,
                                                             hard, ids, None if keep is None else keep[orig])
        orig = orig[parent]
    nrm = smooth_normals(pos, nrm, tris)
    model = pos.astype(np.float32)      # the header's box and sphere: model space (the bind pose for a skin)
    if skin:
        rec = first.pop()
        infl.data = rec.tobytes()
        bone = rec.view('<u2')[:, 0]
        pos = np.einsum('nji,nj->ni', R[bone], pos - T[bone])
        nrm = np.einsum('nji,nj->ni', R[bone], nrm)
    for node, arr in zip(v_avg, avg):
        node.data = (arr.astype('<f4') if node.typ == TEXCOORDS else arr.astype(np.uint8)).tobytes()
    for node, arr in zip(v_first, first):
        node.data = arr.astype('<u4').tobytes()
    for node in t_rep:
        node.data = np.frombuffer(node.data, '<u4')[orig].tobytes()

    p32 = pos.astype(np.float32)
    fn = _face_normals(p32.astype(np.float64), tris)
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-30)
    tri = np.zeros(len(tris), TRI_DTYPE)
    tri['v'] = tris
    tri['a'] = m["surface"][orig]
    tri['n'] = fn
    tri['d'] = (fn * p32[tris[:, 0]]).sum(1)
    hdr = bytearray(next(n for n in root.kids if n.typ == HEADER3).data)
    struct.pack_into('<II', hdr, 40, len(tris), len(pos))
    lo, hi = model.min(0), model.max(0)
    cen = (lo + hi) / 2
    struct.pack_into('<3f3f3ff', hdr, 76, *lo, *hi, *cen, float(np.linalg.norm(model - cen, axis=1).max()))
    data = {HEADER3: bytes(hdr), VERTICES: p32.tobytes(), NORMALS: nrm.astype('<f4').tobytes(),
            TRIANGLES: tri.tobytes(), SHADE: np.arange(len(pos), dtype='<u4').tobytes()}
    kids = []
    for n in root.kids:
        if n.typ == AABTREE:          # indexes the old triangles; only collision meshes need one (never changed here)
            continue
        if n.typ in data:
            n.data = data[n.typ]
        kids.append(n)
    root.kids = kids
    info["tris_out"] = len(tris)
    return root.bytes(), info


FLAG_HIDDEN = 0x00001000
HLOD, HLOD_LOD_ARRAY, HLOD_ARRAY_HEADER, HLOD_SUB_OBJECT = 0x700, 0x702, 0x703, 0x704


def _hlod_refs(raw):
    """Upper-case 'CONTAINER.MESH' names of every HLOD sub-object of the file."""
    refs = set()
    for n in parse(raw):
        if n.typ == HLOD and n.sub:
            for arr in n.kids:
                if arr.typ == HLOD_LOD_ARRAY and arr.sub:
                    refs.update(cstr(k.data[4:]).upper() for k in arr.kids if k.typ == HLOD_SUB_OBJECT)
    return refs


def _set_header(raw, attr=None, name=None):
    """The mesh chunk with its header's attributes and/or mesh name replaced (all other bytes as they are)."""
    (root,) = parse(raw)
    h = next(n for n in root.kids if n.typ == HEADER3)
    hdr = bytearray(h.data)
    if attr is not None:
        struct.pack_into('<I', hdr, 4, attr)
    if name is not None:
        hdr[8:24] = name.encode('latin-1')[:15].ljust(16, b'\0')
    h.data = bytes(hdr)
    return root.bytes()


def _copy_name(name, taken):
    for suffix in ('~S', '~S2', '~S3'):
        cand = name[:15 - len(suffix)] + suffix
        if cand.upper() not in taken:
            return cand
    return None


def _add_hlod_copies(raw, copies):
    """HLOD chunk with a sub-object for each render copy, on the bone of the mesh it was made from."""
    (root,) = parse(raw)
    for arr in root.kids:
        if arr.typ != HLOD_LOD_ARRAY or not arr.sub:
            continue
        add = []
        for k in arr.kids:
            if k.typ == HLOD_SUB_OBJECT:
                full = cstr(k.data[4:])
                cont, _, mesh = full.rpartition('.')
                new = copies.get(full.upper())
                if new:
                    add.append(Node(HLOD_SUB_OBJECT, False,
                                    data=k.data[:4] + (cont + '.' + new).encode('latin-1')[:31].ljust(32, b'\0')))
        if add:
            h = next(k for k in arr.kids if k.typ == HLOD_ARRAY_HEADER)
            count, = struct.unpack_from('<I', h.data)
            h.data = struct.pack('<I', count + len(add)) + h.data[4:]
            arr.kids.extend(add)
    return root.bytes()


HIERARCHY, HIERARCHY_HEADER, PIVOTS, HLOD_HEADER = 0x100, 0x101, 0x102, 0x701


def _quat_matrix(x, y, z, w):
    """Build_Matrix3D(Quaternion) of Code/WWMath/quat.cpp."""
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (z * x + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (z * z + x * x), 2 * (y * z - x * w)],
                     [2 * (z * x - y * w), 2 * (y * z + x * w), 1 - 2 * (y * y + x * x)]])


def hierarchies(raw):
    """{upper hierarchy name: [(R, t)] bind-pose transform per bone, in the model's space} of the hierarchies in
    a .w3d file, bone indices as HTreeClass::read_pivots numbers them (pre-3.0 files get a root pivot in front).
    As in HTreeClass::Base_Update the root is the model's own transform and every other bone is its parent's
    transform times its base transform (translation, then rotation)."""
    out = {}
    for n in parse(raw):
        if n.typ != HIERARCHY or not n.sub:
            continue
        kids = {k.typ: k for k in n.kids}
        if HIERARCHY_HEADER not in kids or PIVOTS not in kids:
            continue
        h = kids[HIERARCHY_HEADER].data
        version, = struct.unpack_from('<I', h)
        name = cstr(h[4:20]).upper()
        pre30 = version < (3 << 16)
        world = [(np.eye(3), np.zeros(3))] if pre30 else []
        data = kids[PIVOTS].data
        for i in range(len(data) // 60):
            parent, tx, ty, tz = struct.unpack_from('<I3f', data, i * 60 + 16)
            q = struct.unpack_from('<4f', data, i * 60 + 44)
            r, t = _quat_matrix(*q), np.array([tx, ty, tz])
            if parent == 0xFFFFFFFF and not pre30:
                world.append((np.eye(3), np.zeros(3)))   # the root pivot takes the object's transform (HTreeClass)
                continue
            # read_pivots adds 1 to a pre-3.0 parent index in an int, so a top level pivot's -1 hangs on the root
            p = (parent + 1) & 0xFFFFFFFF if pre30 else parent
            if p >= len(world):
                break                 # parents come first in a valid file; leave a broken one unusable
            pr, pt = world[p]
            world.append((pr @ r, pr @ t + pt))
        out[name] = world
    return out


HMODEL, HMODEL_HEADER = 0x300, 0x301


def _hlod_hierarchy(raw):
    """{upper model name: upper hierarchy name} of the file's HLODs and old HModel chunks (W3dHModelHeaderStruct:
    version, name, hierarchy name; c_nod_sk_l0..l3 have only those)."""
    out = {}
    for n in parse(raw):
        if n.typ in (HLOD, HMODEL) and n.sub:
            want, at = (HLOD_HEADER, 8) if n.typ == HLOD else (HMODEL_HEADER, 4)
            h = next((k for k in n.kids if k.typ == want), None)
            if h is not None and len(h.data) >= at + 32:
                out[cstr(h.data[at:at + 16]).upper()] = cstr(h.data[at + 16:at + 32]).upper()
    return out


def process_w3d(raw, levels=1, crease_deg=35.0, max_tris=200000, split_collision=False, normal_only=True,
                fold_ratio=0.5, extra_hierarchies=None, skins=True, skip_blended=False):
    """Subdivide every mesh chunk of a .w3d file; other chunks are copied. Returns (bytes, {mesh name: info}).

    split_collision: a render mesh that also carries collision flags (most vehicle hulls are projectile hit
    meshes) is kept byte for byte with only W3D_MESH_FLAG_HIDDEN added, so collision and hit tests see exactly
    the same mesh (MeshClass::Cast_* ignore the hidden flag), and a subdivided copy without collision flags is
    added next to it and to every HLOD level that used it, on the same bone. Only for meshes an HLOD of the
    file refers to (otherwise the copy would never be instantiated).

    Skins use the hierarchy of the HLOD or HModel named like their container (or the hierarchy of that name), from this
    file or from extra_hierarchies ({upper name: bones} of other files, see hierarchies()); skins=False skips
    them; skip_blended leaves meshes the engine sorts as they are unless their blended part is small
    (blended_share)."""
    htrees = dict(extra_hierarchies or {})
    htrees.update(hierarchies(raw))
    hlod_h = _hlod_hierarchy(raw)

    def bones_of(container):
        c = container.upper()
        return htrees.get(hlod_h.get(c, c))
    refs = _hlod_refs(raw) if split_collision else set()
    taken = set()
    for t, o, s in chunks(raw):
        if t == MESH:
            taken.add(read_mesh(raw[o:o + 8 + s])["name"].upper())
    out, report, copies = [], {}, {}
    for t, o, s in chunks(raw):
        piece = raw[o:o + 8 + s]
        if t == MESH:
            m = read_mesh(piece)
            name, attr = m["name"], m["attr"]
            full = (m["container"] + '.' + name).upper()
            new = None
            # A hit box hidden in the file (the characters' K_* bone boxes) would get a render copy that is hidden too.
            if split_collision and attr & FLAG_COLLISION_MASK and not attr & FLAG_HIDDEN and full in refs:
                new = _copy_name(name, taken)
            if new:
                copy = _set_header(piece, attr=attr & ~FLAG_COLLISION_MASK, name=new)
                done, info = subdivide_mesh(copy, levels, crease_deg, max_tris, normal_only, fold_ratio,
                                            bones_of(m["container"]), skins, skip_blended)
                if info["skipped"] is None:
                    taken.add(new.upper())
                    copies[full] = new
                    info["split"] = new
                    out.append(_set_header(piece, attr=attr | FLAG_HIDDEN))
                    out.append(done)
                    report[name] = info
                    continue
            piece, info = subdivide_mesh(piece, levels, crease_deg, max_tris, normal_only, fold_ratio,
                                         bones_of(m["container"]), skins, skip_blended)
            report[name] = info
        elif t == HLOD and copies:
            piece = _add_hlod_copies(piece, copies)
        out.append(piece)
    return b''.join(out), report


# -------------------------------------------------------------- bevelled buildings (SmoothBuildings)

# Base buildings (docs/RHI_DESIGN.md "Smooth buildings"): the GDI and Nod structures of always.dat (mg<xxx>_* and
# mn<xxx>_*: exteriors, interiors, MCTs; hdmesh_index.h Is_Building_Name is the same rule). Their shells are boxes with
# large flat walls and 90 degree edges: subdivision either keeps every edge hard (creases) or melts the walls, so they
# get a bevel instead. Building shells are terrain that collides; the game keeps the original meshes as collision shapes
# (MeshModelClass::Set_Collision_Model), so the bevelled meshes keep their collision flags.
BUILDING_PATTERNS = ('mg*.w3d', 'mn*.w3d')
BUILDING_RE = re.compile(r'^m[gn][a-z]{3}_')
# The outer shells are not in those files: each multiplayer map's terrain file (mp_field.w3d, mp_city.w3d, ...) holds
# them as meshes named after the structure (MGBAR..., MNHND...). In such a terrain file only these meshes are bevelled;
# make() lists the file under "buildings" in meshes.json so the game switches it with SmoothBuildings.
BUILDING_MESH_RE = re.compile(r'^m[gn][a-z]{3}', re.IGNORECASE)
# Edges whose faces meet at more than this get a bevel: box edges, roof rims, door and window frames; the facets of
# round towers, silos and pipes (12 to 16 sides: 22 to 30 degrees) stay as they are.
BEVEL_DEG = 40.0
# Bevel width per setup level (metres, measured on each face from the edge): level 1 a clearly rounded edge from 2 to
# 30 m, level 2 a heavy one. 12 cm was tried first and was hardly visible even at 3 m (td-da644b captures). Never more
# than BEVEL_MAX_SHARE of the height of a triangle at the edge, so small details (steps, frames, trims) keep their shape
# and no triangle flips.
BEVEL_WIDTH = {1: 0.25, 2: 0.45}
BEVEL_MAX_SHARE = 0.3
# Long edges (a building's corners and roof rims) get more: BEVEL_RUN_SHARE of the straight run of hard edges, up to
# BEVEL_MAX_WIDTH, so the rounding reads at the distance a whole building is seen from (25 cm was only visible within a
# few metres, td-da644b review).
BEVEL_RUN_SHARE = 0.06
BEVEL_MAX_WIDTH = {1: 0.6, 2: 0.9}
# A triangle whose smallest height is below this (metres) has no mapping across its width worth extending: the UV
# gradient there is rounding noise of its corners (slivers micrometres wide closing T-junctions, M05 5_VILL_C011 and
# M01 PRSN-GTOWER; extended over a bevel's centimetres it reached UVs hundreds of tiles away).
BEVEL_SOUND_HEIGHT = 1e-3
# Moved corners whose triangles' mappings differ by more than this (tiles) at the corner's new place get a vertex each.
BEVEL_UV_TOL = 1e-3
# Two hard edges at a corner whose inward directions differ by less than this (degrees) run on in almost one line (a
# corner edge kinked at a soft bend): the corner moves in by one width from both (bevel offsets).
BEVEL_KINK_COS = float(np.cos(np.radians(30.0)))
# A corner held on a line (open rim, concave edge) is put back onto it when the two-edge solve drifted off by less than
# this share of the bevel width (a sector bending softly between its triangles); more is a rough surface, left as solved.
BEVEL_HELD_DRIFT = 0.25
# A bottom rim: an open edge within this slope of level (rise over length) whose triangle rises from it by more than this
# share of the distance to its third corner (a wall or a buttress standing on the ground).
BEVEL_GROUND_SLOPE = 0.05
BEVEL_GROUND_RISE = 0.3


def is_building(name):
    return bool(BUILDING_RE.match(os.path.basename(name).lower()))


def _repaired(name, raw):
    """The building file as make_hd.py installs it: mgwep_ag_2.w3d gets the Weapons Factory monitor repair
    (hd_monitor.py) that make_hd.py writes to Data/, since the bevelled copy in Data/HD/meshes is loaded instead of it."""
    if name != 'mgwep_ag_2.w3d':
        return raw
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        'hd_monitor', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'hd_monitor.py'))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.build(raw)


def _mesh_names(raw):
    """Names of the top-level mesh chunks of a .w3d file (from their headers, without reading the arrays)."""
    names = []
    for t, o, s in chunks(raw):
        if t == MESH and s >= 8 + 24:
            sub, ln = struct.unpack_from('<II', raw, o + 8)
            if sub == HEADER3 and (ln & 0x7FFFFFFF) >= 24:
                names.append(cstr(raw[o + 16 + 8:o + 16 + 24]))
    return names


def holds_buildings(name, raw):
    """A terrain file with building shells: not itself a building, vehicle, prop or character model."""
    if is_building(name) or any(fnmatch.fnmatch(name, p) for p in SOURCES):
        return False
    return any(BUILDING_MESH_RE.match(n) for n in _mesh_names(raw))


# Campaign maps (M00..M13) name their buildings per mission (CH-E_WALL1, AR2-E_BARN004, COM^EXT08, ...) and split one
# house into many small meshes by material, next to rocks, cliffs and terrain in the same level file. Building meshes are
# picked by shape there (campaign_buildings): most of their area is exactly vertical wall (within WALL_NZ, about 3
# degrees; rocks, cliffs and mountains have almost none) and those walls stand at right angles to each other (within
# PICK_SQUARE_DEG of one direction modulo 90 degrees; carved stones and faceted rock walls are vertical but point every
# way). Flat meshes that touch such walls join them (roofs, floors, steps: at most PICK_PLANES directions), so the eaves
# are rounded too; meshes that touch each other are bevelled together, like the shells split by material above.
WALL_NZ = 0.05
PICK_WALL_SHARE = 0.5
PICK_WALL_AREA = 2.0
PICK_SQUARE_DEG = 5.0
PICK_SQUARE_SHARE = 0.6
PICK_PLANE_DEG = 5.0
PICK_PLANE_SHARE = 0.9
PICK_PLANES = 2
PICK_WELD = 0.01
# Campaign buildings are bevelled only where faces meet at more than this: box corners, eaves and frames (90 degrees). Their
# stone walls have ridged tops (two slopes meeting at about 60 degrees) whose plank and stone pictures already run at a
# grazing angle; a strip there smeared them into a comb of streaks (td-d165b9 captures, M03 village).
CAMPAIGN_BEVEL_DEG = 70.0
# Map files that are not looked at: models the vehicle and character groups own, and the cinematic and object files
# (x*: animated sets, o_*: barrels and billboards); a building inside one of them is not a level's building.
PICK_SKIP = ('x*.w3d', 'o_*.w3d', 'h_*.w3d')


def holds_campaign_buildings(name, raw):
    """A campaign map file whose building meshes are picked by shape: not a model of another group, with at least one
    wall mesh. M[GN]xxx names do not count there: the tutorial's level holds real MGBAR... shells, which the shape
    picks too, but M02's MNTTOP1+ is a mountain top."""
    if is_building(name) or any(fnmatch.fnmatch(name, p) for p in SOURCES + PICK_SKIP):
        return False
    for t, o, s in chunks(raw):
        if t == MESH:
            try:
                if is_wall_mesh(read_mesh(raw[o:o + 8 + s])):
                    return True
            except (KeyError, ValueError, struct.error):
                continue
    return False


# The campaign's map archives (M00_Tutorial.mix, M01.mix ... M13.mix); multiplayer maps are C&C_*.mix.
CAMPAIGN_ARCHIVE_RE = re.compile(r'^m\d\d.*\.mix$', re.IGNORECASE)


def map_files(data_dir, keep):
    """({lower name: bytes}, clashes) of the .w3d files of the campaign archives (CAMPAIGN_ARCHIVE_RE) that
    keep(name, bytes) accepts and that always*.dat does not hold. The game finds a generated file by its name alone, so
    a name that two archives (any map's) hold with different contents is left out and listed in clashes."""
    arcs = sorted(f for f in os.listdir(data_dir) if f.lower().endswith(('.mix', '.dat')))
    seen, found, shared = {}, {}, set()
    for arc in arcs:
        try:
            idx = mix_index(os.path.join(data_dir, arc))
        except (ValueError, OSError, struct.error) as e:
            print('skip', arc, e, flush=True)
            continue
        with open(os.path.join(data_dir, arc), 'rb') as f:
            for name, off, size in idx:
                key = name.lower()
                if not key.endswith('.w3d') or '\\' in key or '/' in key:
                    continue
                if arc.lower().startswith('always'):
                    shared.add(key)
                    continue
                f.seek(off)
                raw = f.read(size)
                seen.setdefault(key, set()).add(hashlib.sha1(raw).digest())
                if key not in found and CAMPAIGN_ARCHIVE_RE.match(arc) and keep(key, raw):
                    found[key] = raw
    clashes = {k for k in found if len(seen[k]) > 1}
    return {k: r for k, r in found.items() if k not in clashes and k not in shared}, clashes


def _shape(m):
    """(wall share, wall area, square share, planar share) of a mesh's triangle area (see campaign_buildings)."""
    pos, tris = m["pos"], m["tris"]
    fn = _face_normals(pos, tris)
    a = np.linalg.norm(fn, axis=1)
    total = a.sum()
    if total <= 0:
        return 0.0, 0.0, 0.0, 0.0
    n = fn / np.maximum(a, 1e-30)[:, None]
    wall = np.abs(n[:, 2]) < WALL_NZ
    wa = a[wall].sum()
    square = 0.0
    if wa > 0:
        # Four times the azimuth: walls at right angles to each other fall on one angle.
        q = 4 * np.arctan2(n[wall, 1], n[wall, 0])
        mean = np.angle((a[wall] * np.exp(1j * q)).sum())
        off = np.abs(np.angle(np.exp(1j * (q - mean))))
        square = a[wall][off <= np.radians(4 * PICK_SQUARE_DEG)].sum() / wa
    left, planar = np.ones(len(n), bool), 0.0
    for _ in range(PICK_PLANES):
        if not left.any():
            break
        i = np.flatnonzero(left)[np.argmax(a[left])]
        same = left & (n @ n[i] >= np.cos(np.radians(PICK_PLANE_DEG)))
        planar += a[same].sum()
        left &= ~same
    return wa / total, wa / 2, square, planar / total


def _pickable(m):
    return (len(m["tris"]) > 0 and not m["attr"] & FLAG_HIDDEN and not m["attr"] & FLAG_GEOMETRY_MASK)


def is_wall_mesh(m):
    """A mesh that is mostly upright walls at right angles to each other (campaign_buildings)."""
    if not _pickable(m):
        return False
    share, area, square, _ = _shape(m)
    return share >= PICK_WALL_SHARE and area >= PICK_WALL_AREA and square >= PICK_SQUARE_SHARE


def campaign_buildings(meshes):
    """{index: group} of the building meshes among [(index, read_mesh dict)] that lie in one space (bevel_w3d pick):
    wall meshes, the flat meshes that touch them and the rest of a named structure that has a wall mesh, grouped by
    touching (sharing a vertex position within PICK_WELD) and by structure name."""
    keys = {k: {tuple(p) for p in np.round(m["pos"] / PICK_WELD).astype(np.int64).tolist()} for k, m in meshes}
    walls = [k for k, m in meshes if is_wall_mesh(m)]
    if not walls:
        return {}
    near = set().union(*(keys[k] for k in walls))
    flat = [k for k, m in meshes if k not in walls and _pickable(m) and not keys[k].isdisjoint(near)
            and _shape(m)[3] >= PICK_PLANE_SHARE]
    # A structure named like the multiplayer shells (the tutorial's MGBAR^000...) comes whole once one of its meshes is
    # a wall mesh: their sloped and curved parts fail the shape test. M02's MNTTOP1+ has none.
    structure = {k: _structure(m["name"]) for k, m in meshes if BUILDING_MESH_RE.match(m["name"])}
    built = {structure[k] for k in walls if k in structure}
    named = [k for k, m in meshes if structure.get(k) in built and k not in walls and k not in flat and _pickable(m)]
    picked = sorted(walls + flat + named)
    pairs = [(i, j) for i in range(len(picked)) for j in range(i + 1, len(picked))
             if not keys[picked[i]].isdisjoint(keys[picked[j]])
             or (picked[i] in structure and structure[picked[i]] == structure.get(picked[j]))]
    lab = _labels(len(picked), np.array(pairs, np.int64).reshape(-1, 2))
    return {k: int(lab[i]) for i, k in enumerate(picked)}


def _sound(pos, tris):
    """Per triangle: its smallest height reaches BEVEL_SOUND_HEIGHT (its mapping may be extended over its plane)."""
    q = pos[tris]
    area2 = np.linalg.norm(np.cross(q[:, 1] - q[:, 0], q[:, 2] - q[:, 0]), axis=1)
    longest = np.max([np.linalg.norm(q[:, (i + 1) % 3] - q[:, i], axis=1) for i in range(3)], axis=0)
    return area2 >= BEVEL_SOUND_HEIGHT * np.maximum(longest, 1e-30)


def _uv_gradients(pos, tris, uvs):
    """Per triangle, the gradients (3-vectors in its plane) of every UV component of every stage in uvs: (nt, 2 *
    stages, 3). NaN for a triangle that is not _sound."""
    q = pos[tris]
    e1, e2 = q[:, 1] - q[:, 0], q[:, 2] - q[:, 0]
    g11, g12, g22 = (e1 * e1).sum(1), (e1 * e2).sum(1), (e2 * e2).sum(1)
    det = g11 * g22 - g12 * g12
    inv = 1 / np.where(det > 0, det, 1)
    out = []
    for uv in uvs:
        u = uv[tris]
        for k in range(2):
            d1, d2 = u[:, 1, k] - u[:, 0, k], u[:, 2, k] - u[:, 0, k]
            a = (g22 * d1 - g12 * d2) * inv
            b = (g11 * d2 - g12 * d1) * inv
            out.append(a[:, None] * e1 + b[:, None] * e2)
    g = np.stack(out, 1) if out else np.zeros((len(tris), 0, 3))
    g[~_sound(pos, tris) | (det <= 0)] = np.nan
    return g


def _labels(n, pairs):
    """Connected components of n items joined by pairs (k, 2): the smallest member's index per item."""
    lab = np.arange(n)
    if len(pairs) == 0:
        return lab
    u, v = pairs[:, 0], pairs[:, 1]
    while True:
        m = np.minimum(lab[u], lab[v])
        new = lab.copy()
        np.minimum.at(new, u, m)
        np.minimum.at(new, v, m)
        new = new[new]
        while True:
            nn = new[new]
            if np.array_equal(nn, new):
                break
            new = nn
        if np.array_equal(new, lab):
            return lab
        lab = new


def _closest_bary(p, a, b, c):
    """Barycentric coordinates (n, 3) of the point of each triangle abc nearest to p, and the distance to it."""
    e1, e2 = b - a, c - a
    g11, g12, g22 = (e1 * e1).sum(1), (e1 * e2).sum(1), (e2 * e2).sum(1)
    det = g11 * g22 - g12 * g12
    dp = p - a
    s1, s2 = (dp * e1).sum(1), (dp * e2).sum(1)
    inv = 1 / np.where(det > 1e-20, det, 1)
    be = (g22 * s1 - g12 * s2) * inv
    ga = (g11 * s2 - g12 * s1) * inv
    bary = np.stack([1 - be - ga, be, ga], 1)
    inside = (bary >= 0).all(1) & (det > 1e-20)
    best = np.where(inside[:, None], bary, 0.0)
    # Outside: the nearest point on the three sides.
    corners = (a, b, c)
    dist_best = np.full(len(p), np.inf)
    for i in range(3):
        j = (i + 1) % 3
        x, y = corners[i], corners[j]
        d = y - x
        t = np.clip(((p - x) * d).sum(1) / np.maximum((d * d).sum(1), 1e-30), 0, 1)
        q = x + t[:, None] * d
        dist = np.linalg.norm(p - q, axis=1)
        take = ~inside & (dist < dist_best)
        dist_best = np.where(take, dist, dist_best)
        bb = np.zeros((len(p), 3))
        bb[:, i] = 1 - t
        bb[:, j] = t
        best = np.where(take[:, None], bb, best)
    q = best[:, 0:1] * a + best[:, 1:2] * b + best[:, 2:3] * c
    return best, np.linalg.norm(p - q, axis=1)


def _uv_lookup(pos, tris, pid, fnu, part, P, src, uvt):
    """Where each new vertex (P, with src and uv_tri from bevel) takes its UVs from, without leaving the input triangles:
    (host_tri, host_bary): the input triangle at its place, around the same welded vertex, in the plane of uv_tri and
    of the same mesh (clamped to the nearest when none contains it); (own_tri, own_bary): the same among the triangles
    that use the vertex src itself, whose UVs at src are src's. -1 where uv_tri is -1."""
    n = len(P)
    host_t, own_t = np.full(n, -1, np.int64), np.full(n, -1, np.int64)
    host_b, own_b = np.zeros((n, 3)), np.zeros((n, 3))
    sel = np.where(uvt >= 0)[0]
    if not len(sel):
        return host_t, host_b, own_t, own_b
    nt = len(tris)
    # Triangles per welded vertex (CSR).
    wv = pid[tris].reshape(-1)
    wt = np.repeat(np.arange(nt), 3)
    order = np.argsort(wv, kind='stable')
    wv, wt = wv[order], wt[order]
    start = np.searchsorted(wv, np.arange(pid.max() + 2))
    key = pid[src[sel]]
    cnt = start[key + 1] - start[key]
    rows = np.repeat(np.arange(len(sel)), cnt)
    first = np.repeat(start[key], cnt)
    idx = first + (np.arange(cnt.sum()) - np.repeat(np.cumsum(cnt) - cnt, cnt))
    cand = wt[idx]
    v = sel[rows]
    ok = ((fnu[cand] * fnu[uvt[v]]).sum(1) > 0.999) & (part[tris[cand, 0]] == part[src[v]])
    ok |= cand == uvt[v]
    rows, cand, v = rows[ok], cand[ok], v[ok]
    # Several entries of one triangle (two corners welded together) only repeat.
    tc = tris[cand]
    bary, dist = _closest_bary(P[v], pos[tc[:, 0]], pos[tc[:, 1]], pos[tc[:, 2]])
    uses_src = (tc == src[v][:, None]).any(1)
    # Prefer a triangle that uses src (same UV chart there), then uv_tri, at equal distance.
    rank = dist + 1e-7 * (~uses_src) + 1e-8 * (cand != uvt[v])
    for want, t_out, b_out in ((np.ones(len(v), bool), host_t, host_b), (uses_src | (cand == uvt[v]), own_t, own_b)):
        r = np.where(want, rank, np.inf)
        o = np.lexsort((r, rows))
        o = o[np.isfinite(r[o])]
        firsts = o[np.r_[True, rows[o][1:] != rows[o][:-1]]] if len(o) else o
        t_out[v[firsts]] = cand[firsts]
        b_out[v[firsts]] = bary[firsts]
    return host_t, host_b, own_t, own_b


def _edge_runs(va, vb, pa, pb, n1, n2):
    """Per hard edge (welded ends va, vb at pa, pb; face normals n1, n2): the length of the straight run of hard edges it
    belongs to (edges joined at a shared end, in one line, between the same two planes)."""
    k = len(va)
    ln = np.linalg.norm(pb - pa, axis=1)
    d = (pb - pa) / np.maximum(ln, 1e-30)[:, None]
    by_v = {}
    for e in range(k):
        by_v.setdefault(int(va[e]), []).append(e)
        by_v.setdefault(int(vb[e]), []).append(e)
    pairs = []
    for es in by_v.values():
        for i in range(len(es)):
            for j in range(i + 1, len(es)):
                x, y = es[i], es[j]
                if abs(np.dot(d[x], d[y])) < 0.999:
                    continue
                same = np.dot(n1[x], n1[y]) > 0.999 and np.dot(n2[x], n2[y]) > 0.999
                swap = np.dot(n1[x], n2[y]) > 0.999 and np.dot(n2[x], n1[y]) > 0.999
                if same or swap:
                    pairs.append((x, y))
    lab = _labels(k, np.array(pairs, np.int64).reshape(-1, 2))
    total = np.zeros(k)
    np.add.at(total, lab, ln)
    return total[lab]


def _weld_near(P, tol):
    """Welded vertex id per vertex: points closer than tol (through chains of such) share one."""
    _, pid = np.unique(np.round(P, 5), axis=0, return_inverse=True)
    pid = pid.reshape(-1)
    first = np.zeros(pid.max() + 1, np.int64)
    first[pid] = np.arange(len(P))
    Q = P[first]
    cell = np.floor(Q / tol).astype(np.int64)
    grid = {}
    for i, c in enumerate(map(tuple, cell)):
        grid.setdefault(c, []).append(i)
    pairs = []
    offs = [(x, y, z) for x in (-1, 0, 1) for y in (-1, 0, 1) for z in (-1, 0, 1)]
    for i, c in enumerate(map(tuple, cell)):
        for o in offs:
            for j in grid.get((c[0] + o[0], c[1] + o[1], c[2] + o[2]), ()):
                if j > i and np.linalg.norm(Q[i] - Q[j]) < tol:
                    pairs.append((i, j))
    return _labels(len(Q), np.array(pairs, np.int64).reshape(-1, 2))[pid]


def _holes(P, T, origin, opos, tol=1e-3, max_len=8):
    """Triangles that close the small holes of a bevelled mesh (P, T): around each input vertex (origin: the welded input
    vertex each new vertex was made from, at opos[origin]), the open edges between its new vertices that form a closed
    loop, or a chain whose ends are joined along other open edges, straight or through a vertex left at the input
    vertex's place (a corner moved along a concave edge beside one that stayed: the T-junction is closed). Yields
    (three vertex ids, index of the triangle of T at the first edge, whose values the fill takes)."""
    # Welded to a centimetre: strip ends of two edges at one corner can miss each other by millimetres (their arcs are
    # computed apart); such a sliver is no hole, and it would branch the chain around the real one.
    wp = _weld_near(P, 0.01)
    a = T.reshape(-1)
    b = T[:, [1, 2, 0]].reshape(-1)
    owner = np.repeat(np.arange(len(T)), 3)
    wa, wb = wp[a], wp[b]
    key = np.stack([np.minimum(wa, wb), np.maximum(wa, wb)], 1)
    _, inv, cnt = np.unique(key, axis=0, return_inverse=True, return_counts=True)
    open_e = (cnt[inv.reshape(-1)] == 1) & (wa != wb)
    if not open_e.any():
        return
    oa, ob = P[a[open_e]], P[b[open_e]]                      # every open edge, for the T-junction test

    def on_open_edge(x):
        d = ob - oa
        t = np.clip(((x - oa) * d).sum(1) / np.maximum((d * d).sum(1), 1e-30), 0, 1)
        return (np.linalg.norm(oa + t[:, None] * d - x, axis=1) < tol).any()

    def along_open(p, q):
        return all(on_open_edge(p + f * (q - p)) for f in (0.25, 0.5, 0.75))
    at_place = {}                                             # rounded position -> a vertex there
    for i, k in enumerate(map(tuple, np.round(P, 4))):
        at_place.setdefault(k, i)
    local = open_e & (origin[a] == origin[b])
    groups = {}
    for r in np.where(local)[0]:
        groups.setdefault(int(origin[a[r]]), []).append(r)
    for rows in groups.values():
        nxt = {}
        for r in rows:
            nxt.setdefault(int(wa[r]), []).append(r)

        def closing(chain):
            """The hole's loop of vertex ids when the chain of open edges closes, else None."""
            vs = [int(a[chain[0]])] + [int(b[r]) for r in chain]
            if wp[vs[0]] == wp[vs[-1]]:
                return vs[:-1]
            p0, pk = P[vs[0]], P[vs[-1]]
            v = opos[origin[vs[0]]]
            there = at_place.get(tuple(np.round(v, 4)))
            if along_open(pk, p0):
                return vs
            if (there is not None and np.linalg.norm(pk - v) > tol and np.linalg.norm(p0 - v) > tol
                    and along_open(pk, v) and along_open(v, p0)):
                return vs + [there]
            return None
        used = set()
        for h in rows:
            if h in used:
                continue
            # The shortest chain from h that closes (several holes can share a corner: try each way on).
            found, paths = None, [[h]]
            while paths and found is None:
                grown = []
                for chain in paths:
                    if len(chain) >= 2:
                        loop = closing(chain)
                        if loop is not None:
                            found = (chain, loop)
                            break
                    if len(chain) < max_len:
                        for r in nxt.get(int(wb[chain[-1]]), ()):
                            if r not in used and r not in chain:
                                grown.append(chain + [r])
                paths = grown[:64]
            if found is None:
                continue
            chain, loop = found
            used.update(chain)
            if len(loop) < 3:
                continue
            # Every loop edge i -> i+1 is matched by i+1 -> i in a fan from loop[0].
            fan = [(loop[i + 1], loop[i], loop[0]) for i in range(1, len(loop) - 1)]
            for t in fan:
                q = P[list(t)]
                if np.linalg.norm(np.cross(q[1] - q[0], q[2] - q[0])) > 1e-10:
                    yield t, int(owner[chain[0]])


def _mapping_classes(vert, sector, face, offset, uv_grad):
    """Per triangle corner: the corner whose triangle's mapping it shares at its moved place (-1: not split). Corners of
    one (vertex, sector) share a mapping when their triangles' UVs differ by at most BEVEL_UV_TOL there; a triangle
    without a sound mapping (NaN gradients) joins the first."""
    cls = np.full(len(vert), -1, np.int64)
    if uv_grad is None or uv_grad.shape[1] == 0:
        return cls
    o = offset[sector]
    mv = np.where(np.linalg.norm(o, axis=1) > 0)[0]
    if not len(mv):
        return cls
    # UV change along the move, per corner, in its triangle's mapping (both start from the vertex's own UVs).
    along = np.einsum('ckx,cx->ck', uv_grad[face[mv]], o[mv])
    bad = np.isnan(along).any(1)
    order = np.lexsort((bad, sector[mv], vert[mv]))          # per (vertex, sector): sound triangles first
    groups = np.split(order, np.where(np.diff(vert[mv][order]) | np.diff(sector[mv][order]))[0] + 1)
    for g in groups:
        if len(g) == 1:
            continue
        reps = []
        for i in g:
            for r in reps:
                if bad[i] or bad[r] or np.abs(along[i] - along[r]).max() <= BEVEL_UV_TOL:
                    cls[mv[i]] = mv[r]
                    break
            else:
                reps.append(i)
                cls[mv[i]] = mv[i]
    return cls


def bevel(pos, nrm, tris, width, min_deg=BEVEL_DEG, max_share=BEVEL_MAX_SHARE, part=None, max_width=None,
          run_share=None, uv_grad=None):
    """Bevels the hard edges of a mesh. Returns None when it has none, else a dict:
    pos, nrm (new vertices), tris (new triangles), src (per new vertex: the input vertex whose per-vertex values it
    copies), uv_tri (per new vertex: the input triangle it was made from, -1: it stays where src is and copies its
    UVs), host_tri / host_bary and own_tri / own_bary (where its UVs come from, _uv_lookup), fixed (per new vertex: a hole
    fill's corner, whose UVs must agree with its uv_tri, the fill's parent), mix (per new vertex: up to four input vertices whose colours it averages), parent (per new triangle: the input
    triangle whose per-triangle values it takes), edges (number of bevelled edges).

    Hard edge: a convex edge of two triangles of consistent winding whose face normals differ by more than min_deg
    (concave ones, inner corners, stay sharp but still separate sectors). Around each welded vertex the triangles form
    sectors separated by such bent edges; a sector's corners move into the sector, `width` away
    from each hard edge bounding it (in the plane of the triangles), so flat walls stay in their planes and keep their
    texture in place. A strip of four triangles fills each hard edge (two halves, each mapped like its own face, the
    middle on the quarter-circle arc between the faces: rounded) and a
    fan fills the corners where several strips end. Sectors at an open or non-manifold edge, or crossed by a hard edge
    that ends inside them, do not move (the bevel tapers to nothing there), so nothing opens where the mesh is not closed.
    Strip and corner vertices take normals between the faces': the edge shades round.

    part: per input vertex, the mesh it belongs to, when several meshes in one space are bevelled together (a building
    shell is split by material, and its edges lie on the seams between the meshes). Every new triangle and its vertices
    belong to one side's mesh (src and parent of that mesh); colours are only averaged within a mesh.

    max_width: when given, an edge's width is run_share (BEVEL_RUN_SHARE) of the straight run of hard edges it is part
    of, between `width` and max_width.

    uv_grad: per input triangle, the gradients of its UVs (_uv_gradients). Triangles of one sector around a vertex agree
    on its UVs but may be mapped with different gradients (faces mapped one by one); a moved corner then gets a vertex
    per mapping (its uv_tri one of them), so every face keeps its texture exactly, with a small UV seam along the edge
    they share near the corner instead of one face's texture sliding."""
    pos = np.asarray(pos, np.float64)
    tris = np.asarray(tris, np.int64)
    nt = len(tris)
    if nt == 0:
        return None
    run_share = BEVEL_RUN_SHARE if run_share is None else run_share
    part = np.zeros(len(pos), np.int64) if part is None else np.asarray(part)
    pid = _weld(pos)
    fn = _face_normals(pos, tris)
    area2 = np.linalg.norm(fn, axis=1)
    fnu = fn / np.maximum(area2, 1e-30)[:, None]
    good = area2 > 1e-10
    a = tris.reshape(-1)
    b = tris[:, [1, 2, 0]].reshape(-1)
    face = np.repeat(np.arange(nt), 3)
    corner_a = np.arange(3 * nt)                                    # corner of a row's start
    corner_b = (face * 3 + (np.arange(3 * nt) % 3 + 1) % 3)         # corner of a row's end
    wa, wb = pid[a], pid[b]
    wkey = np.stack([np.minimum(wa, wb), np.maximum(wa, wb)], 1)
    _, wid = np.unique(wkey, axis=0, return_inverse=True)
    wid = wid.reshape(-1)
    count = np.bincount(wid)
    order = np.argsort(wid, kind='stable')
    start = np.concatenate([[0], np.cumsum(count)[:-1]])
    two = np.where(count == 2)[0]
    r1, r2 = order[start[two]], order[start[two] + 1]
    consistent = wa[r1] == wb[r2]                                   # opposite directions: same winding
    t1, t2 = face[r1], face[r2]
    cosang = (fnu[t1] * fnu[t2]).sum(1)
    bent = consistent & good[t1] & good[t2] & (cosang < np.cos(np.radians(min_deg))) & (t1 != t2)
    # Only convex edges get a strip. Concave ones (floor against wall, baseboards, inner corners) stay sharp: a fillet
    # there pulls one face's texture onto the other. They still separate sectors, so neither face moves across them.
    tri_pos = pos[tris]
    cx = (tri_pos[t2].mean(1) - pos[tris.reshape(-1)[r1]]) * fnu[t1]
    hard = bent & (cx.sum(1) < 0)
    if not hard.any():
        return None

    # Corners of the two triangles at each end of a two-triangle edge (r2 runs the other way when consistent).
    c1a, c1b = corner_a[r1], corner_b[r1]
    c2a = np.where(consistent, corner_b[r2], corner_a[r2])          # r2's corner at r1's start
    c2b = np.where(consistent, corner_a[r2], corner_b[r2])
    soft = ~bent
    pairs = np.concatenate([np.stack([c1a[soft], c2a[soft]], 1), np.stack([c1b[soft], c2b[soft]], 1)])
    sector = _labels(3 * nt, pairs)
    pinned = np.zeros(3 * nt, bool)
    loose = np.where(count[wid] > 2)[0]                             # rows of non-manifold edges
    pinned[corner_a[loose]] = True
    pinned[corner_b[loose]] = True
    rim = np.where(count[wid] == 1)[0]                              # rows of open edges
    # A bottom rim (a level open edge whose triangle rises from it: a building standing on the ground) pins its
    # corners, so the bevel tapers to nothing there. Run down to it at full width, the strips cut the footprint's
    # corners away and showed the bare ground the building covered (a light wedge at the Islands refinery buttress
    # foot, td-1b5463). Other open rims hold their corners on their line (below).
    rz = pos[b[rim], 2] - pos[a[rim], 2]
    rlen = np.linalg.norm(pos[b[rim]] - pos[a[rim]], axis=1)
    rise = pos[tris.reshape(-1)[(face[rim] * 3 + (rim % 3 + 2) % 3)], 2] - pos[a[rim], 2]
    third_d = np.linalg.norm(pos[tris.reshape(-1)[(face[rim] * 3 + (rim % 3 + 2) % 3)]] - pos[a[rim]], axis=1)
    ground = (np.abs(rz) < BEVEL_GROUND_SLOPE * np.maximum(rlen, 1e-30)) & (rise > BEVEL_GROUND_RISE * third_d)
    pinned[corner_a[rim[ground]]] = True
    pinned[corner_b[rim[ground]]] = True
    bad2 = ~consistent | (t1 == t2)                                 # two triangles, but no clean surface
    for cc in (c1a, c1b, c2a, c2b):
        pinned[cc[bad2]] = True
    pinned[np.repeat(~good, 3)] = True

    # Inward directions of the hard edges per sector (at each end, in each of the two triangles).
    tri_corner_pos = pos[tris].reshape(-1, 3)                      # corner k at tri_corner_pos[k]
    third = face * 3 + (np.arange(3 * nt) % 3 + 2) % 3

    def inward(corner, other_corner, tri_third):
        x = tri_corner_pos[corner]
        e = tri_corner_pos[other_corner] - x
        e /= np.maximum(np.linalg.norm(e, axis=1, keepdims=True), 1e-30)
        z = tri_corner_pos[tri_third] - x
        d = z - (z * e).sum(1, keepdims=True) * e
        return d / np.maximum(np.linalg.norm(d, axis=1, keepdims=True), 1e-30)
    hr1, hr2 = r1[hard], r2[hard]
    h1a, h1b, h2a, h2b = c1a[hard], c1b[hard], c2a[hard], c2b[hard]
    third1, third2 = third[hr1], third[hr2]
    # Width per hard edge: grows with the straight run of hard edges it is part of (a long building corner is cut
    # into several triangle edges), from `width` to max_width.
    run = _edge_runs(pid[tris.reshape(-1)[h1a]], pid[tris.reshape(-1)[h1b]], tri_corner_pos[h1a],
                     tri_corner_pos[h1b], fnu[t1[hard]], fnu[t2[hard]])
    wh = np.full(len(h1a), float(width)) if max_width is None else np.clip(run_share * run, width, max(width, max_width))
    hard_dirs = [(h1a, inward(h1a, h1b, third1)), (h1b, inward(h1b, h1a, third1)),
                 (h2a, inward(h2a, h2b, third2)), (h2b, inward(h2b, h2a, third2))]
    # Concave edges and open rims bounding a sector hold its corner on their line (width 0): moved straight in from a
    # hard edge, a corner whose face meets the hard edge at another angle than 90 degrees would leave them and open a
    # crack (a ramp against a wall, td-da644b), and on a rim the bevel now runs down to the end instead of tapering off.
    cc = bent & ~hard
    k1a, k1b, k2a, k2b = c1a[cc], c1b[cc], c2a[cc], c2b[cc]
    kt1, kt2 = third[r1[cc]], third[r2[cc]]
    held = []
    for x, y, z in ((k1a, k1b, kt1), (k1b, k1a, kt1), (k2a, k2b, kt2), (k2b, k2a, kt2),
                    (corner_a[rim], corner_b[rim], third[rim]), (corner_b[rim], corner_a[rim], third[rim])):
        e = tri_corner_pos[y] - tri_corner_pos[x]
        held.append((x, inward(x, y, z), np.zeros(len(x)), e / np.maximum(np.linalg.norm(e, axis=1, keepdims=True), 1e-30)))
    # A hard edge with both sides in one sector at an end (it ends inside a smooth region): that sector stays.
    for x1, x2 in ((h1a, h2a), (h1b, h2b)):
        same = sector[x1] == sector[x2]
        pinned[x1[same]] = True
        pinned[x2[same]] = True
    spin = np.zeros(3 * nt, bool)
    np.logical_or.at(spin, sector, pinned)
    # Room per sector: a share of the smallest height of its triangles over the moving corner.
    p0, p1, p2 = tri_corner_pos[corner_a], tri_corner_pos[corner_b], tri_corner_pos[third]
    opp = np.linalg.norm(p2 - p1, axis=1)
    height = np.repeat(area2, 3) / np.maximum(opp, 1e-30)
    room = np.full(3 * nt, np.inf)
    np.minimum.at(room, sector, height)

    def offsets(wa, wb):
        """Corner offset per sector for hard edge widths wa (end a) and wb (end b), and the share of them each sector
        could take (1, or less where its room or its other edges hold it)."""
        dirs = {}
        for (cs, ds), ws in zip(hard_dirs, (wa, wb, wa, wb)):
            for c, d, w in zip(cs, ds, ws):
                dirs.setdefault(sector[c], []).append((d, w, None))
        for cs, ds, ws, es in held:
            for c, d, w, e in zip(cs, ds, ws, es):
                dirs.setdefault(sector[c], []).append((d, w, e))
        off = np.zeros((3 * nt, 3))
        share = np.ones(3 * nt)
        for s_, ds in dirs.items():
            if spin[s_]:
                share[s_] = 0
                continue
            uniq = []                               # [direction, width]: parallel edges take the wider
            for d, w, e in ds:
                for u in uniq:
                    if np.dot(d, u[0]) > 0.9999:
                        u[1] = max(u[1], w)
                        if u[2] is None:
                            u[2] = e
                        break
                else:
                    uniq.append([d, w, e])
            if len(uniq) == 1:
                o = uniq[0][1] * uniq[0][0]
            elif len(uniq) == 2:
                (d1, w1, e1), (d2, w2, e2) = uniq
                c = float(np.dot(d1, d2))
                if 1 + c < 0.2:
                    share[s_] = 0
                    continue
                if c > BEVEL_KINK_COS:
                    # Two edges that run on in almost one line (a corner edge kinked at a soft bend, the AGT's base):
                    # with different widths their offset lines cross far along the edge (a metre at 3 degrees), so
                    # both take the wider and the corner moves in on the bisector.
                    w1 = w2 = max(w1, w2)
                # The point w1 in from the first edge and w2 from the second: o.d1 = w1, o.d2 = w2.
                o = ((w1 - c * w2) * d1 + (w2 - c * w1) * d2) / (1 - c * c)
                # A held line (an open rim, a concave edge) keeps the corner on it exactly: along its own direction.
                # Where the sector bends softly between the two triangles, o above drifts off the line (a rim corner
                # of the Islands refinery rose 6 cm off the ground, td-1b5463). Only that drift is corrected: in a
                # sharply bent sector (rough rock) the line can run far from the solve and would slide the corner off.
                for (dh, wh_, eh), (do, wo) in (((d1, w1, e1), (d2, w2)), ((d2, w2, e2), (d1, w1))):
                    if eh is not None and wh_ == 0 and wo > 0:
                        along = eh if np.dot(eh, do) >= 0 else -eh
                        dn = float(np.dot(along, do))
                        if dn > 0.2 and np.linalg.norm(wo / dn * along - o) < BEVEL_HELD_DRIFT * wo:
                            o = wo / dn * along
                        break
            else:
                share[s_] = 0
                continue
            lim = max_share * room[s_]
            ln = np.linalg.norm(o)
            if ln > lim:
                share[s_] = lim / ln
                o *= lim / ln
            off[s_] = o
        return off, share
    # Both halves of a strip as wide as the narrower side allows: where one side cannot move as far (a thin trim beside a
    # wall), the other would stretch a sliver of the trim's texture over a wide half (streaks, td-da644b).
    _, share = offsets(wh, wh)
    wa = wh * np.minimum(share[sector[h1a]], share[sector[h2a]])
    wb = wh * np.minimum(share[sector[h1b]], share[sector[h2b]])
    offset, _ = offsets(wa, wb)

    # Moved corners: one new vertex per (input vertex, sector, mapping).
    vert = tris.reshape(-1)
    mapping = _mapping_classes(vert, sector, face, offset, uv_grad)
    key = np.stack([vert, sector, mapping], 1)
    uk, first_corner, cvid = np.unique(key, axis=0, return_index=True, return_inverse=True)
    cvid = cvid.reshape(-1)
    nv0 = len(uk)
    moved = np.linalg.norm(offset[uk[:, 1]], axis=1) > 0
    out_pos = [pos[uk[:, 0]] + offset[uk[:, 1]]]
    out_nrm = [np.asarray(nrm, np.float64)[uk[:, 0]]]
    out_src = [uk[:, 0]]
    out_uvt = [np.where(moved, face[np.where(uk[:, 2] >= 0, uk[:, 2], first_corner)], -1)]
    out_mix = [np.repeat(uk[:, 0:1], 4, 1)]
    out_tris = [cvid.reshape(-1, 3)]
    out_parent = [np.arange(nt)]
    nrm_in = np.asarray(nrm, np.float64)
    nxt = [nv0]

    def add(p, n, src, uvt, mix):
        k = len(p)
        mix = np.asarray(mix).reshape(k, -1)
        mix = np.concatenate([mix, np.repeat(mix[:, :1], 4 - mix.shape[1], 1)], 1) if mix.shape[1] < 4 else mix[:, :4]
        out_pos.append(np.asarray(p, np.float64).reshape(k, 3))
        nn = np.asarray(n, np.float64).reshape(k, 3)
        out_nrm.append(nn / np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-30))
        out_src.append(np.asarray(src).reshape(k))
        out_uvt.append(np.asarray(uvt).reshape(k))
        out_mix.append(mix)
        ids = np.arange(nxt[0], nxt[0] + k)
        nxt[0] += k
        return ids
    P = np.concatenate(out_pos)
    N = nrm_in[uk[:, 0]]

    # Strips: per hard edge and end, the moved corners of both sides and the middle on the arc, twice (one per side).
    n1, n2 = fnu[t1[hard]], fnu[t2[hard]]
    ref = n1 + n2
    refu = ref / np.maximum(np.linalg.norm(ref, axis=1, keepdims=True), 1e-30)
    convex = ((pos[tris[t2[hard]]].mean(1) - tri_corner_pos[h1a]) * n1).sum(1) < 0
    half = np.arccos(np.clip((n1 * n2).sum(1), -1, 1)) / 2           # half the bend
    # Open rims: per welded vertex the direction of an open edge through it (a building's bottom rim on the ground).
    # A strip ending at a rim keeps its middle in the plane of the rim and the strip's ends (both held on the ground's
    # lines): the faces' bisector leans out of it where a face is not square to the rim (a sloped buttress), and lifted
    # the strip's foot off the ground, a light sliver under it (td-1b5463).
    rim_d = np.zeros((pid.max() + 1, 3))
    if len(rim):
        ed = pos[b[rim]] - pos[a[rim]]
        ed /= np.maximum(np.linalg.norm(ed, axis=1, keepdims=True), 1e-30)
        rim_d[pid[a[rim]]] = ed
        rim_d[pid[b[rim]]] = ed
    ends = []
    for x1, x2 in ((h1a, h2a), (h1b, h2b)):
        v1, v2 = cvid[x1], cvid[x2]
        q1, q2 = P[v1], P[v2]
        w = 0.5 * (np.linalg.norm(q1 - tri_corner_pos[x1], axis=1) + np.linalg.norm(q2 - tri_corner_pos[x2], axis=1))
        r = w / np.maximum(np.tan(half), 1e-6)
        h = r * (1 - np.cos(half))
        chord = q2 - q1
        rn = np.cross(rim_d[pid[vert[x1]]], chord)
        ln = np.linalg.norm(rn, axis=1, keepdims=True)
        rn = np.where(ln > 0.1 * np.linalg.norm(chord, axis=1, keepdims=True), rn / np.maximum(ln, 1e-30), 0.0)
        out = refu - (refu * rn).sum(1, keepdims=True) * rn
        out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-30)
        mid = (q1 + q2) / 2 + np.where(convex, 1.0, -1.0)[:, None] * h[:, None] * out
        mn = N[v1] + N[v2]
        same = part[vert[x1]] == part[vert[x2]]
        m1 = add(mid, mn, vert[x1], face[x1], np.stack([vert[x1], np.where(same, vert[x2], vert[x1])], 1))
        m2 = add(mid, mn, vert[x2], face[x2], np.stack([vert[x2], np.where(same, vert[x1], vert[x2])], 1))
        ends.append((v1, v2, m1, m2))
    (a1, a2, ma1, ma2), (b1, b2, mb1, mb2) = ends
    tt1, tt2 = t1[hard], t2[hard]
    strip = [(np.stack([a1, b1, mb1], 1), tt1), (np.stack([a1, mb1, ma1], 1), tt1),
             (np.stack([ma2, mb2, b2], 1), tt2), (np.stack([ma2, b2, a2], 1), tt2)]
    new_tris, new_parent, new_ref = [], [], []
    for tri, par in strip:
        new_tris.append(tri)
        new_parent.append(par)
        new_ref.append(ref)

    # Corner fans: around each welded vertex, a centre joined to every strip end there.
    seg_v = np.concatenate([pid[tris.reshape(-1)[h1a]], pid[tris.reshape(-1)[h1b]]])
    seg = list(zip(np.concatenate([a1, b1]), np.concatenate([ma1, mb1]), np.concatenate([tt1, tt1]),
                   np.concatenate([a2, b2]), np.concatenate([ma2, mb2]), np.concatenate([tt2, tt2]),
                   np.concatenate([ref, ref])))
    by_v = {}
    for k, v in enumerate(seg_v):
        by_v.setdefault(int(v), []).append(k)
    Pall = np.concatenate(out_pos)
    Nall = np.concatenate(out_nrm)
    Sall = np.concatenate(out_src)
    for v, ks in by_v.items():
        # Strip ends that coincide (a straight hard edge running on through v, split in two) need no corner.
        seen, distinct = set(), []
        for k in ks:
            key = tuple(np.round(np.concatenate([Pall[seg[k][0]], Pall[seg[k][1]], Pall[seg[k][3]]]), 6))
            if key not in seen:
                seen.add(key)
                distinct.append(k)
        ks = distinct
        if len(ks) < 2:
            continue
        ring = sorted({int(x) for k in ks for x in (seg[k][0], seg[k][1], seg[k][3], seg[k][4])})
        cen = Pall[ring].mean(0)
        refv = sum(seg[k][6] for k in ks)
        nc = sum(Nall[seg[k][0]] + Nall[seg[k][3]] for k in ks)
        srcs = [int(x) for x in Sall[[seg[k][0] for k in ks] + [seg[k][3] for k in ks]]]

        def centre(src, tri):
            mix = [x for x in srcs if part[x] == part[src]]
            return add(cen[None], nc[None], src, tri, [(mix * 4)[:4]])[0]
        for k in ks:
            p1, m1, tp1, p2, m2, tp2, _ = seg[k]
            c1 = centre(int(Sall[p1]), tp1)
            c2 = centre(int(Sall[p2]), tp2)
            new_tris.append(np.array([[c1, p1, m1]]))
            new_parent.append(np.array([tp1]))
            new_ref.append(refv[None])
            new_tris.append(np.array([[c2, m2, p2]]))
            new_parent.append(np.array([tp2]))
            new_ref.append(refv[None])

    Pall = np.concatenate(out_pos)
    T = np.concatenate(new_tris)
    R = np.concatenate(new_ref)
    par = np.concatenate(new_parent)
    tn = _face_normals(Pall, T)
    flip = (tn * R).sum(1) < 0
    T[flip] = T[flip][:, [0, 2, 1]]
    keep = np.linalg.norm(tn, axis=1) > 1e-10
    out_tris.append(T[keep])
    out_parent.append(par[keep])

    # Holes where a strip ends beside a corner that did not move (a concave neighbour, a pinned sector): fanned shut.
    # A fill joins corners of different faces, whose mappings can lie tiles apart (faces mapped one by one, M03
    # 3_VILLAGE006): every corner is a copy of its own, and one whose UVs disagree with the fill's parent triangle is
    # mapped by that triangle alone (fixed, _bevel_write), so the fill shows one piece of the picture instead of
    # stretching tiles of it over a few centimetres.
    allT, allpar = np.concatenate(out_tris), np.concatenate(out_parent)
    Pall, Nall, Sall = np.concatenate(out_pos), np.concatenate(out_nrm), np.concatenate(out_src)
    Mall = np.concatenate(out_mix)
    fill_t, fill_p, fixed = [], [], []
    opos = np.zeros((pid.max() + 1, 3))
    opos[pid] = pos
    for tri_ids, owner in _holes(Pall, allT, pid[Sall], opos):
        pt = allpar[owner]
        own = part[tris[pt, 0]]
        s0 = int(Sall[allT[owner, 0]])
        ids = []
        for x in tri_ids:
            if part[Sall[x]] == own:
                ids.append(add(Pall[x][None], Nall[x][None], int(Sall[x]), pt, Mall[x][None])[0])
            else:                                    # a corner of another mesh: a copy of it in this one
                ids.append(add(Pall[x][None], Nall[x][None], s0, pt, [[s0]])[0])
            fixed.append(ids[-1])
        fill_t.append(ids)
        fill_p.append(pt)
    if fill_t:
        out_tris.append(np.array(fill_t, np.int64))
        out_parent.append(np.array(fill_p, np.int64))
    Pall = np.concatenate(out_pos)
    src_all, uvt_all = np.concatenate(out_src), np.concatenate(out_uvt)
    host_t, host_b, own_t, own_b = _uv_lookup(pos, tris, pid, fnu, part, Pall, src_all, uvt_all)
    fix = np.zeros(len(Pall), bool)
    fix[fixed] = True
    return {"pos": Pall, "nrm": np.concatenate(out_nrm), "tris": np.concatenate(out_tris),
            "src": src_all, "uv_tri": uvt_all, "mix": np.concatenate(out_mix),
            "host_tri": host_t, "host_bary": host_b, "own_tri": own_t, "own_bary": own_b, "fixed": fix,
            "parent": np.concatenate(out_parent), "edges": int(hard.sum())}


def _alpha_tested(root):
    sh = next((n for n in root.kids if n.typ == SHADERS), None)
    if sh is None:
        return False
    return any(sh.data[i * SHADER_SIZE + SHADER_ALPHA_TEST] != 0 for i in range(len(sh.data) // SHADER_SIZE))


def _bevel_check(raw):
    """(mesh, None) for a mesh chunk bevel_meshes may change, else (mesh, reason)."""
    m = read_mesh(raw)
    root = m["node"]
    nt, nv = len(m["tris"]), len(m["pos"])
    if m["attr"] & FLAG_HIDDEN:
        return m, "hidden"
    geo = m["attr"] & FLAG_GEOMETRY_MASK
    if geo != 0:
        return m, f"geometry type 0x{geo >> 16:X}"
    if nt == 0 or m["nrm"] is None or len(m["nrm"]) != nv:
        return m, "no triangles or normals"
    if blended_tris(root).any():
        return m, "blended"
    if _alpha_tested(root):
        return m, "alpha test"
    try:
        _check_supported(root, nv, nt)
    except Unsupported as e:
        return m, str(e)
    return m, None


def _texcoords(m):
    """The per-vertex UV arrays of every texture stage of mesh m."""
    nv = len(m["pos"])
    out = []
    for p in _passes(m["node"].kids):
        for n in p.kids:
            if n.typ == STAGE and n.sub:
                for st in n.kids:
                    if st.typ == TEXCOORDS and len(st.data) == 8 * nv:
                        out.append(np.frombuffer(st.data, '<f4').reshape(-1, 2).astype(np.float64))
    return out


def _bevel_write(m, newp, nrm, tris, src, uvt, mix, parent, host, own, fixed=None):
    """The mesh chunk of m with the bevelled geometry (local indices); per-vertex and per-triangle arrays follow.
    host, own: (triangle, barycentrics) per new vertex, local, as bevel's host_tri / own_tri. fixed: per new vertex,
    a hole fill's corner (bevel's fixed), mapped by uv_tri alone where its UVs would disagree with it."""
    root = m["node"]
    pos_in, tris_in = m["pos"], m["tris"]
    nt, nv = len(tris_in), len(pos_in)
    v_avg, v_first, t_rep = [], [], []
    for p in _passes(root.kids):
        for n in p.kids:
            if n.typ == VMAT_IDS and len(n.data) == 4 * nv and nv != 1:
                v_first.append(n)
            elif n.typ == SHADER_IDS and len(n.data) == 4 * nt and nt != 1:
                t_rep.append(n)
            elif n.typ in (DCG, DIG, SCG):
                v_avg.append(n)
            elif n.typ == STAGE and n.sub:
                for s in n.kids:
                    if s.typ == TEXCOORDS:
                        v_avg.append(s)
                    elif s.typ == TEX_IDS and len(s.data) == 4 * nt and nt != 1:
                        t_rep.append(s)
    sel = np.where(uvt >= 0)[0]
    for node in v_avg:
        if node.typ == TEXCOORDS:
            uv = np.frombuffer(node.data, '<f4').reshape(-1, 2).astype(np.float64)
            out = uv[src].copy()
            if len(sel):
                # In an atlas (the lightmaps: a patch per few triangles, where a triangle's mapping extended over its
                # plane reads the next patch or empty atlas) the triangle at the new place gives the UVs when its patch
                # runs on from src's (texture stays in place), else the nearest point of a triangle that uses src. In a
                # tiled picture the plane mapping of the triangle the vertex was made from (uv_tri).
                ht, hb = host[0][sel], host[1][sel]
                ot, ob = own[0][sel], own[1][sel]
                at_host = (uv[tris_in[ht]] * hb[:, :, None]).sum(1)
                at_own = (uv[tris_in[ot]] * ob[:, :, None]).sum(1)
                # The mapping of src's triangle, extended: equal to the host's where the patch runs on.
                tt = tris_in[ot]
                q0, q1, q2 = pos_in[tt[:, 0]], pos_in[tt[:, 1]], pos_in[tt[:, 2]]
                e1, e2 = q1 - q0, q2 - q0
                d1, d2 = uv[tt[:, 1]] - uv[tt[:, 0]], uv[tt[:, 2]] - uv[tt[:, 0]]
                g11, g12, g22 = (e1 * e1).sum(1), (e1 * e2).sum(1), (e2 * e2).sum(1)
                det = g11 * g22 - g12 * g12
                hp = (pos_in[tris_in[ht]] * hb[:, :, None]).sum(1)
                dp = hp - q0
                s1, s2 = (dp * e1).sum(1), (dp * e2).sum(1)
                inv = 1 / np.where(det > 1e-12, det, 1)
                al = (g22 * s1 - g12 * s2) * inv
                be = (g11 * s2 - g12 * s1) * inv
                ext = uv[tt[:, 0]] + al[:, None] * d1 + be[:, None] * d2
                runs_on = (det > 1e-12) & (np.abs(ext - at_host).max(1) < 1e-3)
                # A tiled picture (UVs beyond 0..1) wraps: src's triangle's mapping extended over its plane is right there,
                # and clamping into a triangle would smear the picture across the strip (streaks on a plain wall).
                # Only an atlas (every UV in 0..1: the lightmaps) is clamped.
                atlas = bool(((uv >= -1e-3) & (uv <= 1 + 1e-3)).all())
                tri_e = tris_in[uvt[sel]]
                sound = _sound(pos_in, tri_e)
                r0, r1, r2 = pos_in[tri_e[:, 0]], pos_in[tri_e[:, 1]], pos_in[tri_e[:, 2]]
                f1, f2 = r1 - r0, r2 - r0
                h11, h12, h22 = (f1 * f1).sum(1), (f1 * f2).sum(1), (f2 * f2).sum(1)
                hdet = h11 * h22 - h12 * h12
                hinv = 1 / np.where(hdet > 1e-12, hdet, 1)
                dq = newp[sel] - r0
                t1, t2 = (dq * f1).sum(1), (dq * f2).sum(1)
                ga = (h22 * t1 - h12 * t2) * hinv
                gb = (h11 * t2 - h12 * t1) * hinv
                u0 = uv[tri_e[:, 0]]
                plane = u0 + ga[:, None] * (uv[tri_e[:, 1]] - u0) + gb[:, None] * (uv[tri_e[:, 2]] - u0)
                if atlas:
                    got = np.where(runs_on[:, None], at_host, at_own)
                else:
                    # bevel gave every moved corner a uv_tri of its own triangle's mapping (one vertex per mapping): that
                    # triangle's plane mapping keeps its texture exactly in place, where the triangle at the new place
                    # may be a neighbour mapped otherwise (M05 CATH-INT012, 5_VILL_K016). A sliver's is not extended.
                    got = np.where(sound[:, None], plane, np.where(runs_on[:, None], at_host, at_own))
                if fixed is not None:
                    # A hole fill's corner whose UVs disagree with the fill's parent (uv_tri): the parent's mapping, in
                    # an atlas (or for a sliver parent) at the point of the parent nearest the corner, so the fill does
                    # not span two charts.
                    far = fixed[sel] & (hdet > 1e-12) & (np.abs(got - plane).max(1) > 1e-3)
                    if far.any():
                        cb, _ = _closest_bary(newp[sel][far], r0[far], r1[far], r2[far])
                        near = (uv[tri_e[far]] * cb[:, :, None]).sum(1)
                        clamp = atlas | ~sound[far]
                        got[far] = np.where(clamp[:, None], near, plane[far])
                out[sel] = got
            node.data = out.astype('<f4').tobytes()
        else:
            col = np.frombuffer(node.data, np.uint8).reshape(-1, 4).astype(np.int64)
            node.data = np.round(col[mix].mean(1)).clip(0, 255).astype(np.uint8).tobytes()
    for node in v_first:
        node.data = np.frombuffer(node.data, '<u4')[src].astype('<u4').tobytes()
    for node in t_rep:
        node.data = np.frombuffer(node.data, '<u4')[parent].tobytes()
    p32 = newp.astype(np.float32)
    fn = _face_normals(p32.astype(np.float64), tris)
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-30)
    tri = np.zeros(len(tris), TRI_DTYPE)
    tri['v'] = tris
    tri['a'] = m["surface"][parent]
    tri['n'] = fn
    tri['d'] = (fn * p32[tris[:, 0]]).sum(1)
    hdr = bytearray(next(n for n in root.kids if n.typ == HEADER3).data)
    struct.pack_into('<II', hdr, 40, len(tris), len(newp))
    lo, hi = p32.min(0), p32.max(0)
    cen = (lo + hi) / 2
    struct.pack_into('<3f3f3ff', hdr, 76, *lo, *hi, *cen, float(np.linalg.norm(p32 - cen, axis=1).max()))
    data = {HEADER3: bytes(hdr), VERTICES: p32.tobytes(), NORMALS: nrm.astype('<f4').tobytes(),
            TRIANGLES: tri.tobytes(), SHADE: np.arange(len(newp), dtype='<u4').tobytes()}
    kids = []
    for n in root.kids:
        if n.typ == AABTREE:          # indexes the old triangles; the game builds one for a colliding mesh without
            continue
        if n.typ in data:
            n.data = data[n.typ]
        kids.append(n)
    root.kids = kids
    return root.bytes()


def bevel_meshes(raws, width, min_deg=BEVEL_DEG, max_width=None):
    """Bevels mesh chunks that lie in one space together (the meshes of one building: their edges run along the seams
    between them). Returns [(bytes, info)] in order, as subdivide_mesh; a mesh is returned unchanged when skipped (info
    "skipped": reason) or when no bevel touched it ("no hard edges"). Collision flags are kept (the game takes the
    collision shape from the original file)."""
    results = [None] * len(raws)
    meshes, live = [], []
    for i, raw in enumerate(raws):
        m, reason = _bevel_check(raw)
        nt = len(m["tris"])
        info = {"tris_in": nt, "tris_out": nt, "skipped": reason}
        if width <= 0:
            info["skipped"] = "width 0"
        results[i] = (raw, info)
        if info["skipped"] is None:
            meshes.append(m)
            live.append(i)
    if not meshes:
        return results
    offs = np.concatenate([[0], np.cumsum([len(m["pos"]) for m in meshes])])
    toffs = np.concatenate([[0], np.cumsum([len(m["tris"]) for m in meshes])])
    pos = np.vstack([m["pos"] for m in meshes])
    nrm = np.vstack([m["nrm"] for m in meshes])
    tris = np.vstack([m["tris"] + offs[k] for k, m in enumerate(meshes)])
    part = np.repeat(np.arange(len(meshes)), np.diff(offs))
    grads = [_uv_gradients(m["pos"], m["tris"], _texcoords(m)) for m in meshes]
    width_g = max(g.shape[1] for g in grads)
    uv_grad = np.concatenate([np.concatenate([g, np.zeros((len(g), width_g - g.shape[1], 3))], 1) for g in grads])
    res = bevel(pos, nrm, tris, width, min_deg, part=part, max_width=max_width, uv_grad=uv_grad)
    for k, (m, i) in enumerate(zip(meshes, live)):
        info = results[i][1]
        if res is None:
            info["skipped"] = "no hard edges"
            continue
        vsel = np.where(part[res["src"]] == k)[0]
        tsel = np.where((res["parent"] >= toffs[k]) & (res["parent"] < toffs[k + 1]))[0]
        local = np.full(len(res["pos"]), -1, np.int64)
        local[vsel] = np.arange(len(vsel))
        T = local[res["tris"][tsel]]
        parent = res["parent"][tsel] - toffs[k]
        if (T < 0).any():
            raise AssertionError("bevel: a triangle uses another mesh's vertex")
        # Unchanged: the same triangles and every vertex where it was.
        moved = len(T) != len(m["tris"]) or not np.allclose(res["pos"][vsel], m["pos"][res["src"][vsel] - offs[k]])
        if not moved:
            info["skipped"] = "no hard edges"
            continue
        # Keep only the vertices the mesh's triangles use (a moved corner of a sector may be unused here).
        used = np.unique(T)
        remap = np.full(len(vsel), -1, np.int64)
        remap[used] = np.arange(len(used))
        g = vsel[used]
        loc = lambda t: np.where(t >= 0, t - toffs[k], -1)
        uvt = loc(res["uv_tri"][g])
        out = _bevel_write(m, res["pos"][g], res["nrm"][g], remap[T], res["src"][g] - offs[k], uvt,
                           res["mix"][g] - offs[k], parent, (loc(res["host_tri"][g]), res["host_bary"][g]),
                           (loc(res["own_tri"][g]), res["own_bary"][g]), res["fixed"][g])
        info["tris_out"] = len(T)
        info["edges"] = res["edges"]
        results[i] = (out, info)
    return results


def bevel_mesh(raw, width, min_deg=BEVEL_DEG, max_width=None):
    """bevel_meshes for one mesh chunk."""
    return bevel_meshes([raw], width, min_deg, max_width)[0]


def _structure(name):
    """The structure a terrain mesh belongs to: MGBAR^005 -> MGBAR."""
    return name[:5].upper()


def bevel_w3d(raw, width, min_deg=BEVEL_DEG, only=None, max_width=None, pick=None):
    """Bevels the meshes of a building .w3d file (only: a pattern the mesh name must match, for terrain files: there the
    meshes of each structure, by the first five letters of their names, are bevelled together; in a building file all
    meshes on one bone of its HLOD). pick(list of (index, read_mesh dict) on one bone) -> {index: group}: the meshes to
    bevel instead of `only`, those of one group together (campaign_buildings). Other chunks are copied. Returns (bytes,
    {mesh name: info}); meshes left out by `only` or `pick` are not reported."""
    pieces, groups, names = [], {}, {}
    bones, candidates = {}, {}
    for t, o, s in chunks(raw):
        if t == HLOD:
            for n in parse(raw[o:o + 8 + s]):
                for arr in n.kids:
                    if arr.typ == HLOD_LOD_ARRAY:
                        for sub in arr.kids:
                            if sub.typ == HLOD_SUB_OBJECT:
                                bone, = struct.unpack_from('<I', sub.data, 0)
                                bones.setdefault(cstr(sub.data[4:36]).upper(), bone)
    for t, o, s in chunks(raw):
        piece = raw[o:o + 8 + s]
        k = len(pieces)
        pieces.append(piece)
        if t == MESH:
            m = read_mesh(piece)
            full = (m["container"] + '.' + m["name"]).upper()
            if pick is not None:
                candidates.setdefault(bones.get(full, 0), []).append((k, m))
            elif only is None or only.match(m["name"]):
                key = _structure(m["name"]) if only is not None else bones.get(full, 0)
                groups.setdefault(key, []).append(k)
                names[k] = m["name"]
    for bone, ms in candidates.items():
        by_k = dict(ms)
        for k, key in pick(ms).items():
            groups.setdefault((bone, key), []).append(k)
            names[k] = by_k[k]["name"]
    report = {}
    for key, ks in groups.items():
        for k, (out, info) in zip(ks, bevel_meshes([pieces[k] for k in ks], width, min_deg, max_width)):
            pieces[k] = out
            report[names[k]] = info
    return b''.join(pieces), report


def overlay(raw, out):
    """The mesh chunks of out (bevel_w3d's result for raw: the same chunks in the same order) that differ from raw's, as
    an overlay file: the game loads the original file and takes these meshes, by name, in place of its own
    (hdmesh.h, meshes.json "overlays"). Terrain files are megabytes of ground and rocks around a few building shells."""
    a, b = list(chunks(raw)), list(chunks(out))
    if len(a) != len(b):
        raise AssertionError("overlay: the chunks of the bevelled file do not match the original's")
    return b''.join(out[o:o + 8 + s] for (ta, oa, sa), (t, o, s) in zip(a, b)
                    if t == MESH and raw[oa:oa + 8 + sa] != out[o:o + 8 + s])


# -------------------------------------------------------------- archives (as make_hd.py)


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
            ln = f.read(1)[0]
            names.append(f.read(ln).split(b'\0')[0].decode('latin-1'))
    return [(name, off, size) for (crc, off, size), name in zip(infos, names)]


def find_w3d(data_dir, patterns, shared_only=False, keep=None):
    """{lower name: bytes} of the .w3d files matching the patterns: always*.dat (the later one wins, like the
    game), then the first map archive that has it (not with shared_only). Loose files in Data are not read (they
    are the player's). keep(name, bytes): only files it accepts are returned (the others are not held in memory)."""
    arcs = sorted((f for f in os.listdir(data_dir) if f.lower().endswith(('.mix', '.dat'))
                   and (not shared_only or f.lower().startswith('always'))), key=str.lower)
    arcs.sort(key=lambda f: 0 if f.lower().startswith('always') else 1)
    found, src = {}, {}
    for arc in arcs:
        path = os.path.join(data_dir, arc)
        try:
            idx = mix_index(path)
        except (ValueError, OSError, struct.error) as e:
            print('skip', arc, e, flush=True)
            continue
        shared = arc.lower().startswith('always')
        for name, off, size in idx:
            key = name.lower()
            if not key.endswith('.w3d') or '\\' in key or '/' in key:
                continue
            if not any(fnmatch.fnmatch(key, p) for p in patterns):
                continue
            if key in found and not (shared and src[key][0]):
                continue
            with open(path, 'rb') as f:
                f.seek(off)
                raw = f.read(size)
            src[key] = (shared, arc)
            if keep is None or keep(key, raw):
                found[key] = raw
            else:
                found.pop(key, None)
    return found


# -------------------------------------------------------------- make_hd.py --meshes

with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'hd_version.txt')) as _f:
    HD_VERSION = int(_f.read().split()[0])          # written into meshes.json

# Vehicles and props of always.dat / Always2.dat (docs/geometry-audit.md finding 10) and the characters (c_*: bodies,
# heads and their LODs; the game switches them with SmoothCharacters, the rest with SmoothVehicles, hdmesh_index.h
# Group_Of); map archives are not read (the campaign's characters are in always.dat too).
SOURCES = ('v_*.w3d', 'dsp_*.w3d', 'p_*.w3d', 'w_rock*.w3d', 'c_*.w3d')
# Skins subdivided by make(): vehicles (treads and suspension, checked in motion in td-3c2d18), props (flags,
# windsocks, swinging chains, Tiberium trees, checked in motion in td-55603c) and characters (soldiers checked in
# motion in td-3c2d18). Only single-bone edges are split, so nothing stretches; the other source files have no skins.
SKIN_FILES = ('v_*.w3d', 'dsp_*.w3d', 'c_*.w3d')
# Characters are organic and low-poly: a limb is a tube of 6 to 8 sides, its long edges bend 45 to 60 degrees, and the
# lone-fold rule (angular armour) took most of the rest, so with the vehicles' 35 degrees and fold ratio 0.5 about two
# thirds of a soldier's edges stayed hard and almost nothing rounded (docs/RHI_DESIGN.md "Smooth characters"). They get
# creases only above 80 degrees (boot soles, collars, helmet rims: the top tenth of a body's bends), at authored normal
# splits and open edges, and no lone-fold rule.
CHARACTER_FILES = ('c_*.w3d',)
CHARACTER_CREASE_DEG = 80.0
CHARACTER_FOLD_RATIO = 0.0
INDEX = 'meshes.json'


def _write_bytes(f, data):
    f.write(data)


def _write_atomic(path, data):
    """Writes to <path>.tmp and renames it, so the game never sees a half-written file; nothing is left on failure."""
    tmp = path + '.tmp'
    try:
        with open(tmp, 'wb') as f:
            _write_bytes(f, data)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.remove(tmp)
        except OSError:
            pass
        raise


def read_index(out_dir):
    """meshes.json of out_dir as a dict ({} when missing or unreadable)."""
    try:
        with open(os.path.join(out_dir, INDEX)) as f:
            index = json.load(f)
        return index if isinstance(index, dict) else {}
    except (OSError, ValueError):
        return {}


def _write_index(out_dir, index):
    path = os.path.join(out_dir, INDEX)
    with open(path + '.tmp', 'w', newline='\n') as f:
        json.dump(index, f, indent=1)
        f.write('\n')
    os.replace(path + '.tmp', path)


def _reason_key(reason):
    for key in ('collision', 'triangle cap', 'geometry type', 'skin with', 'skin:'):
        if reason.startswith(key):
            return key.rstrip(':')
    return reason


def make(game_dir, out_dir, level, skins=True, progress=None):
    """Smooth vehicle meshes: subdivides the vehicle and prop models of <game_dir>/Data/always*.dat at level 1 or 2
    (normal-only, collision meshes kept byte for byte and hidden with a render-only copy unless the file hides them already,
    sorted meshes skipped unless at
    most half of them blends) and writes each changed file to out_dir (temporary name, then renamed) and, last, out_dir/meshes.json:
    {"version": <hd version>, "level": n, "skins": bool, "files": [written files], "buildings": [terrain files with
    bevelled shells], "overlays": [those of the files that hold only their changed meshes]}; the game loads only those.

    Files in out_dir that no meshes.json of this generator listed are the player's and never touched (reported
    "foreign file"); the generator's own files that this run does not make again are removed. While a run is busy
    meshes.json keeps the last run's "files" and adds "pending" (every name this run may write), so an interrupted
    run's files are not taken for the player's by the next run.

    skins: subdivide the skins of v_*, dsp_* and c_* files (any other file's skins are kept, reason "skin"). progress(done, total)
    is called after each file. Returns the report: per file meshes changed, skipped {mesh: reason}, written, bytes;
    skipped counts per reason; seconds; bytes."""
    t0 = time.monotonic()
    data_dir = os.path.join(game_dir, 'Data')
    sources = find_w3d(data_dir, list(SOURCES), shared_only=True)
    sources.update({n: r for n, r in find_w3d(data_dir, list(BUILDING_PATTERNS), shared_only=True).items()
                    if is_building(n)})
    terrain = find_w3d(data_dir, ['*.w3d'], keep=holds_buildings)
    sources.update(terrain)
    # Campaign maps: structures only a map holds (the tutorial's mg*_ag_3) and level files whose buildings are picked
    # by shape (campaign_buildings).
    keep = lambda n, r: is_building(n) or holds_campaign_buildings(n, r)
    local, clashes = map_files(data_dir, keep)
    campaign = {n for n in local if not is_building(n)}
    for n in campaign | clashes:            # a campaign level file found by the name rule above (M02's MNTTOP1+)
        if terrain.pop(n, None) is not None:
            sources.pop(n, None)
    sources.update({n: r for n, r in local.items() if n not in sources})
    htrees = {}
    for raw in sources.values():
        htrees.update(hierarchies(raw))
    wanted = {h for raw in sources.values() for h in _hlod_hierarchy(raw).values()} - set(htrees)
    if wanted:
        for raw in find_w3d(data_dir, [h.lower() + '.w3d' for h in wanted], shared_only=True).values():
            htrees.update(hierarchies(raw))

    os.makedirs(out_dir, exist_ok=True)
    old = read_index(out_dir)
    old_files = [str(n) for n in old.get('files', []) if isinstance(n, str)]
    owned = {n.lower() for n in old_files} | {str(n).lower() for n in old.get('pending', []) if isinstance(n, str)}
    present = {n.lower(): n for n in os.listdir(out_dir)}
    foreign = {k for k in present if k not in owned and k != INDEX and not k.endswith('.tmp')}
    for k in present:       # a temporary file of a run that was killed (not cleaned up by _write_atomic)
        if k.endswith('.tmp') and k[:-4] in owned:
            os.remove(os.path.join(out_dir, present[k]))
    _write_index(out_dir, dict(old, files=old_files, pending=sorted(owned | (set(sources) - foreign))))

    report = {"level": level, "skins": skins, "files": {}, "skipped": {}}
    written, total = [], 0
    names = sorted(sources)
    for i, name in enumerate(names):
        raw = sources[name]
        entry = {"changed": 0, "skipped": {}, "written": False, "bytes": 0}
        if name in foreign:
            entry["reason"] = "foreign file"
        else:
            character = any(fnmatch.fnmatch(name, p) for p in CHARACTER_FILES)
            if is_building(name) or name in terrain or name in campaign:
                raw = _repaired(name, raw)
                lv = level if level in BEVEL_WIDTH else 1
                out, info = bevel_w3d(raw, BEVEL_WIDTH[lv], CAMPAIGN_BEVEL_DEG if name in campaign else BEVEL_DEG,
                                      only=BUILDING_MESH_RE if name in terrain else None, max_width=BEVEL_MAX_WIDTH[lv],
                                      pick=campaign_buildings if name in campaign else None)
            else:
                out, info = process_w3d(raw, level, split_collision=True, normal_only=True, extra_hierarchies=htrees,
                                        skins=skins and any(fnmatch.fnmatch(name, p) for p in SKIN_FILES),
                                        skip_blended=True,
                                        **(dict(crease_deg=CHARACTER_CREASE_DEG, fold_ratio=CHARACTER_FOLD_RATIO)
                                           if character else {}))
            for mesh, m in info.items():
                if m["skipped"] is None:
                    entry["changed"] += 1
                else:
                    entry["skipped"][mesh] = m["skipped"]
                    key = _reason_key(m["skipped"])
                    report["skipped"][key] = report["skipped"].get(key, 0) + 1
            if out != raw:
                if name in terrain or name in campaign:
                    out = overlay(raw, out)
                _write_atomic(os.path.join(out_dir, name), out)
                written.append(name)
                entry["written"], entry["bytes"] = True, len(out)
                total += len(out)
        report["files"][name] = entry
        if progress:
            progress(i + 1, len(names))

    for name in sorted(clashes):
        report["files"].setdefault(name, {"changed": 0, "skipped": {}, "written": False, "bytes": 0,
                                          "reason": "name in several archives"})

    for name in owned - set(written):
        try:
            os.remove(os.path.join(out_dir, present.get(name, name)))
        except FileNotFoundError:
            pass
    _write_index(out_dir, {"version": HD_VERSION, "level": level, "skins": skins, "files": sorted(written),
                           "buildings": sorted(n for n in written if n in terrain or n in campaign),
                           "overlays": sorted(n for n in written if n in terrain or n in campaign)})
    report["seconds"] = round(time.monotonic() - t0, 3)
    report["bytes"] = total
    report["meshes_changed"] = sum(e["changed"] for e in report["files"].values())
    return report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--game', help='game folder (reads <game>/Data/*.mix|*.dat)')
    ap.add_argument('--files', nargs='+', help='loose .w3d files instead of --game')
    ap.add_argument('--out', required=True, help='output folder for the loose .w3d files and report.json')
    ap.add_argument('--only', default='*.w3d', help='comma-separated file names or patterns (default *.w3d)')
    ap.add_argument('--levels', type=int, choices=(1, 2), default=1)
    ap.add_argument('--crease-deg', type=float, default=35.0)
    ap.add_argument('--max-tris', type=int, default=200000, help='skip meshes that would get more triangles')
    ap.add_argument('--full-loop', action='store_true',
                    help='classic Loop positions (vertices also slide along the surface; textures swim) instead of '
                         'moving vertices only along their normal')
    ap.add_argument('--fold-ratio', type=float, default=0.5,
                    help='keep folds between flat plates hard although they bend less than --crease-deg, unless both '
                         'plates bend on by at least this share of the fold (round surface); 0 turns it off')
    ap.add_argument('--split-collision', action='store_true',
                    help='for render meshes with collision flags: keep the mesh (hidden, still colliding) and add a '
                         'subdivided render-only copy to the HLOD')
    sk = ap.add_mutually_exclusive_group()
    sk.add_argument('--no-skins', action='store_true',
                    help='leave skinned meshes (treads, characters) as they are (reason "skin")')
    ap.add_argument('--skip-blended', action='store_true',
                    help='leave meshes the engine sorts (blended first pass) as they are unless at most half of their '
                         'triangles blend (reason "blended"), as make() does')
    sk.add_argument('--skins-only', metavar='PATTERNS',
                    help='subdivide skins only in files matching these comma-separated patterns (GEO-02: v_*,dsp_*); '
                         'skins of other files stay as they are (reason "skin")')
    args = ap.parse_args(argv)
    if bool(args.game) == bool(args.files):
        ap.error('give --game or --files')
    skin_patterns = [p.strip().lower() for p in args.skins_only.split(',') if p.strip()] if args.skins_only else None
    t0 = time.monotonic()
    if args.game:
        patterns = [p.strip().lower() for p in args.only.split(',') if p.strip()]
        sources = find_w3d(os.path.join(args.game, 'Data'), patterns)
        if not sources:
            print('no .w3d matched', args.only, file=sys.stderr)
            return 1
    else:
        sources = {}
        for f in args.files:
            with open(f, 'rb') as fh:
                sources[os.path.basename(f).lower()] = fh.read()
    # Skins need their hierarchy: from any of the files read, and with --game from the archives (the HLOD
    # names it; characters keep theirs in a file of its own).
    htrees = {}
    for raw in sources.values():
        htrees.update(hierarchies(raw))
    if args.game:
        wanted = {h for raw in sources.values() for h in _hlod_hierarchy(raw).values()} - set(htrees)
        if wanted:
            for raw in find_w3d(os.path.join(args.game, 'Data'), [h.lower() + '.w3d' for h in wanted]).values():
                htrees.update(hierarchies(raw))
    os.makedirs(args.out, exist_ok=True)
    report = {"meshes": {}, "files": {}, "levels": args.levels, "crease_deg": args.crease_deg,
              "fold_ratio": args.fold_ratio, "split_collision": args.split_collision,
              "normal_only": not args.full_loop, "skins": not args.no_skins, "skins_only": skin_patterns}
    total = 0
    for name in sorted(sources):
        raw = sources[name]
        skins = not args.no_skins and (skin_patterns is None or any(fnmatch.fnmatch(name, p) for p in skin_patterns))
        out, info = process_w3d(raw, args.levels, args.crease_deg, args.max_tris, args.split_collision,
                                not args.full_loop, args.fold_ratio, htrees, skins, args.skip_blended)
        for mesh, i in info.items():
            report["meshes"][f"{name}/{mesh}"] = i
        changed = out != raw
        report["files"][name] = {"bytes_in": len(raw), "bytes_out": len(out), "written": changed}
        if changed:
            path = os.path.join(args.out, name)
            with open(path + '.tmp', 'wb') as f:
                f.write(out)
            os.replace(path + '.tmp', path)
            total += len(out)
    report["seconds"] = round(time.monotonic() - t0, 3)
    report["bytes"] = total
    with open(os.path.join(args.out, 'report.json'), 'w') as f:
        json.dump(report, f, indent=1)
        f.write('\n')
    ms = report["meshes"].values()
    done = [m for m in ms if m["skipped"] is None]
    print(f"{len(sources)} files, {len(done)} meshes subdivided, {len(report['meshes']) - len(done)} skipped, "
          f"{sum(m['tris_in'] for m in done)} -> {sum(m['tris_out'] for m in done)} triangles, "
          f"{total / 1e6:.2f} MB, {report['seconds']} s", flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
