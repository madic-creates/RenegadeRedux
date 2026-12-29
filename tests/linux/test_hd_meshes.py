#!/usr/bin/env python3
"""Unit tests for setup/hd/hd_meshes.py (smooth vehicle meshes of the HD generator, GEO-02; the subdivision probe it grew from).

Synthetic meshes are built here; no game data is used. Run: python -I tests/linux/test_hd_meshes.py
"""
import importlib.util
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

try:
    import numpy as np
except ImportError:         # the HD generator's own dependency (embedded in the setup)
    np = None


def load():
    spec = importlib.util.spec_from_file_location("hd_meshes", ROOT / "setup" / "hd" / "hd_meshes.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["hd_meshes"] = mod
    spec.loader.exec_module(mod)
    return mod


def chunk(typ, body, sub=False):
    return struct.pack('<II', typ, len(body) | (0x80000000 if sub else 0)) + body


def mesh_bytes(name, pos, nrm, tris, uv=None, attr=0, dcg=None, per_tri_tex=False, bones=None, container='BOX',
               shader=bytes(16), shaders=None, shader_ids=None):
    """A W3D mesh chunk as the exporter writes it: header, vertices, normals, triangles, shade indices,
    material info, one vertex material, one shader, one texture, one pass with one texture stage.
    shaders (list of 16-byte shaders) with shader_ids (one per triangle) give the pass several shaders instead."""
    pos = np.asarray(pos, np.float32)
    nrm = np.asarray(nrm, np.float32)
    tris = np.asarray(tris, np.uint32)
    hdr = bytearray(116)
    struct.pack_into('<II', hdr, 0, 0x40002, attr)
    hdr[8:24] = name.encode().ljust(16, b'\0')
    hdr[24:40] = container.encode().ljust(16, b'\0')
    struct.pack_into('<IIIII', hdr, 40, len(tris), len(pos), 1, 0, 0)
    lo, hi = pos.min(0), pos.max(0)
    struct.pack_into('<3f3f3ff', hdr, 76, *lo, *hi, *((lo + hi) / 2), float(np.linalg.norm(hi - lo) / 2))
    tri = np.zeros(len(tris), dtype=[('v', '<u4', 3), ('a', '<u4'), ('n', '<f4', 3), ('d', '<f4')])
    tri['v'] = tris
    tri['a'] = 13
    fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
    fn /= np.linalg.norm(fn, axis=1, keepdims=True)
    tri['n'] = fn
    tri['d'] = (fn * pos[tris[:, 0]]).sum(1)
    vm = chunk(0x2B, chunk(0x2C, b'mat\0') + chunk(0x2D, bytes(32)), True)
    if uv is None:
        uv = pos[:, :2]
    tex_ids = np.arange(len(tris), dtype='<u4') % 2 if per_tri_tex else np.zeros(1, '<u4')
    stage = chunk(0x49, tex_ids.tobytes()) + chunk(0x4A, np.asarray(uv, '<f4').tobytes())
    if shaders is None:
        shaders, shader_ids = [shader], [0]
    mpass = chunk(0x39, struct.pack('<I', 0)) + chunk(0x3A, np.asarray(shader_ids, '<u4').tobytes())
    if dcg is not None:
        mpass += chunk(0x3B, np.asarray(dcg, np.uint8).tobytes())
    mpass += chunk(0x48, stage, True)
    infl = b''
    if bones is not None:      # W3dVertInfStruct: uint16 bone, 6 bytes pad
        infl = chunk(0x0E, b''.join(struct.pack('<H6x', b) for b in bones))
    body = (chunk(0x1F, bytes(hdr)) + chunk(0x02, pos.tobytes()) + chunk(0x03, nrm.tobytes()) + infl
            + chunk(0x20, tri.tobytes()) + chunk(0x22, np.arange(len(pos), dtype='<u4').tobytes())
            + chunk(0x28, struct.pack('<IIII', 1, 1, len(shaders), 2 if per_tri_tex else 1))
            + chunk(0x2A, vm, True) + chunk(0x29, b''.join(shaders))
            + chunk(0x30, chunk(0x31, chunk(0x32, b'a.tga\0'), True) + chunk(0x31, chunk(0x32, b'b.tga\0'), True), True)
            + chunk(0x38, mpass, True))
    return chunk(0x00, body, True)


def octahedron():
    pos = np.array([[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]], float)
    tris = []
    for x in (0, 1):
        for y in (2, 3):
            for z in (4, 5):
                t = [x, y, z]
                n = np.cross(pos[y] - pos[x], pos[z] - pos[x])
                if n @ (pos[x] + pos[y] + pos[z]) < 0:
                    t = [x, z, y]
                tris.append(t)
    return pos, pos.copy(), np.array(tris)


def cube(shared_normals=True):
    """Unit cube; shared_normals: one vertex per corner with an averaged normal (only the angle marks the
    hard edges), else one vertex per face corner."""
    c = np.array([[x, y, z] for x in (0, 1) for y in (0, 1) for z in (0, 1)], float)
    faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    if shared_normals:
        tris = [t for a, b, cc, d in faces for t in ((a, b, cc), (a, cc, d))]
        n = c - 0.5
        return c, n / np.linalg.norm(n, axis=1, keepdims=True), np.array(tris)
    pos, nrm, tris = [], [], []
    for f in faces:
        k = len(pos)
        q = c[list(f)]
        fn = np.cross(q[1] - q[0], q[2] - q[0])
        pos.extend(q)
        nrm.extend([fn / np.linalg.norm(fn)] * 4)
        tris.extend([(k, k + 1, k + 2), (k, k + 2, k + 3)])
    return np.array(pos), np.array(nrm), np.array(tris)


def quat(axis, deg):
    axis = np.asarray(axis, float) / np.linalg.norm(axis)
    h = np.radians(deg) / 2
    return np.append(axis * np.sin(h), np.cos(h))          # x, y, z, w as W3dQuaternionStruct


def rot(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def hierarchy(name, pivots, version=(4 << 16) | 1):
    """W3D hierarchy chunk; pivots: (name, parent index or -1, translation, quaternion) in file order."""
    hdr = struct.pack('<I16sI3f', version, name.encode(), len(pivots), 0, 0, 0)
    body = b''.join(struct.pack('<16sI3f3f4f', n.encode(), p & 0xFFFFFFFF, *t, 0, 0, 0, *q) for n, p, t, q in pivots)
    return chunk(0x100, chunk(0x101, hdr) + chunk(0x102, body), True)


def folded_plate(fold_deg, n=3):
    """Two flat n x n vertex grids sharing one row (the fold), bent by fold_deg, one vertex per position with an
    averaged normal (the exporter's single smoothing group): like an angular armour plate."""
    a = np.radians(fold_deg)
    pos, idx = [], {}
    for side in (0, 1):
        for i in range(n):
            for j in range(n):
                if side == 1 and i == 0:
                    idx[1, i, j] = idx[0, 0, j]
                    continue
                d = i / (n - 1)
                p = [d, j / (n - 1), 0.0] if side == 0 else [-d * np.cos(a), j / (n - 1), d * np.sin(a)]
                idx[side, i, j] = len(pos)
                pos.append(p)
    tris = []
    for side in (0, 1):
        for i in range(n - 1):
            for j in range(n - 1):
                q = [idx[side, i, j], idx[side, i + 1, j], idx[side, i + 1, j + 1], idx[side, i, j + 1]]
                t = [(q[0], q[1], q[2]), (q[0], q[2], q[3])]
                if side == 1:
                    t = [(x, z, y) for x, y, z in t]
                tris.extend(t)
    pos, tris = np.array(pos), np.array(tris)
    fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
    nrm = np.zeros_like(pos)
    for k in range(3):
        np.add.at(nrm, tris[:, k], fn)
    return pos, nrm / np.linalg.norm(nrm, axis=1, keepdims=True), tris


def cylinder(sides, rings=3):
    """Open prism with `sides` faces around and smooth normals (a tyre tread)."""
    ang = 2 * np.pi * np.arange(sides) / sides
    pos = np.array([[np.cos(t), np.sin(t), z] for z in np.linspace(0, 1, rings) for t in ang])
    tris = []
    for r in range(rings - 1):
        for s in range(sides):
            a, b = r * sides + s, r * sides + (s + 1) % sides
            tris += [(a, b, b + sides), (a, b + sides, a + sides)]
    nrm = pos * [1, 1, 0]
    return pos, nrm / np.linalg.norm(nrm, axis=1, keepdims=True), np.array(tris)


def read_mesh(sp, raw):
    """Positions, normals, triangles, UVs of the first mesh chunk of a W3D file, via the probe's own reader."""
    return sp.read_mesh(next(raw[o:o + 8 + s] for t, o, s in sp.chunks(raw) if t == 0))


@unittest.skipIf(np is None, "numpy not installed")
class SubdivProbeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sp = load()

    def run_file(self, raw, **kw):
        return self.sp.process_w3d(raw, **kw)

    def test_round_mesh_subdivided(self):
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("OCTA", pos, nrm, tris)

        def spread(m):
            p = m["pos"]
            cen = p[m["tris"]].mean(1)
            r = np.linalg.norm(np.vstack([p, cen]), axis=1)
            return r.max() / r.min()
        before = spread(read_mesh(self.sp, raw))
        # The octahedron's faces meet at 70.5 degrees: a crease limit above that lets it round.
        out, _ = self.run_file(raw, levels=1, crease_deg=35)
        self.assertEqual(spread(read_mesh(self.sp, out)), before, "at 35 degrees every edge is a crease")
        for levels in (1, 2):
            out, info = self.run_file(raw, levels=levels, crease_deg=80)
            m = read_mesh(self.sp, out)
            self.assertEqual(len(m["tris"]), 8 * 4 ** levels)
            self.assertEqual(info["OCTA"]["tris_in"], 8)
            self.assertEqual(info["OCTA"]["tris_out"], 8 * 4 ** levels)
            self.assertIsNone(info["OCTA"]["skipped"])
            self.assertLess(spread(m), before)
            # The header counts follow the new arrays, normals stay unit length and point outwards.
            self.assertEqual(m["header_tris"], len(m["tris"]))
            self.assertEqual(m["header_verts"], len(m["pos"]))
            np.testing.assert_allclose(np.linalg.norm(m["nrm"], axis=1), 1, atol=1e-5)
            self.assertTrue(((m["nrm"] * m["pos"]).sum(1) > 0).all())
            # Per-vertex arrays (UVs, shade indices) have one entry per new vertex.
            self.assertEqual(len(m["uv"][0]), len(m["pos"]))
            self.assertEqual(len(m["shade"]), len(m["pos"]))
            before_level = spread(m)
        self.assertLess(before_level, before)

    def test_hard_edges_kept(self):
        pos, nrm, tris = cube(shared_normals=True)
        out, info = self.run_file(mesh_bytes("CUBE", pos, nrm, tris), levels=2, crease_deg=35)
        m = read_mesh(self.sp, out)
        self.assertEqual(len(m["tris"]), 12 * 16)
        p = m["pos"]
        # Every vertex still lies on the cube's surface (on at least one face plane, inside the box)...
        on_face = (np.abs(p) < 1e-5) | (np.abs(p - 1) < 1e-5)
        self.assertTrue(on_face.any(1).all(), "a vertex left the original faces")
        self.assertTrue(((p > -1e-5) & (p < 1 + 1e-5)).all())
        # ...and the eight corners are still there.
        for c in pos:
            self.assertLess(np.linalg.norm(p - c, axis=1).min(), 1e-6)

    def test_authored_normal_split_is_a_crease(self):
        # Same cube with one vertex per face corner (the exporter's smoothing groups): a crease angle of 179
        # degrees would round it, but the split normals keep the edges hard.
        pos, nrm, tris = cube(shared_normals=False)
        out, _ = self.run_file(mesh_bytes("CUBE", pos, nrm, tris), levels=1, crease_deg=179)
        p = read_mesh(self.sp, out)["pos"]
        self.assertTrue(((np.abs(p) < 1e-5) | (np.abs(p - 1) < 1e-5)).any(1).all())

    def test_flat_fan_keeps_texture_in_place(self):
        # A flat hexagon fan with UV = XY (a wheel hub): normal-only smoothing keeps every new vertex where the
        # texture maps it; full Loop slides vertices in the plane while the UVs are interpolated (texture swims).
        ang = np.radians(np.arange(6) * 60)
        pos = np.vstack([[0, 0, 0], np.stack([np.cos(ang), np.sin(ang), np.zeros(6)], 1)])
        nrm = np.tile([0, 0, 1.0], (7, 1))
        tris = np.array([[0, 1 + i, 1 + (i + 1) % 6] for i in range(6)])
        raw = mesh_bytes("HUB", pos, nrm, tris, uv=pos[:, :2])
        m = read_mesh(self.sp, self.run_file(raw, levels=2, crease_deg=35)[0])
        np.testing.assert_allclose(m["uv"][0], m["pos"][:, :2], atol=1e-5)
        m = read_mesh(self.sp, self.run_file(raw, levels=2, crease_deg=35, normal_only=False)[0])
        self.assertGreater(np.abs(m["uv"][0] - m["pos"][:, :2]).max(), 1e-2)

    def test_collision_mesh_left_untouched(self):
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("COLL", pos, nrm, tris, attr=0x10)
        out, info = self.run_file(raw, levels=1, crease_deg=35)
        self.assertEqual(out, raw)
        self.assertIn("collision", info["COLL"]["skipped"])
        self.assertEqual(info["COLL"]["tris_out"], info["COLL"]["tris_in"])

    def hlod(self, names, bones, htree='BOX'):
        sub = b''.join(chunk(0x704, struct.pack('<I', b) + n.encode().ljust(32, b'\0')) for n, b in zip(names, bones))
        arr = chunk(0x703, struct.pack('<If', len(names), 0.0)) + sub
        hdr = struct.pack('<II', 0x10000, 1) + b'BOX'.ljust(16, b'\0') + htree.encode().ljust(16, b'\0')
        return chunk(0x700, chunk(0x701, hdr) + chunk(0x702, arr, True), True)

    def test_split_collision_keeps_collision_mesh_and_adds_render_copy(self):
        pos, nrm, tris = octahedron()
        coll = mesh_bytes("HULL", pos, nrm, tris, attr=0x20)
        raw = coll + self.hlod(["BOX.HULL"], [3])
        out, info = self.run_file(raw, levels=1, crease_deg=80, split_collision=True)
        meshes = [out[o:o + 8 + s] for t, o, s in self.sp.chunks(out) if t == 0]
        self.assertEqual(len(meshes), 2)
        orig = self.sp.read_mesh(meshes[0])
        # The collision mesh keeps every byte except the hidden flag in its header.
        self.assertEqual(orig["attr"], 0x20 | 0x1000)
        a, b = bytearray(meshes[0]), bytearray(coll)
        a[8 + 8 + 4:8 + 8 + 8] = b[8 + 8 + 4:8 + 8 + 8] = b'\0\0\0\0'
        self.assertEqual(a, b)
        copy = self.sp.read_mesh(meshes[1])
        self.assertEqual(copy["attr"] & 0xFF0, 0)
        self.assertEqual(len(copy["tris"]), 32)
        self.assertNotEqual(copy["name"], "HULL")
        self.assertLessEqual(len(copy["name"]), 15)
        self.assertEqual(info["HULL"]["skipped"], None)
        self.assertEqual(info["HULL"]["split"], copy["name"])
        # The HLOD has one more sub-object, on the same bone.
        h = next(out[o:o + 8 + s] for t, o, s in self.sp.chunks(out) if t == 0x700)
        arr = next(h[o:o + 8 + s] for t, o, s in self.sp.chunks(h, 8) if t == 0x702)
        subs = [arr[o + 8:o + 8 + s] for t, o, s in self.sp.chunks(arr, 8) if t == 0x704]
        hdr = next(arr[o + 8:o + 8 + s] for t, o, s in self.sp.chunks(arr, 8) if t == 0x703)
        self.assertEqual(struct.unpack_from('<I', hdr)[0], 2)
        self.assertEqual([(struct.unpack_from('<I', s)[0], self.sp.cstr(s[4:])) for s in subs],
                         [(3, "BOX.HULL"), (3, "BOX." + copy["name"])])

    def test_split_collision_skips_hidden_hit_boxes(self):
        # A hit box that is hidden in the file (the K_* bone boxes of the characters) would get a hidden render copy that
        # never shows: kept as it is, no copy, the HLOD unchanged.
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("K_HEAD", pos, nrm, tris, attr=0x1020) + self.hlod(["BOX.K_HEAD"], [3])
        out, info = self.run_file(raw, levels=1, crease_deg=80, split_collision=True)
        self.assertEqual(out, raw)
        self.assertIn("collision", info["K_HEAD"]["skipped"])

    def test_split_collision_needs_hlod(self):
        # A collision mesh no HLOD refers to could not get its render copy instantiated: left as it is.
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("HULL", pos, nrm, tris, attr=0x20)
        out, info = self.run_file(raw, levels=1, crease_deg=80, split_collision=True)
        self.assertEqual(out, raw)
        self.assertIn("collision", info["HULL"]["skipped"])

    def test_capped_meshes_skipped(self):
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("BIG", pos, nrm, tris)
        out, info = self.run_file(raw, levels=2, crease_deg=35, max_tris=100)
        self.assertEqual(out, raw)
        self.assertIn("cap", info["BIG"]["skipped"])

    def test_lone_fold_kept_hard(self):
        # An armour plate folded by 25 degrees (under the 35 degree crease limit, one smoothing group): the fold
        # has flat plates on both sides, so it stays a crease and every vertex stays on one of the two planes.
        pos, nrm, tris = folded_plate(25)
        raw = mesh_bytes("PLATE", pos, nrm, tris)
        a = np.radians(25)

        def off_planes(m):
            p = m["pos"]
            d0 = np.abs(p[:, 2])
            d1 = np.abs(p @ np.array([np.sin(a), 0, np.cos(a)]))
            return np.minimum(d0, d1).max()
        for levels in (1, 2):
            m = read_mesh(self.sp, self.run_file(raw, levels=levels, crease_deg=35)[0])
            self.assertEqual(len(m["tris"]), len(tris) * 4 ** levels)
            self.assertLess(off_planes(m), 1e-5, "the fold melted")
        # Without the fold rule (ratio 0, the first probe's behaviour) the fold is rounded.
        m = read_mesh(self.sp, self.run_file(raw, levels=1, crease_deg=35, fold_ratio=0)[0])
        self.assertGreater(off_planes(m), 1e-3)

    def test_ring_of_bends_rounds(self):
        # An 11-sided tyre tread (bends of 32.7 degrees, every strip bent on both sides) still rounds.
        pos, nrm, tris = cylinder(11)
        raw = mesh_bytes("TYRE", pos, nrm, tris)

        def spread(m):
            p = m["pos"]
            cen = p[m["tris"]].mean(1)
            r = np.linalg.norm(np.vstack([p, cen])[:, :2], axis=1)
            return r.max() / r.min()
        before = spread(read_mesh(self.sp, raw))
        m = read_mesh(self.sp, self.run_file(raw, levels=2, crease_deg=35)[0])
        self.assertLess(spread(m) - 1, (before - 1) / 2)

    def skin_file(self, with_hierarchy=True):
        """Octahedron skinned to two bones; positions and normals stored in each vertex's bone space."""
        pos, nrm, tris = octahedron()
        q1, q2 = quat([0, 0, 1], 90), quat([1, 1, 0], 40)
        t1, t2 = np.array([0, 0, 5.0]), np.array([1.0, -2, 0])
        # The root's own transform is not used by the engine (the object's transform takes its place).
        pivots = [("ROOTTRANSFORM", -1, [3, 3, 3], quat([0, 1, 0], 30)), ("B1", 0, t1, q1), ("B2", 1, t2, q2)]
        w1 = (rot(q1), t1)
        w2 = (rot(q1) @ rot(q2), rot(q1) @ t2 + t1)
        world = {1: w1, 2: w2}
        bones = np.where(pos[:, 0] > 0, 2, 1)
        lp = np.array([world[b][0].T @ (p - world[b][1]) for p, b in zip(pos, bones)])
        ln = np.array([world[b][0].T @ n for n, b in zip(nrm, bones)])
        raw = mesh_bytes("SKIN", lp, ln, tris, attr=0x20000, bones=bones)
        if with_hierarchy:
            raw = hierarchy("SKEL", pivots) + raw + self.hlod(["BOX.SKIN"], [0], htree="SKEL")
        return raw, world, (pos, nrm, tris)

    def test_skinned_mesh_subdivided_in_bind_pose(self):
        raw, world, (pos, nrm, tris) = self.skin_file()
        out, info = self.run_file(raw, levels=1, crease_deg=80)
        self.assertIsNone(info["SKIN"]["skipped"])
        meshes = [out[o:o + 8 + s] for t, o, s in self.sp.chunks(out) if t == 0]
        self.assertEqual(len(meshes), 1)
        (root,) = self.sp.parse(meshes[0])
        infl = next(n for n in root.kids if n.typ == 0x0E).data
        m = self.sp.read_mesh(meshes[0])
        self.assertEqual(len(infl), 8 * len(m["pos"]))
        bones = np.frombuffer(infl, '<u2').reshape(-1, 4)[:, 0]
        self.assertTrue(set(bones.tolist()) <= {1, 2})
        self.assertTrue((np.frombuffer(infl, np.uint8).reshape(-1, 8)[:, 2:] == 0).all())
        self.assertEqual(bones[:6].tolist(), np.where(pos[:, 0] > 0, 2, 1).tolist())
        # In the bind pose the result is the rigid octahedron subdivided the same way, with only single-bone
        # edges split (split_ids: the bones of the input vertices).
        model = np.array([world[b][0] @ p + world[b][1] for p, b in zip(m["pos"], bones)])
        mn = np.array([world[b][0] @ n for n, b in zip(m["nrm"], bones)])
        rp, rn, rt, _, _, _, _ = self.sp.subdivide(pos, nrm, tris, 80, normal_only=True,
                                                   split_ids=np.where(pos[:, 0] > 0, 2, 1))
        rn = self.sp.smooth_normals(rp, rn, rt)
        np.testing.assert_allclose(model, rp, atol=1e-5)
        np.testing.assert_allclose(mn, rn, atol=1e-4)
        np.testing.assert_array_equal(m["tris"], rt)

    def test_skin_header_box_in_bind_pose(self):
        # A skin's header box and sphere are in model space (bind pose), as the exporter writes them, not in the
        # bone spaces its vertices are stored in: a box from the stored vertices lifted props placed by their lowest
        # point (dsp_nodflag 1.5 m) and is not where the skin is drawn.
        raw, world, _ = self.skin_file()
        out, info = self.run_file(raw, levels=1, crease_deg=80)
        self.assertIsNone(info["SKIN"]["skipped"])
        mesh = next(out[o:o + 8 + s] for t, o, s in self.sp.chunks(out) if t == 0)
        (root,) = self.sp.parse(mesh)
        hdr = next(n for n in root.kids if n.typ == 0x1F).data
        lo, hi, cen, rad = (np.array(struct.unpack_from('<3f', hdr, 76)), np.array(struct.unpack_from('<3f', hdr, 88)),
                            np.array(struct.unpack_from('<3f', hdr, 100)), struct.unpack_from('<f', hdr, 112)[0])
        m = self.sp.read_mesh(mesh)
        bones = np.frombuffer(next(n for n in root.kids if n.typ == 0x0E).data, '<u2').reshape(-1, 4)[:, 0]
        model = np.array([world[b][0] @ p + world[b][1] for p, b in zip(m["pos"], bones)])
        np.testing.assert_allclose(lo, model.min(0), atol=1e-5)
        np.testing.assert_allclose(hi, model.max(0), atol=1e-5)
        np.testing.assert_allclose(cen, (model.min(0) + model.max(0)) / 2, atol=1e-5)
        self.assertAlmostEqual(rad, np.linalg.norm(model - cen, axis=1).max(), places=4)

    def test_skin_two_bone_edges_not_split(self):
        # Each new vertex follows one bone, so a midpoint of an edge between two bones would stretch in motion:
        # only edges whose ends share a bone are split, at every level, and every new vertex takes that bone.
        raw, world, (pos, nrm, tris) = self.skin_file()
        in_bones = np.where(pos[:, 0] > 0, 2, 1)
        for levels in (1, 2):
            out, info = self.run_file(raw, levels=levels, crease_deg=80)
            self.assertIsNone(info["SKIN"]["skipped"])
            mesh = next(out[o:o + 8 + s] for t, o, s in self.sp.chunks(out) if t == 0)
            (root,) = self.sp.parse(mesh)
            bones = np.frombuffer(next(n for n in root.kids if n.typ == 0x0E).data, '<u2').reshape(-1, 4)[:, 0]
            m = self.sp.read_mesh(mesh)
            out_edges = {frozenset((int(i), int(j))) for t in m["tris"]
                         for i, j in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0]))}
            # Every input edge between two bones is still one edge of the result (input vertices keep their
            # indices; no new vertex on such an edge). A new vertex may join a vertex of the other bone only across
            # a triangle (a fan, which does not stretch).
            for t in tris:
                for i, j in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
                    if in_bones[i] != in_bones[j]:
                        self.assertIn(frozenset((int(i), int(j))), out_edges)
            self.assertEqual(info["SKIN"]["tris_out"], len(m["tris"]))
            self.assertGreater(len(m["tris"]), len(tris))
            self.assertLess(len(m["tris"]), len(tris) * 4 ** levels)
            self.assertEqual(bones[:6].tolist(), in_bones.tolist())

    def test_partial_split_has_no_t_junctions(self):
        # Edges that are not split leave no T-junction: every welded edge of the result has exactly two faces on a
        # closed mesh, triangles keep their winding, and per-triangle arrays follow their parent triangle.
        pos, nrm, tris = octahedron()
        ids = np.where(pos[:, 0] > 0, 2, 1)
        p2, n2, t2, _, _, _, parent = self.sp.subdivide(pos, nrm, tris, 80, split_ids=ids)
        pid = self.sp._weld(p2)
        e = np.sort(np.stack([pid[t2].reshape(-1), pid[t2[:, [1, 2, 0]]].reshape(-1)], 1), 1)
        _, count = np.unique(e, axis=0, return_counts=True)
        self.assertTrue((count == 2).all())
        self.assertEqual(len(parent), len(t2))
        fn = self.sp._face_normals(p2, t2)
        pn = self.sp._face_normals(pos, tris)[parent]
        self.assertTrue(((fn * pn).sum(1) > 0).all())
        # Hard edges: a split one comes back as its two halves, an unsplit one as it is.
        hard = np.array([[0, 2], [2, 4]])            # 0-2 joins two ids (not split), 2-4 one id (split)
        _, _, _, _, _, h2, _ = self.sp.subdivide(pos, nrm, tris, 80, hard=hard, split_ids=ids)
        hs = {frozenset(map(int, x)) for x in h2}
        self.assertIn(frozenset((0, 2)), hs)
        self.assertEqual(len(hs), 3)
        self.assertNotIn(frozenset((2, 4)), hs)
        # keep: triangles whose own edges are not split; an edge shared with a triangle that is not kept still is.
        keep = np.zeros(len(tris), bool)
        keep[:3] = True                              # (0,2,4), (0,2,5), (0,3,4): only 0-2 and 0-4 join kept ones
        p3, _, t3, _, _, _, parent3 = self.sp.subdivide(pos, nrm, tris, 80, keep=keep)
        self.assertEqual(np.bincount(parent3, minlength=len(tris)).tolist(), [2, 3, 3, 4, 4, 4, 4, 4])
        pid = self.sp._weld(p3)
        e = np.sort(np.stack([pid[t3].reshape(-1), pid[t3[:, [1, 2, 0]]].reshape(-1)], 1), 1)
        _, count = np.unique(e, axis=0, return_counts=True)
        self.assertTrue((count == 2).all())
        # With split_ids too, an edge needs both: ids 2 on x > 0 keep every edge to vertex 0 unsplit.
        _, _, t5, _, _, _, parent5 = self.sp.subdivide(pos, nrm, tris, 80, split_ids=ids, keep=keep)
        self.assertEqual(np.bincount(parent5, minlength=len(tris))[:3].tolist(), [2, 2, 2])
        # All split (no ids): children 4i..4i+3 as before.
        _, _, t4, _, _, _, parent4 = self.sp.subdivide(pos, nrm, tris, 80)
        self.assertEqual(parent4.tolist(), np.repeat(np.arange(len(tris)), 4).tolist())

    def test_pre30_hierarchy_top_pivots_hang_on_added_root(self):
        # Pre-3.0 files have no root pivot: read_pivots puts one in front and adds 1 to every parent index,
        # so a top level pivot's -1 becomes the root 0 (several top level pivots are allowed).
        q1, q2 = quat([0, 0, 1], 90), quat([1, 1, 0], 40)
        t1, t2, t3 = np.array([0, 0, 5.0]), np.array([1.0, -2, 0]), np.array([4.0, 0, 1])
        pivots = [("A", -1, t1, q1), ("B", 0, t2, q2), ("C", -1, t3, q2)]
        bones = self.sp.hierarchies(hierarchy("OLD", pivots, version=(2 << 16)))["OLD"]
        self.assertEqual(len(bones), 4)
        want = [(np.eye(3), np.zeros(3)), (rot(q1), t1), (rot(q1) @ rot(q2), rot(q1) @ t2 + t1), (rot(q2), t3)]
        for (r, t), (wr, wt) in zip(bones, want):
            np.testing.assert_allclose(r, wr, atol=1e-6)
            np.testing.assert_allclose(t, wt, atol=1e-6)

    def test_main_finds_hierarchy_in_other_file(self):
        # Characters keep their hierarchy in a file of its own; main reads it from any file it was given.
        raw, _, _ = self.skin_file()
        skel = next(raw[o:o + 8 + s] for t, o, s in self.sp.chunks(raw) if t == 0x100)
        mesh = raw[len(skel):]
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "skel.w3d").write_bytes(skel)
            (Path(tmp) / "char.w3d").write_bytes(mesh)
            out = Path(tmp) / "out"
            self.assertEqual(self.sp.main(["--files", str(Path(tmp) / "skel.w3d"), str(Path(tmp) / "char.w3d"),
                                           "--out", str(out)]), 0)
            rep = json.loads((out / "report.json").read_text())
            self.assertIsNone(rep["meshes"]["char.w3d/SKIN"]["skipped"])
            self.assertEqual(rep["fold_ratio"], 0.5)

    def test_split_edge_copies_take_the_same_end(self):
        # A seam: both triangles have their own copies of the edge A-B, numbered the other way round (A < B in one,
        # B' < A' in the other). The two new midpoints lie on one spot and must follow the same end's id (the
        # bone of a skin), or they pull apart when the bones move.
        pos = np.array([[0, 0, 0], [1, 0, 0], [0.5, 1, 0], [1, 0, 0], [0, 0, 0], [0.5, -1, 0]], float)
        nrm = np.tile([0, 0, 1.0], (6, 1))
        tris = np.array([[0, 1, 2], [3, 5, 4]])
        ids = np.array([1, 2, 1, 2, 1, 2], np.uint32)
        p2, _, _, _, (ids2,), _, _ = self.sp.subdivide(pos, nrm, tris, 35.0, (), [ids])
        key = [tuple(np.round(p, 5)) for p in p2]
        by_spot = {}
        for k, i in zip(key, ids2.tolist()):
            by_spot.setdefault(k, set()).add(i)
        self.assertTrue(all(len(v) == 1 for v in by_spot.values()), by_spot)

    def test_skin_finds_hierarchy_through_old_hmodel_chunk(self):
        # c_nod_sk_l0..l3 have no HLOD; an old HModel chunk (0x300, header 0x301: version, name, hierarchy name,
        # connection count) names the model's hierarchy, which lives in a file of its own.
        raw, world, _ = self.skin_file(with_hierarchy=False)
        skel = hierarchy("SKEL", [("ROOTTRANSFORM", -1, [0, 0, 0], [0, 0, 0, 1]), ("B1", 0, [0, 0, 0], [0, 0, 0, 1]),
                                  ("B2", 1, [0, 0, 0], [0, 0, 0, 1])])
        bones = self.sp.hierarchies(skel)
        hdr = struct.pack('<I16s16sH', 0x40001, b'BOX', b'SKEL', 1)
        hmodel = chunk(0x300, chunk(0x301, hdr) + chunk(0x304, struct.pack('<H', 0) + b'BOX.SKIN'.ljust(32, b'\0')),
                       True)
        out, info = self.sp.process_w3d(raw + hmodel, levels=1, crease_deg=80, extra_hierarchies=bones)
        self.assertIsNone(info["SKIN"]["skipped"])
        self.assertEqual(self.sp._hlod_hierarchy(raw + hmodel), {"BOX": "SKEL"})
        # Without the HModel chunk the skin is still left as it is.
        self.assertEqual(self.sp.process_w3d(raw, levels=1, crease_deg=80, extra_hierarchies=bones)[1]["SKIN"]
                         ["skipped"], "skin: hierarchy not found")

    def test_skins_off_leaves_skins_unchanged(self):
        # --no-skins (Task 2's skins=False): skins keep their bytes and are reported "skin"; rigid meshes still change.
        raw, _, _ = self.skin_file()
        out, info = self.sp.process_w3d(raw, levels=1, crease_deg=80, skins=False)
        self.assertEqual(out, raw)
        self.assertEqual(info["SKIN"]["skipped"], "skin")
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "char.w3d").write_bytes(raw)
            out_dir = Path(tmp) / "out"
            self.assertEqual(self.sp.main(["--files", str(Path(tmp) / "char.w3d"), "--out", str(out_dir),
                                           "--no-skins"]), 0)
            rep = json.loads((out_dir / "report.json").read_text())
            self.assertEqual(rep["meshes"]["char.w3d/SKIN"]["skipped"], "skin")
            self.assertFalse(rep["skins"])

    def test_skins_only_limits_skins_to_matching_files(self):
        # --skins-only v_* (GEO-02: vehicle skins were checked in motion, the flags, chains and trees of dsp_* were
        # not): skins of matching files are subdivided, skins of other files keep their bytes and are reported "skin".
        raw, _, _ = self.skin_file()
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "v_tank.w3d").write_bytes(raw)
            (Path(tmp) / "dsp_flag.w3d").write_bytes(raw)
            out_dir = Path(tmp) / "out"
            self.assertEqual(self.sp.main(["--files", str(Path(tmp) / "v_tank.w3d"), str(Path(tmp) / "dsp_flag.w3d"),
                                           "--out", str(out_dir), "--skins-only", "V_*"]), 0)
            rep = json.loads((out_dir / "report.json").read_text())
            self.assertIsNone(rep["meshes"]["v_tank.w3d/SKIN"]["skipped"])
            self.assertEqual(rep["meshes"]["dsp_flag.w3d/SKIN"]["skipped"], "skin")
            self.assertEqual(rep["skins_only"], ["v_*"])
            self.assertTrue((out_dir / "v_tank.w3d").exists())
            self.assertFalse((out_dir / "dsp_flag.w3d").exists())

    def test_skins_only_and_no_skins_exclusive(self):
        with self.assertRaises(SystemExit):
            self.sp.main(["--files", "x.w3d", "--out", "o", "--no-skins", "--skins-only", "v_*"])

    def test_skinned_mesh_without_hierarchy_skipped(self):
        raw, _, _ = self.skin_file(with_hierarchy=False)
        out, info = self.run_file(raw, levels=1, crease_deg=35)
        self.assertEqual(out, raw)
        self.assertIn("hierarchy", info["SKIN"]["skipped"])

    def test_uv_seam_kept(self):
        # Two triangles sharing the edge (0,0,0)-(1,0,0) in space, each with its own vertices and UV island.
        pos = np.array([[0, 0, 0], [1, 0, 0], [0.5, 1, 0], [0, 0, 0], [0.5, -1, 0], [1, 0, 0]], float)
        nrm = np.tile([0, 0, 1.0], (6, 1))
        uv = np.array([[0, 0], [1, 0], [0.5, 1], [5, 5], [5.5, 4], [6, 5]], float)
        tris = np.array([[0, 1, 2], [3, 4, 5]])
        out, _ = self.run_file(mesh_bytes("SEAM", pos, nrm, tris, uv=uv), levels=1, crease_deg=35)
        m = read_mesh(self.sp, out)
        p, u = m["pos"], m["uv"][0]
        mid = np.where(np.linalg.norm(p - [0.5, 0, 0], axis=1) < 1e-6)[0]
        self.assertEqual(len(mid), 2, "the seam's midpoint must exist once per UV island")
        self.assertEqual(sorted(tuple(np.round(u[i], 5)) for i in mid), [(0.5, 0.0), (5.5, 5.0)])
        # Every child triangle uses UVs of a single island (no texture stretched across the seam).
        for t in m["tris"]:
            island = u[t, 0] > 3
            self.assertTrue(island.all() or not island.any())

    def test_per_vertex_and_per_triangle_arrays_carried(self):
        pos, nrm, tris = octahedron()
        dcg = np.tile([200, 100, 50, 255], (6, 1))
        dcg[0] = [0, 0, 0, 255]
        out, _ = self.run_file(mesh_bytes("COL", pos, nrm, tris, dcg=dcg, per_tri_tex=True), levels=1, crease_deg=35)
        m = read_mesh(self.sp, out)
        self.assertEqual(m["dcg"][0].shape, (len(m["pos"]), 4))
        self.assertEqual(m["dcg"][0][:6].tolist(), dcg.tolist())          # old vertices keep their colour
        self.assertEqual(len(m["tex_ids"][0]), len(m["tris"]))
        self.assertEqual(m["tex_ids"][0].tolist(), np.repeat(np.arange(8) % 2, 4).tolist())
        self.assertTrue((m["surface"] == 13).all())

    def test_roundtrip_chunks(self):
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("OCTA", pos, nrm, tris) + chunk(0x100, chunk(0x101, bytes(36)), True)
        self.assertEqual(self.sp.write_mesh(self.sp.read_mesh(raw[:len(raw) - 8 - 44])), raw[:len(raw) - 8 - 44])
        out, info = self.run_file(raw, levels=0, crease_deg=35)
        self.assertEqual(out, raw)

    def test_main_writes_meshes_and_report(self):
        pos, nrm, tris = octahedron()
        c = cube()
        files = {"veh_a.w3d": mesh_bytes("A", pos, nrm, tris), "bld_b.w3d": mesh_bytes("B", *c, attr=0x10)}
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "src"
            src.mkdir()
            for n, b in files.items():
                (src / n).write_bytes(b)
            out = Path(tmp) / "out"
            self.assertEqual(self.sp.main(["--files", str(src / "veh_a.w3d"), str(src / "bld_b.w3d"),
                                           "--out", str(out), "--levels", "1"]), 0)
            rep = json.loads((out / "report.json").read_text())
            self.assertEqual(rep["meshes"]["veh_a.w3d/A"]["tris_out"], 32)
            self.assertIn("collision", rep["meshes"]["bld_b.w3d/B"]["skipped"])
            # A file with no changed mesh is not written (it would only shadow the archive's copy).
            self.assertEqual(sorted(p.name for p in out.iterdir()), ["report.json", "veh_a.w3d"])
            self.assertEqual(rep["bytes"], (out / "veh_a.w3d").stat().st_size)
            self.assertIn("seconds", rep)


