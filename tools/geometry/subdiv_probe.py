#!/usr/bin/env python3
"""Offline subdivision probe for round meshes (visual upgrade phase 3, docs/plans/2026-12-27-visual-geometry-audit.md
Task 5). Experimental: not part of setup/hd/make_hd.py.

Reads .w3d files from the player's archives (<game>/Data/*.mix|*.dat, read at run time; nothing goes into the
repo) or from loose files, subdivides the render meshes and writes loose .w3d files plus report.json into --out.
The output is staged into the game folder only for a capture run (rrtest capture --stage-dir).

  python -I tools/geometry/subdiv_probe.py --game "<game dir>" --out build/subdiv_probe --only "v_*.w3d,rock*.w3d"
  python -I tools/geometry/subdiv_probe.py --files a.w3d b.w3d --out build/subdiv_probe --levels 2

Per level each triangle becomes four (Loop subdivision):
  - positions are smoothed on the mesh welded by position, so vertices the exporter split at UV seams or
    smoothing groups get the same new position (no cracks);
  - sharp creases (edge midpoint, corner or crease-curve vertex rules) at edges whose dihedral angle exceeds
    --crease-deg, at authored normal splits (smoothing groups), at open and non-manifold edges;
  - per-vertex arrays (UVs of every stage, vertex colours DCG/DIG/SCG) are interpolated on the unwelded mesh, so
    UV seams stay boundaries; per-vertex ids take an endpoint's id; per-triangle arrays (surface type, shader and
    texture ids) are carried to the four children;
  - by default a vertex only moves along its normal (flat parts keep their texture mapping; --full-loop for
    classic Loop);
  - normals are recomputed, smooth inside each smoothing group.
Skipped meshes (reason in report.json, bytes left unchanged): any collision flag in the mesh header (collision and
hit tests stay as they are; with --split-collision such a mesh is kept hidden and gets a render-only copy instead), skinned meshes (their vertex influences would need interpolation: a follow-up),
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
FLAG_GEOMETRY_MASK = 0x00FF0000
GEOMETRY_SKIN = 0x00020000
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


def subdivide(pos, nrm, tris, crease_deg, vert_avg=(), vert_first=(), normal_only=True):
    """One Loop level. normal_only: a vertex only moves along its surface normal (the welded vertex's area-weighted
    face normal; an edge point along the mean of its ends'), so flat regions keep their vertices exactly where the
    texture maps them and only curved parts round; full Loop also slides vertices along the surface while UVs are
    interpolated linearly, which makes textures swim on coarse meshes. pos/nrm (n,3), tris (t,3); vert_avg / vert_first: per-vertex arrays (first axis n) that are
    averaged / take an endpoint's value at new edge vertices. Returns pos, nrm, tris, vert_avg, vert_first of the
    result; child triangles 4i..4i+3 belong to triangle i."""
    n, t = len(pos), len(tris)
    pid = _weld(pos)
    nrm = _canonical_normals(nrm, pid)
    P = np.zeros((pid.max() + 1, 3))
    P[pid] = pos
    # Tri-edge rows: edge j of triangle i runs tris[i,j] -> tris[i,(j+1)%3], opposite corner tris[i,(j+2)%3].
    a = tris.reshape(-1)
    b = tris[:, [1, 2, 0]].reshape(-1)
    c = tris[:, [2, 0, 1]].reshape(-1)
    face = np.repeat(np.arange(t), 3)
    wa, wb = pid[a], pid[b]
    wkey = np.stack([np.minimum(wa, wb), np.maximum(wa, wb)], 1)
    wedges, wid = np.unique(wkey, axis=0, return_inverse=True)
    wid = wid.reshape(-1)
    ne = len(wedges)
    count = np.bincount(wid, minlength=ne)
    # Crease: not exactly two faces, a dihedral angle above the limit, or the two faces use different normals
    # at the edge's ends (an authored smoothing-group split).
    crease = count != 2
    fn = _face_normals(pos, tris)
    fn_unit = fn / np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-30)
    order = np.argsort(wid, kind='stable')
    two = np.where(count == 2)[0]
    start = np.concatenate([[0], np.cumsum(count)[:-1]])
    r1, r2 = order[start[two]], order[start[two] + 1]
    cos_lim = np.cos(np.radians(crease_deg))
    dihedral = (fn_unit[face[r1]] * fn_unit[face[r2]]).sum(1) < cos_lim
    # Match the ends: row r2 may run the edge the other way round.
    same_dir = pid[a[r1]] == pid[a[r2]]
    r2_at_a = np.where(same_dir, a[r2], b[r2])
    r2_at_b = np.where(same_dir, b[r2], a[r2])
    split = (np.any(nrm[a[r1]] != nrm[r2_at_a], 1)) | (np.any(nrm[b[r1]] != nrm[r2_at_b], 1))
    crease[two] = dihedral | split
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
    # New vertices: one per unwelded edge (UV seams and smoothing groups keep their own copies).
    ukey = np.stack([np.minimum(a, b), np.maximum(a, b)], 1)
    uedges, uid, ufirst = None, None, None
    uedges, ufirst, uid = np.unique(ukey, axis=0, return_index=True, return_inverse=True)
    uid = uid.reshape(-1)
    lo, hi = uedges[:, 0], uedges[:, 1]
    new_pos = np.vstack([vert_pt[pid], edge_pt[wid[ufirst]]])
    new_nrm = np.vstack([nrm, (nrm[lo] + nrm[hi]) / 2])
    avg = [np.concatenate([x, ((x[lo].astype(np.float64) + x[hi]) / 2).round().astype(x.dtype)
                           if np.issubdtype(x.dtype, np.integer) else ((x[lo] + x[hi]) / 2).astype(x.dtype)])
           for x in vert_avg]
    first = [np.concatenate([x, x[lo]]) for x in vert_first]
    m = (n + uid).reshape(t, 3)          # midpoints of edges 0-1, 1-2, 2-0
    v0, v1, v2 = tris[:, 0], tris[:, 1], tris[:, 2]
    m01, m12, m20 = m[:, 0], m[:, 1], m[:, 2]
    new_tris = np.stack([np.stack([v0, m01, m20], 1), np.stack([m01, v1, m12], 1),
                         np.stack([m20, m12, v2], 1), np.stack([m01, m12, m20], 1)], 1).reshape(-1, 3)
    return new_pos, new_nrm, new_tris, avg, first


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


def _check_supported(root, nv, nt):
    """Raises Unsupported for chunks this probe cannot carry through a subdivision."""
    for n in root.kids:
        if n.typ in (HEADER3, VERTICES, NORMALS, TRIANGLES, SHADE, AABTREE) or n.typ in MESH_KEEP:
            continue
        if n.typ == INFLUENCES:
            raise Unsupported("skinned (vertex influences)")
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


def subdivide_mesh(raw, levels, crease_deg, max_tris, normal_only=True):
    """Returns (bytes, info) for one mesh chunk; the input bytes unchanged when the mesh is skipped."""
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
    geo = m["attr"] & FLAG_GEOMETRY_MASK
    if geo == GEOMETRY_SKIN:
        return skip("skinned (geometry type skin)")
    if geo != 0:
        return skip(f"geometry type 0x{geo >> 16:X}")
    if nt == 0 or m["nrm"] is None or len(m["nrm"]) != nv:
        return skip("no triangles or normals")
    if nt * 4 ** levels > max_tris:
        return skip(f"triangle cap ({nt * 4 ** levels} > {max_tris})")
    try:
        _check_supported(root, nv, nt)
    except Unsupported as e:
        return skip(str(e))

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
    for _ in range(levels):
        pos, nrm, tris, avg, first = subdivide(pos, nrm, tris, crease_deg, avg, first, normal_only)
    nrm = smooth_normals(pos, nrm, tris)
    rep = 4 ** levels
    for node, arr in zip(v_avg, avg):
        node.data = (arr.astype('<f4') if node.typ == TEXCOORDS else arr.astype(np.uint8)).tobytes()
    for node, arr in zip(v_first, first):
        node.data = arr.astype('<u4').tobytes()
    for node in t_rep:
        node.data = np.repeat(np.frombuffer(node.data, '<u4'), rep).tobytes()

    p32 = pos.astype(np.float32)
    fn = _face_normals(p32.astype(np.float64), tris)
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-30)
    tri = np.zeros(len(tris), TRI_DTYPE)
    tri['v'] = tris
    tri['a'] = np.repeat(m["surface"], rep)
    tri['n'] = fn
    tri['d'] = (fn * p32[tris[:, 0]]).sum(1)
    hdr = bytearray(next(n for n in root.kids if n.typ == HEADER3).data)
    struct.pack_into('<II', hdr, 40, len(tris), len(pos))
    lo, hi = p32.min(0), p32.max(0)
    cen = (lo + hi) / 2
    struct.pack_into('<3f3f3ff', hdr, 76, *lo, *hi, *cen, float(np.linalg.norm(p32 - cen, axis=1).max()))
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


def process_w3d(raw, levels=1, crease_deg=35.0, max_tris=200000, split_collision=False, normal_only=True):
    """Subdivide every mesh chunk of a .w3d file; other chunks are copied. Returns (bytes, {mesh name: info}).

    split_collision: a render mesh that also carries collision flags (most vehicle hulls are projectile hit
    meshes) is kept byte for byte with only W3D_MESH_FLAG_HIDDEN added, so collision and hit tests see exactly
    the same mesh (MeshClass::Cast_* ignore the hidden flag), and a subdivided copy without collision flags is
    added next to it and to every HLOD level that used it, on the same bone. Only for meshes an HLOD of the
    file refers to (otherwise the copy would never be instantiated)."""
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
            if split_collision and attr & FLAG_COLLISION_MASK and full in refs:
                new = _copy_name(name, taken)
            if new:
                copy = _set_header(piece, attr=attr & ~FLAG_COLLISION_MASK, name=new)
                done, info = subdivide_mesh(copy, levels, crease_deg, max_tris, normal_only)
                if info["skipped"] is None:
                    taken.add(new.upper())
                    copies[full] = new
                    info["split"] = new
                    out.append(_set_header(piece, attr=attr | FLAG_HIDDEN))
                    out.append(done)
                    report[name] = info
                    continue
            piece, info = subdivide_mesh(piece, levels, crease_deg, max_tris, normal_only)
            report[name] = info
        elif t == HLOD and copies:
            piece = _add_hlod_copies(piece, copies)
        out.append(piece)
    return b''.join(out), report


# -------------------------------------------------------------- archives (as setup/hd/make_hd.py)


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


def find_w3d(data_dir, patterns):
    """{lower name: bytes} of the .w3d files matching the patterns: always*.dat (the later one wins, like the
    game), then the first map archive that has it. Loose files in Data are not read (they are the player's)."""
    arcs = sorted((f for f in os.listdir(data_dir) if f.lower().endswith(('.mix', '.dat'))), key=str.lower)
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
    ap.add_argument('--split-collision', action='store_true',
                    help='for render meshes with collision flags: keep the mesh (hidden, still colliding) and add a '
                         'subdivided render-only copy to the HLOD')
    args = ap.parse_args(argv)
    if bool(args.game) == bool(args.files):
        ap.error('give --game or --files')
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
    os.makedirs(args.out, exist_ok=True)
    report = {"meshes": {}, "files": {}, "levels": args.levels, "crease_deg": args.crease_deg,
              "split_collision": args.split_collision, "normal_only": not args.full_loop}
    total = 0
    for name in sorted(sources):
        raw = sources[name]
        out, info = process_w3d(raw, args.levels, args.crease_deg, args.max_tris, args.split_collision,
                                not args.full_loop)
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
