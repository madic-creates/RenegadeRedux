#!/usr/bin/env python3
"""Smooth vehicle and character meshes for the HD generator (GEO-02, docs/plans/2026-12-27-visual-geometry-improvements.md
Task 2; characters: docs/RHI_DESIGN.md "Smooth characters"): offline subdivision of the round parts of vehicles, props and
characters, made on the player's PC from the player's own files.

make() is what setup/hd/make_hd.py --meshes 1|2 runs: it reads the vehicle, prop and character models (v_*, dsp_*, p_*,
w_rock*, c_*)
from <game>/Data/always.dat and Always2.dat, subdivides their render meshes and writes the changed files to
<game>/Data/HD/meshes/<file>.w3d plus meshes.json, the index the game reads (Code/ww3d2/hdmesh.h). Nothing of the
game's data goes into the repo or the setup.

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
import json
import os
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


def _hlod_hierarchy(raw):
    """{upper HLOD name: upper hierarchy name} of the file's HLODs."""
    out = {}
    for n in parse(raw):
        if n.typ == HLOD and n.sub:
            h = next((k for k in n.kids if k.typ == HLOD_HEADER), None)
            if h is not None and len(h.data) >= 40:
                out[cstr(h.data[8:24]).upper()] = cstr(h.data[24:40]).upper()
    return out


def process_w3d(raw, levels=1, crease_deg=35.0, max_tris=200000, split_collision=False, normal_only=True,
                fold_ratio=0.5, extra_hierarchies=None, skins=True, skip_blended=False):
    """Subdivide every mesh chunk of a .w3d file; other chunks are copied. Returns (bytes, {mesh name: info}).

    split_collision: a render mesh that also carries collision flags (most vehicle hulls are projectile hit
    meshes) is kept byte for byte with only W3D_MESH_FLAG_HIDDEN added, so collision and hit tests see exactly
    the same mesh (MeshClass::Cast_* ignore the hidden flag), and a subdivided copy without collision flags is
    added next to it and to every HLOD level that used it, on the same bone. Only for meshes an HLOD of the
    file refers to (otherwise the copy would never be instantiated).

    Skins use the hierarchy of the HLOD named like their container (or the hierarchy of that name), from this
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


def find_w3d(data_dir, patterns, shared_only=False):
    """{lower name: bytes} of the .w3d files matching the patterns: always*.dat (the later one wins, like the
    game), then the first map archive that has it (not with shared_only). Loose files in Data are not read (they
    are the player's)."""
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
                found[key] = f.read(size)
            src[key] = (shared, arc)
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
    {"version": <hd version>, "level": n, "skins": bool, "files": [written files]}; the game loads only those.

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
                _write_atomic(os.path.join(out_dir, name), out)
                written.append(name)
                entry["written"], entry["bytes"] = True, len(out)
                total += len(out)
        report["files"][name] = entry
        if progress:
            progress(i + 1, len(names))

    for name in owned - set(written):
        try:
            os.remove(os.path.join(out_dir, present.get(name, name)))
        except FileNotFoundError:
            pass
    _write_index(out_dir, {"version": HD_VERSION, "level": level, "skins": skins, "files": sorted(written)})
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