# W3dShaderStruct: DepthCompare, DepthMask, ColorMask, DestBlend, FogFunc, PriGradient, SecGradient, SrcBlend, Texturing,
# DetailColorFunc, DetailAlphaFunc, ShaderPreset, AlphaTest, PostDetailColorFunc, PostDetailAlphaFunc, pad.
def shader_bytes(dest=0, src=1, alpha_test=0):
    b = bytearray(16)
    b[3], b[7], b[12] = dest, src, alpha_test
    return bytes(b)


ALPHA_BLEND = shader_bytes(dest=5, src=2)       # ONE_MINUS_SRC_ALPHA / SRC_ALPHA


def mix_bytes(files):
    """A MIX1 archive (Code/wwlib/mixfile.cpp) holding {name: bytes}."""
    names = sorted(files)
    data, infos, off = b'', [], 12
    for n in names:
        infos.append((0, off + len(data), len(files[n])))
        data += files[n]
    hoff = 12 + len(data)
    table = struct.pack('<I', len(names)) + b''.join(struct.pack('<III', *i) for i in infos)
    noff = hoff + len(table)
    ntab = struct.pack('<I', len(names)) + b''.join(bytes([len(n) + 1]) + n.encode() + b'\0' for n in names)
    return struct.pack('<4sII', b'MIX1', hoff, noff) + data + table + ntab


def hlod_bytes(names, bones, htree='BOX'):
    sub = b''.join(chunk(0x704, struct.pack('<I', b) + n.encode().ljust(32, b'\0')) for n, b in zip(names, bones))
    arr = chunk(0x703, struct.pack('<If', len(names), 0.0)) + sub
    hdr = struct.pack('<II', 0x10000, 1) + b'BOX'.ljust(16, b'\0') + htree.encode().ljust(16, b'\0')
    return chunk(0x700, chunk(0x701, hdr) + chunk(0x702, arr, True), True)


def fake_game(root, always=None, always2=None, maps=None):
    """<root>/Data with always.dat (and Always2.dat / map archives) built from {name: bytes}."""
    data = Path(root) / "Data"
    data.mkdir(parents=True, exist_ok=True)
    (data / "always.dat").write_bytes(mix_bytes(always or {}))
    if always2 is not None:
        (data / "Always2.dat").write_bytes(mix_bytes(always2))
    for arc, files in (maps or {}).items():
        (data / arc).write_bytes(mix_bytes(files))
    return Path(root)


@unittest.skipIf(np is None, "numpy not installed")
class HDMeshesTests(unittest.TestCase):
    """make(): the smooth vehicle meshes of the HD generator (GEO-02)."""

    @classmethod
    def setUpClass(cls):
        cls.hm = load()

    def round_mesh(self, name="A", **kw):
        pos, nrm, tris = octahedron()
        return mesh_bytes(name, pos, nrm, tris, **kw)

    def test_blended_mesh_skipped(self):
        # A mesh the engine sorts (first pass blends, no alpha test) is written unchanged and reported "blended".
        raw = self.round_mesh("GLASS", shader=ALPHA_BLEND)
        out, info = self.hm.process_w3d(raw, levels=1, crease_deg=35, skip_blended=True)
        self.assertEqual(out, raw)
        self.assertEqual(info["GLASS"]["skipped"], "blended")
        # Alpha tested (cutout) meshes are not sorted: subdivided.
        raw = self.round_mesh("CUT", shader=shader_bytes(dest=5, src=2, alpha_test=1))
        out, info = self.hm.process_w3d(raw, levels=1, crease_deg=35, skip_blended=True)
        self.assertIsNone(info["CUT"]["skipped"])
        # The probe's default keeps them (the measurements of td-415272 compare both).
        raw = self.round_mesh("GLASS", shader=ALPHA_BLEND)
        _, info = self.hm.process_w3d(raw, levels=1, crease_deg=35)
        self.assertIsNone(info["GLASS"]["skipped"])
        # Through make(): reported per file with its reason.
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_glass.w3d": raw, "v_a.w3d": self.round_mesh()})
            rep = self.hm.make(str(game), str(game / "Data" / "HD" / "meshes"), 1)
            self.assertEqual(rep["files"]["v_glass.w3d"]["skipped"], {"GLASS": "blended"})
            self.assertFalse(rep["files"]["v_glass.w3d"]["written"])
            self.assertEqual(rep["skipped"].get("blended"), 1)
            self.assertFalse((game / "Data" / "HD" / "meshes" / "v_glass.w3d").exists())

    def test_mostly_opaque_sorted_mesh_subdivided(self):
        # A sorted mesh whose blended part is small (the Nod buggy's tyre: opaque tread, blended hub decal in the same
        # first pass) is subdivided; the sorting pool draws its opaque triangles first (td-b90689). Its blended
        # triangles keep their shader.
        pos, nrm, tris = octahedron()
        ids = [1, 1, 1, 0, 0, 0, 0, 0]
        raw = mesh_bytes("TYRE", pos, nrm, tris, shaders=[bytes(16), ALPHA_BLEND], shader_ids=ids)
        out, info = self.hm.process_w3d(raw, levels=1, crease_deg=35, skip_blended=True)
        self.assertIsNone(info["TYRE"]["skipped"])
        # Its blended triangles are not split among themselves (td-9497d7): edges 0-2 and 0-4 join only blended
        # triangles and stay; the blended triangles along the opaque ones become two or three (no T-junctions).
        self.assertEqual(info["TYRE"]["tris_out"], 5 * 4 + 2 + 3 + 3)
        m = self.hm.read_mesh(out)
        sid = next(n for n in next(self.hm._passes(m["node"].kids)).kids if n.typ == 0x3A)
        self.assertEqual(int((np.frombuffer(sid.data, '<u4') == 1).sum()), 8)
        # A hub decal that is its own piece of geometry (the buggy's and Nod truck's tyres) stays as it is at every
        # level: the mask follows the triangles from level to level.
        dpos = np.vstack([pos, [[1.1, -0.2, -0.2], [1.1, 0.2, -0.2], [1.1, 0.2, 0.2], [1.1, -0.2, 0.2]]])
        dtris = np.vstack([tris, [[6, 7, 8], [6, 8, 9]]])
        dnrm = np.vstack([nrm, np.tile([1.0, 0, 0], (4, 1))])
        raw = mesh_bytes("TYRE", dpos, dnrm, dtris, shaders=[bytes(16), ALPHA_BLEND], shader_ids=[0] * 8 + [1, 1])
        out, info = self.hm.process_w3d(raw, levels=2, crease_deg=35, skip_blended=True)
        self.assertEqual(info["TYRE"]["tris_out"], 8 * 16 + 2)
        m = self.hm.read_mesh(out)
        sid = np.frombuffer(next(n for n in next(self.hm._passes(m["node"].kids)).kids if n.typ == 0x3A).data, '<u4')
        self.assertEqual(int((sid == 1).sum()), 2)
        np.testing.assert_allclose(m["pos"][m["tris"][sid == 1]].reshape(-1, 3)[:, 0], 1.1, atol=1e-6)
        # Mostly blended (more than half of the triangles): left as it is, like a fully blended decal or glass.
        raw = mesh_bytes("GUN", pos, nrm, tris, shaders=[bytes(16), ALPHA_BLEND], shader_ids=[1, 1, 1, 1, 1, 0, 0, 0])
        out, info = self.hm.process_w3d(raw, levels=1, crease_deg=35, skip_blended=True)
        self.assertEqual(out, raw)
        self.assertEqual(info["GUN"]["skipped"], "blended")
        # A static sort level sorts the whole mesh: skipped whatever its shaders.
        raw = bytearray(mesh_bytes("SORTED", pos, nrm, tris))
        struct.pack_into('<i', raw, 16 + 56, 1)         # mesh chunk header 8 + header chunk header 8
        out, info = self.hm.process_w3d(bytes(raw), levels=1, crease_deg=35, skip_blended=True)
        self.assertEqual(info["SORTED"]["skipped"], "blended")

    def test_collision_meshes_byte_identical(self):
        hull = self.round_mesh("HULL", attr=0x20)
        coll = self.round_mesh("BOXCOLL", attr=0x10)
        raw = hull + coll + self.round_mesh("WHEEL") + hlod_bytes(["BOX.HULL", "BOX.WHEEL"], [0, 1])
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_tank.w3d": raw})
            out_dir = game / "Data" / "HD" / "meshes"
            self.hm.make(str(game), str(out_dir), 1)
            out = (out_dir / "v_tank.w3d").read_bytes()
            meshes = {self.hm.read_mesh(out[o:o + 8 + s])["name"]: out[o:o + 8 + s]
                      for t, o, s in self.hm.chunks(out) if t == 0}
            for name, orig in (("HULL", hull), ("BOXCOLL", coll)):
                m = self.hm.read_mesh(meshes[name])
                self.assertTrue(m["attr"] & 0x1000 or name == "BOXCOLL", name)
                self.assertEqual(m["attr"] & 0xFF0, self.hm.read_mesh(orig)["attr"] & 0xFF0)
                a, b = bytearray(meshes[name]), bytearray(orig)
                a[20:24] = b[20:24] = b'\0\0\0\0'          # the header's attributes (hidden flag)
                self.assertEqual(a, b, name)
            # The collision-only box is no render mesh of an HLOD: unchanged, and hidden only if it was.
            self.assertEqual(meshes["BOXCOLL"], coll)
            self.assertIn("HULL~S", meshes)                # the render copy of the hit mesh

    def test_file_with_only_skipped_meshes_not_written(self):
        raw = self.round_mesh("BOXCOLL", attr=0x10)
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_box.w3d": raw})
            out_dir = game / "Data" / "HD" / "meshes"
            rep = self.hm.make(str(game), str(out_dir), 1)
            self.assertFalse((out_dir / "v_box.w3d").exists())
            self.assertEqual(json.loads((out_dir / "meshes.json").read_text())["files"], [])
            self.assertFalse(rep["files"]["v_box.w3d"]["written"])

    def test_sources_vehicles_props_and_characters_of_always_only(self):
        r = self.round_mesh()
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_a.w3d": r, "dsp_b.w3d": r, "p_c.w3d": r, "w_rock1.w3d": r, "c_man.w3d": r,
                                          "bld_x.w3d": r},
                             always2={"v_d.w3d": r}, maps={"C&C_Field.mix": {"v_map.w3d": r}})
            out_dir = game / "Data" / "HD" / "meshes"
            rep = self.hm.make(str(game), str(out_dir), 1)
            self.assertEqual(sorted(rep["files"]),
                             ["c_man.w3d", "dsp_b.w3d", "p_c.w3d", "v_a.w3d", "v_d.w3d", "w_rock1.w3d"])
            self.assertEqual(sorted(p.name for p in out_dir.iterdir() if p.suffix == ".w3d"), sorted(rep["files"]))

    def test_skins_in_vehicle_and_prop_files(self):
        # Vehicle skins (treads) and prop skins (flags, windsocks, chains, Tiberium trees) were checked in motion
        # (td-3c2d18, td-55603c); skins=False keeps every skin.
        sp_tests = SubdivProbeTests()
        sp_tests.sp = self.hm
        skin, _, _ = sp_tests.skin_file()
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_tank.w3d": skin, "dsp_flag.w3d": skin})
            out_dir = game / "Data" / "HD" / "meshes"
            rep = self.hm.make(str(game), str(out_dir), 1)
            self.assertEqual(rep["files"]["v_tank.w3d"]["skipped"], {})
            self.assertEqual(rep["files"]["dsp_flag.w3d"]["skipped"], {})
            rep = self.hm.make(str(game), str(out_dir), 1, skins=False)
            self.assertEqual(rep["files"]["v_tank.w3d"]["skipped"], {"SKIN": "skin"})
            self.assertEqual(rep["files"]["dsp_flag.w3d"]["skipped"], {"SKIN": "skin"})
            self.assertFalse(json.loads((out_dir / "meshes.json").read_text())["skins"])

    def test_skins_in_character_files(self):
        # Characters (c_* bodies and heads, SmoothCharacters) are skins: only single-bone edges are split (td-3c2d18), so
        # they do not stretch in motion.
        sp_tests = SubdivProbeTests()
        sp_tests.sp = self.hm
        skin, _, _ = sp_tests.skin_file()
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"c_gdi_gr_l0.w3d": skin})
            out_dir = game / "Data" / "HD" / "meshes"
            rep = self.hm.make(str(game), str(out_dir), 1)
            self.assertEqual(rep["files"]["c_gdi_gr_l0.w3d"]["skipped"], {})
            self.assertTrue(rep["files"]["c_gdi_gr_l0.w3d"]["written"])
            self.assertEqual(json.loads((out_dir / "meshes.json").read_text())["files"], ["c_gdi_gr_l0.w3d"])

    def test_characters_round_where_vehicles_keep_creases(self):
        # A six-sided tube bends 60 degrees at each long edge: on a vehicle that is a crease (angular armour stays hard),
        # on a character it is a low-poly limb, rounded (CHARACTER_CREASE_DEG, no lone-fold rule).
        pos, nrm, tris = cylinder(6)
        raw = mesh_bytes("TUBE", pos, nrm, tris)
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_tube.w3d": raw, "c_tube.w3d": raw})
            out_dir = game / "Data" / "HD" / "meshes"
            self.hm.make(str(game), str(out_dir), 1)
            def roundness(name):
                # Radii of the middle ring (the open ends are creases either way): flat sides between hard corners have
                # min / max = cos 30 degrees; Loop pulls the corners in towards a circle.
                m = read_mesh(self.hm, (out_dir / name).read_bytes())
                ring = m["pos"][np.abs(m["pos"][:, 2] - 0.5) < 1e-6]
                r = np.linalg.norm(ring[:, :2], axis=1)
                return float(r.min() / r.max()), float(r.max())
            ratio_v, corner_v = roundness("v_tube.w3d")
            ratio_c, corner_c = roundness("c_tube.w3d")
            self.assertAlmostEqual(corner_v, 1.0, places=5)      # the vehicle's corners stay where they were
            self.assertAlmostEqual(ratio_v, np.cos(np.pi / 6), places=4)
            self.assertLess(corner_c, 0.99)
            self.assertGreater(ratio_c, ratio_v + 0.03)

    def test_meshes_written_atomically(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_a.w3d": self.round_mesh()})
            out_dir = game / "Data" / "HD" / "meshes"
            real = self.hm._write_bytes

            def broken(f, data):
                f.write(data[:len(data) // 2])
                raise OSError("disk full")
            self.hm._write_bytes = broken
            try:
                with self.assertRaises(OSError):
                    self.hm.make(str(game), str(out_dir), 1)
            finally:
                self.hm._write_bytes = real
            left = sorted(p.name for p in out_dir.iterdir()) if out_dir.exists() else []
            self.assertNotIn("v_a.w3d", left)
            self.assertEqual([n for n in left if n != "meshes.json"], [], "no partial or temporary file")
            if "meshes.json" in left:
                self.assertEqual(json.loads((out_dir / "meshes.json").read_text())["files"], [])
            # A rerun finishes the job (the interrupted run's name is the generator's own, not a foreign file).
            self.hm.make(str(game), str(out_dir), 1)
            self.assertTrue((out_dir / "v_a.w3d").exists())

    def test_existing_foreign_file_kept(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_a.w3d": self.round_mesh(), "v_b.w3d": self.round_mesh("B")})
            out_dir = game / "Data" / "HD" / "meshes"
            out_dir.mkdir(parents=True)
            (out_dir / "v_mine.w3d").write_bytes(b"player's own")
            (out_dir / "v_b.w3d").write_bytes(b"player's own b")
            rep = self.hm.make(str(game), str(out_dir), 1)
            self.assertEqual((out_dir / "v_mine.w3d").read_bytes(), b"player's own")
            self.assertEqual((out_dir / "v_b.w3d").read_bytes(), b"player's own b")
            self.assertFalse(rep["files"]["v_b.w3d"]["written"])
            self.assertEqual(rep["files"]["v_b.w3d"]["reason"], "foreign file")
            index = json.loads((out_dir / "meshes.json").read_text())
            self.assertEqual(index["files"], ["v_a.w3d"])
            # A rerun at another level still leaves them alone and replaces its own file.
            before = (out_dir / "v_a.w3d").read_bytes()
            self.hm.make(str(game), str(out_dir), 2)
            self.assertEqual((out_dir / "v_mine.w3d").read_bytes(), b"player's own")
            self.assertEqual((out_dir / "v_b.w3d").read_bytes(), b"player's own b")
            self.assertNotEqual((out_dir / "v_a.w3d").read_bytes(), before)

    def test_meshes_json_lists_written_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_a.w3d": self.round_mesh(), "p_box.w3d": self.round_mesh("C", attr=0x10)})
            out_dir = game / "Data" / "HD" / "meshes"
            rep = self.hm.make(str(game), str(out_dir), 2)
            index = json.loads((out_dir / "meshes.json").read_text())
            self.assertEqual(index["files"], ["v_a.w3d"])
            self.assertEqual(index["level"], 2)
            self.assertTrue(index["skins"])
            self.assertEqual(index["version"], self.hm.HD_VERSION)
            self.assertNotIn("pending", index)
            self.assertEqual(rep["bytes"], (out_dir / "v_a.w3d").stat().st_size)
            self.assertIn("seconds", rep)
            # A file the generator wrote before but no longer makes is removed (it is its own).
            game2 = fake_game(tmp, always={"p_box.w3d": self.round_mesh("C", attr=0x10)})
            self.hm.make(str(game2), str(out_dir), 1)
            self.assertFalse((out_dir / "v_a.w3d").exists())
            self.assertEqual(json.loads((out_dir / "meshes.json").read_text())["files"], [])

    def test_progress_reported(self):
        seen = []
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"v_a.w3d": self.round_mesh(), "v_b.w3d": self.round_mesh("B")})
            self.hm.make(str(game), str(game / "Data" / "HD" / "meshes"), 1, progress=lambda d, t: seen.append((d, t)))
        self.assertEqual(seen[-1], (2, 2))

    def make_install(self, game, version):
        """A complete Data/HD of that generator version (empty stand-ins for every file the setup checks)."""
        recipe = json.loads((ROOT / "setup" / "hd" / "hd_recipe.json").read_text())
        hd = game / "Data" / "HD"
        (hd / "materials").mkdir(parents=True)
        for stem in recipe["hd"]:
            (hd / (stem + ".dds")).write_bytes(b"DDS old")
        for stem in recipe["materials"]:
            (hd / "materials" / (stem + "_mat.png")).write_bytes(b"PNG old")
        for f in ("materials.txt", "materials.json"):
            (hd / "materials" / f).write_text("old")
        (hd / "hud").mkdir()
        for stem in recipe.get("hud", ()):             # HD HUD pictures (version 14)
            (hd / "hud" / (stem + ".dds")).write_bytes(b"DDS old")
        (hd / "version.txt").write_text(f"{version}\n")
        (game / "Data" / "mgwep_ag_2.w3d").write_bytes(b"monitor")
        return hd

    def run_make_hd(self, *args):
        return subprocess.run([sys.executable, "-I", str(ROOT / "setup" / "hd" / "make_hd.py"), *args],
                              capture_output=True, text=True, timeout=300)

    def test_version_12_and_13_install_without_upscaler_keeps_the_set(self):
        # A version 12 or 13 set lacks only the HUD pictures; without the upscaler they cannot be made: the run warns, keeps
        # every file and the old stamp (the next setup run tries again) and does not fail (the setup would remove the set).
        for version in (12, 13):
            with tempfile.TemporaryDirectory() as tmp:
                game = fake_game(Path(tmp) / "game", always={"v_a.w3d": self.round_mesh()})
                hd = self.make_install(game, version)
                for p in (hd / "hud").iterdir():
                    p.unlink()
                r = self.run_make_hd("--game", str(game))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertIn("HD HUD pictures not made", r.stdout)
                self.assertEqual(int((hd / "version.txt").read_text()), version)
                recipe = json.loads((ROOT / "setup" / "hd" / "hd_recipe.json").read_text())
                self.assertTrue(all((hd / (s + ".dds")).exists() for s in recipe["hd"]))
                r = self.run_make_hd("--repair", str(hd), "--listed")
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                self.assertEqual(int((hd / "version.txt").read_text()), version)

    def test_current_install_meshes_only(self):
        # No upscaler and no texconv (not in the repo): a complete set of the current version needs neither for the meshes.
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(Path(tmp) / "game", always={"v_a.w3d": self.round_mesh()})
            hd = self.make_install(game, self.hm.HD_VERSION)
            stamp = {p: (p.stat().st_mtime_ns, p.read_bytes()) for p in hd.rglob("*") if p.is_file() and p.name != "version.txt"}
            r = self.run_make_hd("--game", str(game), "--meshes", "1")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue((hd / "meshes" / "v_a.w3d").exists())
            self.assertEqual(json.loads((hd / "meshes" / "meshes.json").read_text())["level"], 1)
            self.assertEqual(int((hd / "version.txt").read_text()), self.hm.HD_VERSION)
            for p, (mtime, data) in stamp.items():
                self.assertEqual((p.stat().st_mtime_ns, p.read_bytes()), (mtime, data), str(p))
            self.assertFalse((game / "_hd_work").exists())
            # The setup's repair run of a current set: no texture rewritten either.
            r = self.run_make_hd("--repair", str(hd), "--listed", "--meshes", "2")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertEqual(json.loads((hd / "meshes" / "meshes.json").read_text())["level"], 2)
            self.assertEqual(int((hd / "version.txt").read_text()), self.hm.HD_VERSION)
            for p, (mtime, data) in stamp.items():
                self.assertEqual((p.stat().st_mtime_ns, p.read_bytes()), (mtime, data), str(p))

    def test_version_5_and_6_textures_are_not_current(self):
        # Version 7 changed the upscaler of natural surfaces and walls: a version 5 or 6 set is made again (here: the
        # meshes first, then no texconv to make the textures with), and keeps its old stamp and maps until that is done.
        for version in (5, 6):
            with tempfile.TemporaryDirectory() as tmp:
                game = fake_game(Path(tmp) / "game", always={"v_a.w3d": self.round_mesh()})
                hd = self.make_install(game, version)
                r = self.run_make_hd("--game", str(game), "--meshes", "1")
                self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
                self.assertIn("texconv.exe not found", r.stdout)
                self.assertNotIn("material maps made again", r.stdout)
                self.assertTrue((hd / "meshes" / "v_a.w3d").exists())
                self.assertEqual(int((hd / "version.txt").read_text()), version)

    def test_meshes_without_textures(self):
        # The setup's mesh option without HD textures: only the meshes, no version stamp (that is the textures').
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(Path(tmp) / "game", always={"v_a.w3d": self.round_mesh()})
            r = self.run_make_hd("--game", str(game), "--no-textures", "--meshes", "1")
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            hd = game / "Data" / "HD"
            self.assertTrue((hd / "meshes" / "v_a.w3d").exists())
            self.assertFalse((hd / "version.txt").exists())
            self.assertEqual([p.name for p in hd.glob("*.dds")], [])


def welded_edge_counts(sp, m):
    """How many triangles use each welded edge of a mesh read with read_mesh."""
    pid = sp._weld(m["pos"])
    t = pid[m["tris"]]
    e = np.sort(np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]), 1)
    _, counts = np.unique(e, axis=0, return_counts=True)
    return counts


def uncovered_open_edges(sp, m, tol=1e-4):
    """Open edges of a mesh that no other open edge covers (a T-junction is closed, a crack is not)."""
    pid = sp._weld(m["pos"])
    t = pid[m["tris"]]
    e = np.sort(np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]), 1)
    u, c = np.unique(e, axis=0, return_counts=True)
    rp = np.zeros((pid.max() + 1, 3))
    rp[pid] = m["pos"]
    op = u[c == 1]
    A, B = rp[op[:, 0]], rp[op[:, 1]]
    bad = 0
    for i in range(len(op)):
        for f in (0.25, 0.5, 0.75):
            x = A[i] + f * (B[i] - A[i])
            d = B - A
            tt = np.clip(((x - A) * d).sum(1) / np.maximum((d * d).sum(1), 1e-30), 0, 1)
            dist = np.linalg.norm(A + tt[:, None] * d - x, axis=1)
            dist[i] = np.inf
            if dist.min() > tol:
                bad += 1
                break
    return bad


def l_block():
    """An L-shaped prism (one concave edge along z at x=y=1) of unit squares, one vertex per face corner."""
    outline = [(0, 0), (1, 0), (2, 0), (2, 1), (1, 1), (1, 2), (0, 2), (0, 1)]
    pos, nrm, tris = [], [], []

    def quad(q, n):
        k = len(pos)
        pos.extend(q)
        nrm.extend([n] * 4)
        tris.extend([(k, k + 1, k + 2), (k, k + 2, k + 3)])
    for i in range(8):
        (x0, y0), (x1, y1) = outline[i], outline[(i + 1) % 8]
        n = np.array([y1 - y0, x0 - x1, 0.0])
        quad([(x0, y0, 0), (x1, y1, 0), (x1, y1, 1), (x0, y0, 1)], n / np.linalg.norm(n))
    # Caps of three unit squares each: the seams between them are flat (soft).
    for z, n in ((1, (0, 0, 1.0)), (0, (0, 0, -1.0))):
        for (x0, y0, x1, y1) in ((0, 0, 1, 1), (1, 0, 2, 1), (0, 1, 1, 2)):
            q = [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)]
            quad(q if z == 1 else q[::-1], n)
    return np.array(pos, float), np.array(nrm, float), np.array(tris)


def atlas_box(n=4, seed=7):
    """A unit cube whose faces are n x n grids with jittered inner points (thin, slanted triangles at the edges), one
    vertex per triangle corner, and every triangle mapped into its own cell of a texture atlas (as the lightmap UVs of a
    building shell). Returns pos, nrm, tris, uv and the UV triangle of each input triangle."""
    rng = np.random.default_rng(seed)
    c = np.array([[x, y, z] for x in (0, 1) for y in (0, 1) for z in (0, 1)], float)
    faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    pos, nrm, tris, uv = [], [], [], []
    side = int(np.ceil(np.sqrt(6 * 2 * n * n)))
    for f in faces:
        q = c[list(f)]
        o, du, dv = q[0], q[1] - q[0], q[3] - q[0]
        fn = np.cross(du, dv)
        fn /= np.linalg.norm(fn)
        g = np.linspace(0, 1, n + 1)
        st = np.stack(np.meshgrid(g, g, indexing='ij'), -1)
        st[1:-1, 1:-1] += rng.uniform(-0.35, 0.35, (n - 1, n - 1, 2)) / n
        for i in range(n):
            for j in range(n):
                for tri in (((i, j), (i + 1, j), (i + 1, j + 1)), ((i, j), (i + 1, j + 1), (i, j + 1))):
                    k = len(pos)
                    cell = len(tris)
                    cu, cv = cell % side, cell // side
                    for a, b in tri:
                        s, t = st[a, b]
                        pos.append(o + s * du + t * dv)
                        nrm.append(fn)
                        uv.append(((cu + 0.1 + 0.8 * s) / side, (cv + 0.1 + 0.8 * t) / side))
                    tris.append((k, k + 1, k + 2))
    tris = np.array(tris)
    uv = np.array(uv, float)
    return np.array(pos, float), np.array(nrm, float), tris, uv, uv[tris]


def inside_some_uv_triangle(uv, uv_tris, eps=1e-4):
    """Per UV point: whether it lies inside (or on) one of the UV triangles."""
    a, b, c = uv_tris[:, 0], uv_tris[:, 1], uv_tris[:, 2]
    out = np.zeros(len(uv), bool)
    for k, p in enumerate(uv):
        def cross(x, y):
            return (y[:, 0] - x[:, 0]) * (p[1] - x[:, 1]) - (y[:, 1] - x[:, 1]) * (p[0] - x[:, 0])
        d1, d2, d3 = cross(a, b), cross(b, c), cross(c, a)
        area = np.abs(d1 + d2 + d3) + 1e-12
        lo = np.minimum(np.minimum(d1, d2), d3) / area
        hi = np.maximum(np.maximum(d1, d2), d3) / area
        out[k] = ((lo > -eps) | (hi < eps)).any()
    return out


@unittest.skipIf(np is None, "numpy not installed")
class BevelTests(unittest.TestCase):
    """Bevelled buildings (SmoothBuildings): bevel(), bevel_mesh(), make() for mg*_ / mn*_ files."""

    @classmethod
    def setUpClass(cls):
        cls.hm = load()

    def bevelled(self, pos, nrm, tris, width=0.1, **kw):
        out, info = self.hm.bevel_w3d(mesh_bytes("B", pos, nrm, tris, **kw), width)
        return read_mesh(self.hm, out), info["B"]

    def test_cube_edges_bevelled_inside_the_box_and_closed(self):
        for shared in (False, True):
            pos, nrm, tris = cube(shared_normals=shared)
            m, info = self.bevelled(pos, nrm, tris, width=0.1)
            self.assertIsNone(info["skipped"])
            self.assertEqual(info["edges"], 12)
            p = m["pos"]
            # Only material taken away: everything stays inside the box, the corners are cut off.
            self.assertTrue(((p > -1e-5) & (p < 1 + 1e-5)).all())
            for c in pos:
                self.assertGreater(np.linalg.norm(p - c, axis=1).min(), 0.05)
            # No cracks: every welded edge belongs to exactly two triangles.
            self.assertTrue((welded_edge_counts(self.hm, m) == 2).all())
            # The faces keep their planes: the vertices of the original triangles lie on a face, 0.1 from each edge.
            on_face = (np.abs(p) < 1e-5) | (np.abs(p - 1) < 1e-5)
            face_v = np.unique(m["tris"][:12])
            self.assertTrue(on_face[face_v].any(1).all())
            inset = (np.abs(p[face_v] - 0.1) < 1e-4) | (np.abs(p[face_v] - 0.9) < 1e-4)
            self.assertTrue((inset.sum(1) == 2).all())
            # Header counts follow, normals are unit length and point outwards.
            self.assertEqual(m["header_tris"], len(m["tris"]))
            self.assertEqual(m["header_verts"], len(m["pos"]))
            np.testing.assert_allclose(np.linalg.norm(m["nrm"], axis=1), 1, atol=1e-5)
            self.assertTrue(((m["nrm"] * (p - 0.5)).sum(1) > 0).all())
            fn = np.cross(p[m["tris"][:, 1]] - p[m["tris"][:, 0]], p[m["tris"][:, 2]] - p[m["tris"][:, 0]])
            self.assertTrue(((fn * (p[m["tris"]].mean(1) - 0.5)).sum(1) > 0).all(), "a triangle faces inwards")
            # The middle of a strip is rounded outwards past the flat chamfer.
            r = np.abs(p - 0.5).max(1)
            self.assertAlmostEqual(r.max(), 0.5, places=4)

    def test_uvs_stay_in_place_on_the_faces(self):
        # Top face mapped by XY: a moved corner of it keeps the texture where it was (planar mapping extended).
        pos, nrm, tris = cube(shared_normals=False)
        m, _ = self.bevelled(pos, nrm, tris, width=0.1, uv=pos[:, :2])
        top = np.unique(m["tris"][:12][np.all(np.abs(m["pos"][m["tris"][:12]][:, :, 2] - 1) < 1e-5, 1)])
        np.testing.assert_allclose(m["uv"][0][top], m["pos"][top, :2], atol=1e-5)

    def test_uvs_never_leave_the_input_triangles(self):
        # Lightmap UVs of a shell are an atlas: each patch only covers its own triangles. A new vertex's UVs come from an
        # input triangle at its place (clamped to it), never from a triangle's mapping extended over the face plane, which
        # reads a neighbouring patch or empty atlas (td-da644b review: black slit and cream strips on the Hand of Nod).
        pos, nrm, tris, uv, uv_tris = atlas_box()
        m, info = self.bevelled(pos, nrm, tris, width=0.15, uv=uv)
        self.assertIsNone(info["skipped"])
        self.assertTrue((welded_edge_counts(self.hm, m) == 2).all())
        bad = ~inside_some_uv_triangle(m["uv"][0], uv_tris)
        self.assertFalse(bad.any(), f"{bad.sum()} of {len(bad)} UVs outside every input UV triangle")

    def test_long_edges_get_wider_bevels(self):
        # A 12 x 3 x 3 m block: the long edges take run_share of their 12 m run (0.72, capped at max_width 0.6), the 3 m
        # ones stay at the minimum width (0.06 * 3 < 0.25).
        pos, nrm, tris = cube(shared_normals=False)
        pos = pos * [12.0, 3.0, 3.0]
        res = self.hm.bevel(pos, nrm, tris, 0.25, max_width=0.6, part=None)
        p = res["pos"]
        face = np.unique(res["tris"][:12])                      # the moved corners of the original faces
        q = p[face]
        top = q[np.isclose(q[:, 2], 3.0)]                       # top face: 0.6 in from the long edges (y), 0.25 from the ends
        np.testing.assert_allclose(np.sort(np.unique(np.round(top[:, 1], 4))), [0.6, 2.4], atol=1e-4)
        np.testing.assert_allclose(np.sort(np.unique(np.round(top[:, 0], 4))), [0.25, 11.75], atol=1e-4)
        # Split along the length, the run is still the whole edge.
        runs = self.hm._edge_runs(np.array([0, 1, 5]), np.array([1, 2, 6]),
                                  np.array([[0, 0, 0], [4, 0, 0], [0, 5, 0.]]), np.array([[4, 0, 0], [12, 0, 0], [0, 6, 0.]]),
                                  np.tile([0, 0, 1.0], (3, 1)), np.tile([0, -1, 0.0], (3, 1)))
        np.testing.assert_allclose(runs, [12, 12, 1])

    def test_kinked_corner_edge_keeps_corners_on_their_faces(self):
        # The Glacier AGT's base (td-1b5463): a square frustum whose sides taper a little more above a soft bend (about
        # 4 degrees), so each vertical corner edge kinks there. Its lower and upper parts are separate runs of different
        # lengths (bevel widths 0.39 and 0.25), and their inward directions on the side faces differ by 3 degrees: solved
        # as two separate edge offsets, the corner at the bend slid a metre along the corner (up past the bend, out of
        # the upper faces), which skewed the whole face (shading changed across it) and the silhouette.
        rings = [(0.0, 5.0), (6.4, 3.85), (10.1, 3.45)]
        quad = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
        ring = [[(sx * h, sy * h, z) for sx, sy in quad] for z, h in rings]
        tri_list = []
        for lo, hi in zip(ring[:-1], ring[1:]):
            for k in range(4):
                a, b, c, d = lo[k], lo[(k + 1) % 4], hi[(k + 1) % 4], hi[k]
                tri_list += [(a, b, c), (a, c, d)]
        bot, top = ring[0], ring[-1]
        tri_list += [(bot[0], bot[2], bot[1]), (bot[0], bot[3], bot[2]), (top[0], top[1], top[2]), (top[0], top[2], top[3])]
        pos = np.array([p for t in tri_list for p in t], float)
        tris = np.arange(len(pos)).reshape(-1, 3)
        fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
        fn /= np.linalg.norm(fn, axis=1, keepdims=True)
        nrm = np.repeat(fn, 3, 0)
        res = self.hm.bevel(pos, nrm, tris, 0.25, max_width=0.6, part=None)
        self.assertIsNotNone(res)
        p = res["pos"]
        shift = p - pos[res["src"]]
        # No corner moves further than the widest bevel can take it (two edges at a right angle: sqrt(2) * width).
        self.assertLess(np.linalg.norm(shift, axis=1).max(), 0.6 * 1.5)
        # The corners at the bend move in across the corner edge, not along it: they stay at the bend's height.
        at_bend = np.isclose(pos[res["src"], 2], 6.4)
        self.assertTrue(at_bend.any())
        self.assertLess(np.abs(shift[at_bend, 2]).max(), 0.1)

    def test_concave_edge_stays_sharp_and_closed(self):
        # Inner corners (floor against wall, baseboards) keep their sharp joint: a fillet there drags the floor's texture
        # up the wall (td-da644b interior captures). The convex edges around them are still bevelled.
        pos, nrm, tris = l_block()
        m, info = self.bevelled(pos, nrm, tris, width=0.1)
        self.assertIsNone(info["skipped"])
        self.assertTrue((welded_edge_counts(self.hm, m) == 2).all())
        p = m["pos"]
        self.assertTrue(((p > -1e-5) & (p < 2 + 1e-5)).all())
        inner = (p[:, 0] > 1 + 1e-4) & (p[:, 1] > 1 + 1e-4)
        self.assertFalse(inner.any())                                   # nothing added in the inner corner
        # The inner vertical edge (x = y = 1) is still there over the whole height, apart from the bevelled ends.
        on_edge = np.isclose(p[:, 0], 1, atol=1e-6) & np.isclose(p[:, 1], 1, atol=1e-6)
        self.assertTrue(on_edge.any())
        self.assertGreater(len(m["tris"]), len(tris))                   # the outer edges did get strips

    def test_sheared_concave_corner_stays_closed(self):
        # The L block sheared: the concave edge meets the bevelled convex edges at other angles than 90 degrees (a ramp
        # against a wall, the Hand of Nod). Corners slide along the concave edge, the holes where a strip ends beside a
        # corner that stays are filled: the surface stays closed.
        pos, nrm, tris = l_block()
        shear = np.array([[1, 0, 0.6], [0, 1, 0.3], [0, 0, 1.0]])
        pos = pos @ shear.T
        fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
        nrm = np.zeros_like(pos)
        nrm[tris.reshape(-1)] = np.repeat(fn / np.linalg.norm(fn, axis=1, keepdims=True), 3, 0)
        m, info = self.bevelled(pos, nrm, tris, width=0.1)
        self.assertIsNone(info["skipped"])
        self.assertGreater(len(m["tris"]), len(tris))
        self.assertEqual(uncovered_open_edges(self.hm, m), 0)

    def test_hole_fills_keep_one_mapping(self):
        # The sheared L block with every quad on its own tiled mapping, several tiles apart (the faces of a campaign wall
        # mapped one by one: M03 3_VILLAGE006). A triangle that fills a hole beside a corner that stays joins corners of
        # different faces; with each corner's own UVs it stretched several tiles of the picture over a few centimetres.
        pos, nrm, tris = l_block()
        shear = np.array([[1, 0, 0.6], [0, 1, 0.3], [0, 0, 1.0]])
        pos = pos @ shear.T
        fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
        fn /= np.linalg.norm(fn, axis=1, keepdims=True)
        nrm = np.zeros_like(pos)
        nrm[tris.reshape(-1)] = np.repeat(fn, 3, 0)
        uv = np.zeros((len(pos), 2))
        for q in range(len(pos) // 4):
            k = slice(4 * q, 4 * q + 4)
            n = fn[2 * q]
            ax = np.cross(n, [0, 0, 1.0]) if abs(n[2]) < 0.9 else np.array([1.0, 0, 0])
            ax /= np.linalg.norm(ax)
            ay = np.cross(n, ax)
            uv[k] = np.stack([pos[k] @ ax, pos[k] @ ay], 1) + 3.0 * q
        m, info = self.bevelled(pos, nrm, tris, width=0.1, uv=uv)
        self.assertIsNone(info["skipped"])
        self.assertGreater(len(m["tris"]), len(tris))
        # Every triangle maps a metre to about one tile, as its face does (strips: the arc is a little longer).
        p, u, t = m["pos"].astype(np.float64), m["uv"][0].astype(np.float64), m["tris"]
        e1, e2 = p[t[:, 1]] - p[t[:, 0]], p[t[:, 2]] - p[t[:, 0]]
        d1, d2 = u[t[:, 1]] - u[t[:, 0]], u[t[:, 2]] - u[t[:, 0]]
        area = np.linalg.norm(np.cross(e1, e2), axis=1)
        uv_area = np.abs(d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0])
        ok = area > 1e-6
        ratio = uv_area[ok] / area[ok]
        span = np.maximum(np.linalg.norm(d1, axis=1), np.linalg.norm(d2, axis=1))[ok] / \
            np.maximum(np.linalg.norm(e1, axis=1), np.linalg.norm(e2, axis=1))[ok]
        self.assertLess(span.max(), 2.0, f"a triangle stretches {span.max():.1f} tiles per metre")
        self.assertLess(ratio.max(), 2.0)

    def in_place_error(self, pos, tris, uv, m):
        """Largest UV difference (tiles) of a bevelled mesh m from the input mapping: per output triangle that lies in an
        input face's plane, its corners against the plane mapping of the input triangle under its centre."""
        p, u, t = m["pos"].astype(np.float64), m["uv"][0].astype(np.float64), m["tris"]
        q0, q1, q2 = pos[tris[:, 0]], pos[tris[:, 1]], pos[tris[:, 2]]
        fn = np.cross(q1 - q0, q2 - q0)
        fn /= np.linalg.norm(fn, axis=1, keepdims=True)
        worst = 0.0
        for k in range(len(t)):
            c = p[t[k]]
            cen = c.mean(0)
            for j in range(len(tris)):
                if np.abs((c - q0[j]) @ fn[j]).max() > 1e-5:
                    continue
                e1, e2, d = q1[j] - q0[j], q2[j] - q0[j], cen - q0[j]
                g = np.linalg.solve([[e1 @ e1, e1 @ e2], [e1 @ e2, e2 @ e2]], [d @ e1, d @ e2])
                if g.min() < -1e-6 or g.sum() > 1 + 1e-6:
                    continue
                uj = uv[tris[j]]
                for i in range(3):
                    d = c[i] - q0[j]
                    a, b = np.linalg.solve([[e1 @ e1, e1 @ e2], [e1 @ e2, e2 @ e2]], [d @ e1, d @ e2])
                    want = uj[0] + a * (uj[1] - uj[0]) + b * (uj[2] - uj[0])
                    worst = max(worst, float(np.abs(want - u[t[k][i]]).max()))
                break
        return worst

    def test_coplanar_mappings_keep_their_own_corners(self):
        # Every face of a box split into two triangles that agree at their shared corners but are mapped with different
        # gradients (M05 5_VILL_K016, CATH-INT012: one face's tiles stretched across its neighbour's). A moved corner
        # shared by both took the first triangle's mapping, and the other triangle's texture slid by tiles.
        pos, nrm, tris = cube(shared_normals=False)
        pos = pos * [1.0, 2.0, 3.0]                              # the moved corners leave the faces' diagonals
        uv = np.zeros((len(pos), 2))
        for q in range(6):
            uv[4 * q:4 * q + 4] = np.array([[0, 0], [1, 0], [1, 1], [0, 4.0]]) + 2.0 * q
        m, info = self.bevelled(pos, nrm, tris, width=0.1, uv=uv)
        self.assertIsNone(info["skipped"])
        err = self.in_place_error(pos, tris, uv, m)
        self.assertLess(err, 1e-3, f"a face's texture slides by {err:.3f} tiles")

    def test_sliver_mapping_not_extended(self):
        # A hole fill's corner whose parent is a sliver micrometres wide (M05 5_VILL_C011, a T-junction closer 2 m long):
        # the sliver's mapping across its width is rounding noise, and extended 16 cm to the corner it gave a UV 727
        # tiles away. The corner takes the sliver's UVs at its nearest point instead.
        pos = np.array([[0, 0, 0], [2, 0, 0], [1, 1e-5, 0]], float)
        uv = np.array([[0, 0], [2, 0], [1, 0.05]], float)      # the middle corner a twentieth of a tile off the line
        raw = mesh_bytes("B", pos, np.tile([0, 0, 1.0], (3, 1)), np.array([[0, 1, 2]]), uv=uv)
        m = self.hm.read_mesh(raw)
        newp = np.vstack([pos, [[1.5, 0.16, 0]]])
        tris = np.array([[0, 1, 3]])
        src = np.array([0, 1, 2, 1])
        uvt = np.array([-1, -1, -1, 0])
        tri0 = (np.zeros(4, np.int64), np.tile([0.25, 0.75, 0.0], (4, 1)))
        out = self.hm._bevel_write(m, newp, np.tile([0, 0, 1.0], (4, 1)), tris, src, uvt, np.repeat(src[:, None], 4, 1),
                                   np.array([0]), tri0, tri0, np.array([False, False, False, True]))
        u = read_mesh(self.hm, out)["uv"][0]
        self.assertLess(np.abs(u[3] - [1.5, 0.0]).max(), 0.1, f"the corner's UV is {u[3]}")

    def test_soft_and_open_meshes_unchanged(self):
        # A flat plate (open edges, nothing bent) and a 16-sided tube (22.5 degree facets) have nothing to bevel.
        plate = np.array([[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]], float)
        raw = mesh_bytes("B", plate, np.tile([0, 0, 1.0], (4, 1)), np.array([[0, 1, 2], [0, 2, 3]]))
        out, info = self.hm.bevel_w3d(raw, 0.1)
        self.assertEqual(out, raw)
        self.assertEqual(info["B"]["skipped"], "no hard edges")
        pos, nrm, tris = cylinder(16)
        raw = mesh_bytes("B", pos, nrm, tris)
        out, info = self.hm.bevel_w3d(raw, 0.1)
        self.assertEqual(out, raw)

    def test_open_rim_keeps_its_line(self):
        # A box without its top (x = 1): the walls' corners on the open rim slide along it, so the rim stays in its plane
        # and on the square's outline (no gap opens), and the vertical edges are bevelled down to the rim.
        pos, nrm, tris = cube(shared_normals=False)
        keep = [i for i in range(len(tris)) if not np.all(np.abs(pos[tris[i]][:, 0] - 1) < 1e-9)]
        m, info = self.bevelled(pos, nrm, tris[keep], width=0.1)
        self.assertIsNone(info["skipped"])
        p = m["pos"]
        counts = welded_edge_counts(self.hm, m)
        self.assertTrue(((counts == 1) | (counts == 2)).all())
        pid = self.hm._weld(p)
        t = pid[m["tris"]]
        e = np.sort(np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]), 1)
        u, c = np.unique(e, axis=0, return_counts=True)
        rp = np.zeros((pid.max() + 1, 3))
        rp[pid] = p
        rim_pts = rp[np.unique(u[c == 1])]
        self.assertTrue(np.allclose(rim_pts[:, 0], 1, atol=1e-5), "an open edge left the rim plane")
        on_outline = np.isclose(rim_pts[:, 1], 0, atol=1e-5) | np.isclose(rim_pts[:, 1], 1, atol=1e-5) | \
            np.isclose(rim_pts[:, 2], 0, atol=1e-5) | np.isclose(rim_pts[:, 2], 1, atol=1e-5)
        # The rim's corners are cut by the strips: only the strips' arc points leave the outline.
        self.assertGreaterEqual(on_outline.sum(), len(rim_pts) - 4)
        top_corner = np.linalg.norm(rim_pts[:, 1:] - [0, 0], axis=1).min()
        self.assertGreater(top_corner, 0.02)                    # the vertical edge's strip reaches the rim

    def test_open_rim_stays_in_its_plane_beside_sloped_faces(self):
        # A building's open bottom rim beside a sloped face (the Islands GDI refinery buttress, td-1b5463): the middle
        # of a strip there went out along the bisector of the two faces' normals, which leans out of the rim's plane
        # where a face is not square to it, and lifted the strip's foot off the ground (a light sliver under it).
        pos, nrm, tris = cube(shared_normals=False)
        keep = [i for i in range(len(tris)) if not np.all(np.abs(pos[tris[i]][:, 0] - 1) < 1e-9)]
        tris = tris[keep]
        pos = pos @ np.array([[1, 0, 0], [0.4, 1, 0], [0.2, 0, 1.0]]).T        # y += 0.4 x, z += 0.2 x: rim stays at x = 1
        fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
        nrm = np.zeros_like(pos)
        nrm[tris.reshape(-1)] = np.repeat(fn / np.linalg.norm(fn, axis=1, keepdims=True), 3, 0)
        m, info = self.bevelled(pos, nrm, tris, width=0.1)
        self.assertIsNone(info["skipped"])
        p = m["pos"]
        pid = self.hm._weld(p)
        t = pid[m["tris"]]
        e = np.sort(np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]), 1)
        u, c = np.unique(e, axis=0, return_counts=True)
        rp = np.zeros((pid.max() + 1, 3))
        rp[pid] = p
        rim_pts = rp[np.unique(u[c == 1])]
        np.testing.assert_allclose(rim_pts[:, 0], 1, atol=1e-5, err_msg="an open edge left the rim plane")

    def test_bottom_rim_keeps_the_footprint(self):
        # A building's open bottom on the ground (the Islands GDI refinery buttress, td-1b5463): a strip running down to
        # the rim at full width cut the footprint's corner away and showed the bare ground under it (a light wedge at the
        # foot). At a bottom rim the bevel tapers to nothing: every footprint corner stays, the walls stand on the
        # original outline, and the vertical edges are still bevelled higher up.
        pos, nrm, tris = cube(shared_normals=False)
        keep = [i for i in range(len(tris)) if not np.all(np.abs(pos[tris[i]][:, 2]) < 1e-9)]
        m, info = self.bevelled(pos, nrm, tris[keep], width=0.1)
        self.assertIsNone(info["skipped"])
        p = m["pos"]
        foot = p[np.abs(p[:, 2]) < 1e-6]
        for c in ([0, 0], [1, 0], [1, 1], [0, 1]):
            self.assertLess(np.linalg.norm(foot[:, :2] - c, axis=1).min(), 1e-6, f"footprint corner {c} cut away")
        on_outline = np.isclose(foot[:, 0], 0, atol=1e-6) | np.isclose(foot[:, 0], 1, atol=1e-6) | \
            np.isclose(foot[:, 1], 0, atol=1e-6) | np.isclose(foot[:, 1], 1, atol=1e-6)
        self.assertTrue(on_outline.all(), "a vertex at the foot left the outline")
        top = p[np.abs(p[:, 2] - 1) < 1e-6]
        self.assertGreater(np.linalg.norm(top[:, :2] - [0, 0], axis=1).min(), 0.02)    # the top corners are still cut

    def test_collision_flags_kept_hidden_and_blended_skipped(self):
        pos, nrm, tris = cube(shared_normals=False)
        out, info = self.hm.bevel_w3d(mesh_bytes("B", pos, nrm, tris, attr=0x30), 0.1)
        self.assertIsNone(info["B"]["skipped"])
        self.assertEqual(read_mesh(self.hm, out)["attr"], 0x30)
        raw = mesh_bytes("B", pos, nrm, tris, attr=0x1000 | 0x10)
        out, info = self.hm.bevel_w3d(raw, 0.1)
        self.assertEqual(out, raw)
        self.assertEqual(info["B"]["skipped"], "hidden")
        raw = mesh_bytes("B", pos, nrm, tris, shader=ALPHA_BLEND)
        out, info = self.hm.bevel_w3d(raw, 0.1)
        self.assertEqual(out, raw)
        self.assertEqual(info["B"]["skipped"], "blended")

    def test_vertex_colours_and_triangle_values_follow(self):
        pos, nrm, tris = cube(shared_normals=False)
        dcg = np.zeros((len(pos), 4), np.uint8)
        dcg[:, 0] = np.arange(len(pos)) // 4 * 40      # one colour per face
        dcg[:, 3] = 255
        out, _ = self.hm.bevel_w3d(mesh_bytes("B", pos, nrm, tris, dcg=dcg, per_tri_tex=True), 0.1)
        m = read_mesh(self.hm, out)
        self.assertEqual(len(m["dcg"][0]), len(m["pos"]))
        self.assertEqual(len(m["tex_ids"][0]), len(m["tris"]))
        # The original triangles keep their own colours and texture ids; strip middles blend two faces.
        np.testing.assert_array_equal(m["tex_ids"][0][:12], np.arange(12) % 2)
        red = set(m["dcg"][0][:, 0].tolist())
        self.assertTrue(set(range(0, 240, 40)) <= red)
        self.assertTrue(any(r % 40 for r in red), "no blended colour on the strips")

    def test_make_bevels_building_files_only(self):
        pos, nrm, tris = cube(shared_normals=False)
        pos = pos * 4.0 - 1.5                                   # 4 m box around 0.5: no level's width is clamped
        box = mesh_bytes("WALL", pos, nrm, tris, attr=0x20, container="MGBAR_AG_2")
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={"mgbar_ag_2.w3d": box, "mgsilo.w3d": box, "v_box.w3d": box})
            out_dir = Path(tmp) / "out"
            rep = self.hm.make(str(game), str(out_dir), 1)
            index = json.loads((out_dir / "meshes.json").read_text())
            self.assertIn("mgbar_ag_2.w3d", index["files"])
            self.assertNotIn("mgsilo.w3d", index["files"])     # not a structure name (hdmesh_index.h)
            m = read_mesh(self.hm, (out_dir / "mgbar_ag_2.w3d").read_bytes())
            self.assertEqual(m["attr"], 0x20)                  # collision flags kept, no hidden copy
            self.assertGreater(len(m["tris"]), 12)
            self.assertEqual(rep["files"]["mgbar_ag_2.w3d"]["changed"], 1)
            # Level 2 bevels wider.
            self.hm.make(str(game), str(out_dir), 2)
            m2 = read_mesh(self.hm, (out_dir / "mgbar_ag_2.w3d").read_bytes())
            # On the walls the strip starts the width in from each edge; the arc points lie nearer the centre at level 2.
            for mm, level in ((m, 1), (m2, 2)):
                self.assertTrue(np.isclose(np.abs(mm["pos"] - 0.5), 2.0 - self.hm.BEVEL_WIDTH[level], atol=1e-4).any())
            near = lambda mm: np.abs(mm["pos"] - 0.5).max(1).min()
            self.assertLess(near(m2), near(m))

    def test_make_bevels_building_shells_in_map_terrain(self):
        # The shells are meshes of the map's terrain file: only those are bevelled, the rest of the terrain stays.
        pos, nrm, tris = cube(shared_normals=False)
        shell = mesh_bytes("MGBAR_WALL", pos, nrm, tris, attr=0x20, container="MP_X")
        rock = mesh_bytes("ROCK01", pos, nrm, tris, attr=0x20, container="MP_X")
        mount = mesh_bytes("MNT_V01", pos, nrm, tris, attr=0x20, container="MP_X")
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={}, maps={"C&C_X.mix": {"mp_x.w3d": shell + rock + mount,
                                                                 "mp_plain.w3d": rock}})
            out_dir = Path(tmp) / "out"
            rep = self.hm.make(str(game), str(out_dir), 1)
            index = json.loads((out_dir / "meshes.json").read_text())
            self.assertEqual(index["files"], ["mp_x.w3d"])
            self.assertEqual(index["buildings"], ["mp_x.w3d"])
            # An overlay: only the bevelled meshes are written, the game takes the rest from the original file
            # (hdmesh.h), so a 2 MB terrain file costs a few hundred kB instead of a whole copy.
            self.assertEqual(index["overlays"], ["mp_x.w3d"])
            self.assertEqual(rep["files"]["mp_x.w3d"]["changed"], 1)
            out = (out_dir / "mp_x.w3d").read_bytes()
            self.assertEqual([t for t, o, s in self.hm.chunks(out)], [0])
            meshes = [self.hm.read_mesh(out[o:o + 8 + s]) for t, o, s in self.hm.chunks(out) if t == 0]
            self.assertEqual([m["name"] for m in meshes], ["MGBAR_WALL"])
            self.assertGreater(len(meshes[0]["tris"]), 12)
            self.assertEqual(rep["files"]["mp_x.w3d"]["bytes"], len(out))

    def test_overlay_keeps_only_changed_meshes(self):
        pos, nrm, tris = cube(shared_normals=False)
        shell = mesh_bytes("MGBAR_WALL", pos, nrm, tris, attr=0x20, container="MP_X")
        rock = mesh_bytes("ROCK01", pos, nrm, tris, attr=0x20, container="MP_X")
        raw = rock + shell + b"\x01\x01\x00\x00\x04\x00\x00\x00abcd"      # a hierarchy-like chunk after them
        out, _ = self.hm.bevel_w3d(raw, 0.1, only=self.hm.BUILDING_MESH_RE)
        ov = self.hm.overlay(raw, out)
        self.assertEqual([self.hm.read_mesh(ov[o:o + 8 + s])["name"] for t, o, s in self.hm.chunks(ov)], ["MGBAR_WALL"])
        self.assertEqual(self.hm.overlay(raw, raw), b"")

    def test_shell_split_into_meshes_bevelled_across_their_seams(self):
        # A shell split by material, one mesh per face: the hard edges are the seams between meshes. Bevelled together,
        # the meshes still close up, and each new triangle uses only its own mesh's vertices.
        pos, nrm, tris = cube(shared_normals=False)
        dcg = np.full((len(pos), 4), 255, np.uint8)
        raw = b''.join(mesh_bytes(f"MGBAR^{f:03d}", pos[4 * f:4 * f + 4], nrm[4 * f:4 * f + 4],
                                  tris[2 * f:2 * f + 2] - 4 * f, attr=0x20, container="MP_X", dcg=dcg[:4])
                       for f in range(6))
        raw += mesh_bytes("ROCK", pos, nrm, tris, container="MP_X")
        out, info = self.hm.bevel_w3d(raw, 0.1, only=self.hm.BUILDING_MESH_RE)
        self.assertEqual(sorted(info), [f"MGBAR^{f:03d}" for f in range(6)])
        meshes = [self.hm.read_mesh(out[o:o + 8 + s]) for t, o, s in self.hm.chunks(out) if t == 0]
        allp = np.vstack([m["pos"] for m in meshes[:6]])
        offs = np.cumsum([0] + [len(m["pos"]) for m in meshes[:6]])
        allt = np.vstack([m["tris"] + offs[k] for k, m in enumerate(meshes[:6])])
        self.assertTrue((welded_edge_counts(self.hm, {"pos": allp, "tris": allt}) == 2).all())
        self.assertTrue(((allp > -1e-5) & (allp < 1 + 1e-5)).all())
        for m in meshes[:6]:
            self.assertEqual(len(m["dcg"][0]), len(m["pos"]))
            self.assertEqual(m["header_verts"], len(m["pos"]))
            self.assertGreater(len(m["tris"]), 2)
        self.assertEqual(len(meshes[6]["tris"]), 12)       # not a building mesh: untouched

    def test_make_bevels_the_repaired_weapons_factory(self):
        # The game loads the bevelled mgwep_ag_2.w3d instead of the monitor repair make_hd.py puts into Data/, so the
        # repair goes into the bevelled file too.
        pos, nrm, tris = cube(shared_normals=False)
        box = mesh_bytes("WALL", pos, nrm, tris, container="MGWEP_AG_2")
        seen = []
        orig = self.hm._repaired

        def fake(name, raw):
            seen.append(name)
            return raw
        self.hm._repaired = fake
        try:
            with tempfile.TemporaryDirectory() as tmp:
                game = fake_game(tmp, always={"mgwep_ag_2.w3d": box, "mgbar_ag_2.w3d": box})
                self.hm.make(str(game), str(Path(tmp) / "out"), 1)
        finally:
            self.hm._repaired = orig
        self.assertEqual(sorted(seen), ["mgbar_ag_2.w3d", "mgwep_ag_2.w3d"])
        self.assertEqual(self.hm._repaired("mgbar_ag_2.w3d", b"x"), b"x")

    def test_is_building_matches_the_game(self):
        for name, want in (("mgbar_ag_2.w3d", True), ("MNHND_INT_N.W3D", True), ("mnobl_ag_2.w3d", True),
                           ("mg.w3d", False), ("mx_thing.w3d", False), ("mgsilo.w3d", False), ("c_gdi.w3d", False)):
            self.assertEqual(self.hm.is_building(name), want, name)


def campaign_house(scale=4.0, turn_deg=0.0, at=(0.0, 0.0, 0.0), container="L99"):
    """A campaign building as the level files hold it: walls and roof are separate meshes with mission names (no
    M[GN]xxx), four walls in one mesh, the roof (top face) in another; turned about z by turn_deg."""
    pos, nrm, tris = cube(shared_normals=False)
    r = rot(quat((0, 0, 1), turn_deg))
    pos = (pos * scale) @ r.T + np.asarray(at)
    nrm = nrm @ r.T
    walls = mesh_bytes("CH-E_WALL1", pos[:16], nrm[:16], tris[:8], attr=0x20, container=container)
    roof = mesh_bytes("CH-E_ROOF1", pos[20:24], nrm[20:24], tris[10:12] - 20, attr=0x20, container=container)
    return walls, roof


def rock(scale=5.0, at=(0.0, 0.0, 0.0), seed=3):
    """An irregular boulder: an octahedron with jittered corners (sharp edges at odd angles, no vertical walls)."""
    pos, _, tris = octahedron()
    pos = pos * scale + np.random.default_rng(seed).uniform(-0.8, 0.8, pos.shape) + np.asarray(at)
    fn = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]])
    nrm = np.zeros_like(pos)
    np.add.at(nrm, tris.ravel(), np.repeat(fn, 3, axis=0))
    return pos, nrm / np.linalg.norm(nrm, axis=1, keepdims=True), tris


def ground(size=60.0, z=0.0):
    pos = np.array([[-size, -size, z], [size, -size, z], [size, size, z], [-size, size, z]], float)
    return pos, np.tile([0.0, 0.0, 1.0], (4, 1)), np.array([[0, 1, 2], [0, 2, 3]])


@unittest.skipIf(np is None, "numpy not installed")
class CampaignBuildingTests(unittest.TestCase):
    """SmoothBuildings on campaign maps: building meshes picked by shape, not by an M[GN]xxx name."""

    @classmethod
    def setUpClass(cls):
        cls.hm = load()

    def tris_of(self, raw):
        return {m["name"]: len(m["tris"]) for m in
                (self.hm.read_mesh(raw[o:o + 8 + s]) for t, o, s in self.hm.chunks(raw) if t == 0)}

    def test_wall_meshes_picked_rocks_and_ground_not(self):
        walls, roof = campaign_house()
        rp, rn, rt = rock(at=(30.0, 0.0, 3.0))
        gp, gn, gt = ground(z=-0.5)
        raw = (walls + roof + mesh_bytes("AR1-ROCKS02", rp, rn, rt, attr=0x20, container="L99")
               + mesh_bytes("AR1-2P-TER01", gp, gn, gt, attr=0x20, container="L99"))
        out, info = self.hm.bevel_w3d(raw, 0.25, pick=self.hm.campaign_buildings, max_width=0.6)
        self.assertEqual(sorted(info), ["CH-E_ROOF1", "CH-E_WALL1"])
        n = self.tris_of(out)
        self.assertGreater(n["CH-E_WALL1"], 8)
        self.assertGreater(n["CH-E_ROOF1"], 2)            # the roof joins the walls it touches: its rim is rounded too
        self.assertEqual(n["AR1-ROCKS02"], len(rt))
        self.assertEqual(n["AR1-2P-TER01"], 2)
        self.assertTrue(out.endswith(mesh_bytes("AR1-ROCKS02", rp, rn, rt, attr=0x20, container="L99")
                                     + mesh_bytes("AR1-2P-TER01", gp, gn, gt, attr=0x20, container="L99")))

    def test_turned_buildings_are_picked(self):
        walls, roof = campaign_house(turn_deg=27.0)
        out, info = self.hm.bevel_w3d(walls + roof, 0.25, pick=self.hm.campaign_buildings, max_width=0.6)
        self.assertEqual(sorted(info), ["CH-E_ROOF1", "CH-E_WALL1"])
        self.assertGreater(self.tris_of(out)["CH-E_WALL1"], 8)

    def test_round_and_faceted_walls_are_not_picked(self):
        # A vertical prism of irregular facets (a carved stone, a cliff) has vertical faces but no box corners.
        k = 7
        ang = np.cumsum(np.random.default_rng(5).uniform(0.6, 1.2, k))
        ang = ang / ang[-1] * 2 * np.pi
        ring = np.stack([4 * np.cos(ang), 4 * np.sin(ang)], 1)
        pos, nrm, tris = [], [], []
        for i in range(k):
            a, b = ring[i], ring[(i + 1) % k]
            n = np.array([b[1] - a[1], a[0] - b[0], 0.0])
            q = len(pos)
            pos += [(*a, 0), (*b, 0), (*b, 6), (*a, 6)]
            nrm += [n / np.linalg.norm(n)] * 4
            tris += [(q, q + 1, q + 2), (q, q + 2, q + 3)]
        raw = mesh_bytes("AR1-LITHOS01", np.array(pos, float), np.array(nrm), np.array(tris), container="L99")
        out, info = self.hm.bevel_w3d(raw, 0.25, pick=self.hm.campaign_buildings, max_width=0.6)
        self.assertEqual(info, {})
        self.assertEqual(out, raw)

    def test_named_structure_comes_whole(self):
        # The tutorial's MGBAR^xxx shell: walls pass the shape test, a sloped faceted part does not, but belongs to it.
        walls, _ = campaign_house(container="TUT")
        walls = walls.replace(b"CH-E_WALL1", b"MGBAR^000\0")
        rp, rn, rt = rock(at=(30.0, 0.0, 3.0))
        part = mesh_bytes("MGBAR^003", rp, rn, rt, attr=0x20, container="TUT")
        top = mesh_bytes("MNTTOP1+", rp + 100, rn, rt, attr=0x20, container="TUT")
        out, info = self.hm.bevel_w3d(walls + part + top, 0.25, pick=self.hm.campaign_buildings, max_width=0.6)
        self.assertEqual(sorted(info), ["MGBAR^000", "MGBAR^003"])
        self.assertGreater(self.tris_of(out)["MGBAR^003"], len(rt))

    def test_buildings_far_apart_are_bevelled_apart(self):
        a, ar = campaign_house()
        b, br = campaign_house(at=(50.0, 0.0, 0.0))
        b = b.replace(b"CH-E_WALL1", b"CH-E_WALL2")
        out, info = self.hm.bevel_w3d(a + ar + b, 0.25, pick=self.hm.campaign_buildings, max_width=0.6)
        self.assertEqual(sorted(info), ["CH-E_ROOF1", "CH-E_WALL1", "CH-E_WALL2"])
        self.assertGreater(self.tris_of(out)["CH-E_WALL2"], 8)

    def test_make_bevels_campaign_level_files(self):
        walls, roof = campaign_house()
        rp, rn, rt = rock(at=(30.0, 0.0, 3.0))
        stones = mesh_bytes("AR1-ROCKS02", rp, rn, rt, attr=0x20, container="L98")
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={}, maps={
                "M99.mix": {"l99.w3d": walls + roof + stones, "rocks.w3d": stones, "cabin001.w3d": walls},
                "M98.mix": {"cabin001.w3d": walls + roof},      # the same name, other content: the game can't tell
                "M00_Tutorial.mix": {"mgbar_ag_3.w3d": walls + roof}})
            out_dir = Path(tmp) / "out"
            rep = self.hm.make(str(game), str(out_dir), 1)
            index = json.loads((out_dir / "meshes.json").read_text())
            self.assertEqual(index["files"], ["l99.w3d", "mgbar_ag_3.w3d"])
            self.assertEqual(index["buildings"], ["l99.w3d"])  # mg*_ files are buildings by name already
            self.assertEqual(index["overlays"], ["l99.w3d"])   # structure files are small: whole copies
            self.assertEqual(sorted(self.tris_of((out_dir / "l99.w3d").read_bytes())), ["CH-E_ROOF1", "CH-E_WALL1"])
            self.assertEqual(rep["files"]["l99.w3d"]["changed"], 2)
            self.assertEqual(rep["files"]["cabin001.w3d"]["reason"], "name in several archives")
            self.assertGreater(self.tris_of((out_dir / "mgbar_ag_3.w3d").read_bytes())["CH-E_WALL1"], 8)

    def test_campaign_level_ignores_structure_like_names(self):
        # M02's mountain top is called MNTTOP1+: in a campaign level the shape decides, not the M[GN]xxx name.
        walls, roof = campaign_house()
        rp, rn, rt = rock(at=(30.0, 0.0, 3.0))
        mount = mesh_bytes("MNTTOP1+", rp, rn, rt, attr=0x20, container="L02A")
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={}, maps={"M02.mix": {"l02a.w3d": walls + roof + mount}})
            out_dir = Path(tmp) / "out"
            rep = self.hm.make(str(game), str(out_dir), 1)
            self.assertEqual(rep["files"]["l02a.w3d"]["changed"], 2)
            self.assertNotIn("MNTTOP1+", self.tris_of((out_dir / "l02a.w3d").read_bytes()))   # unchanged: not in the overlay

    def test_campaign_files_bevel_only_steep_edges(self):
        # Campaign walls have ridged tops (about 60 degrees) whose pictures smeared into streaks on a strip: campaign
        # files use CAMPAIGN_BEVEL_DEG, the base structures and multiplayer shells keep BEVEL_DEG.
        walls, roof = campaign_house()
        seen = {}
        orig = self.hm.bevel_w3d

        def spy(raw, width, min_deg=self.hm.BEVEL_DEG, **kw):
            seen[len(seen)] = (min_deg, kw.get("pick") is not None)
            return orig(raw, width, min_deg, **kw)
        self.hm.bevel_w3d = spy
        try:
            with tempfile.TemporaryDirectory() as tmp:
                game = fake_game(tmp, always={"mgbar_ag_2.w3d": walls}, maps={"M99.mix": {"l99.w3d": walls + roof}})
                self.hm.make(str(game), str(Path(tmp) / "out"), 1)
        finally:
            self.hm.bevel_w3d = orig
        self.assertEqual(sorted(seen.values()), sorted([(self.hm.BEVEL_DEG, False),
                                                        (self.hm.CAMPAIGN_BEVEL_DEG, True)]))
        self.assertGreater(self.hm.CAMPAIGN_BEVEL_DEG, 65)       # the ridged wall tops of M03 stay sharp
        self.assertLess(self.hm.CAMPAIGN_BEVEL_DEG, 90)          # box corners still round

    def test_multiplayer_terrain_keeps_the_name_rule(self):
        # mp_*.w3d with MGxxx/MNxxx shells: only those are bevelled (reviewed in td-da644b), not other box meshes.
        walls, roof = campaign_house()
        pos, nrm, tris = cube(shared_normals=False)
        shell = mesh_bytes("MGBAR_WALL", pos * 4 + 20, nrm, tris, attr=0x20, container="MP_X")
        with tempfile.TemporaryDirectory() as tmp:
            game = fake_game(tmp, always={}, maps={"C&C_X.mix": {"mp_x.w3d": shell + walls + roof}})
            rep = self.hm.make(str(game), str(Path(tmp) / "out"), 1)
            self.assertEqual(rep["files"]["mp_x.w3d"]["changed"], 1)


if __name__ == "__main__":
    unittest.main()
