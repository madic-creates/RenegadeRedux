#!/usr/bin/env python3
"""Unit tests for tools/geometry/subdiv_probe.py (offline subdivision probe, phase 3 of the visual upgrade).

Synthetic meshes are built here; no game data is used. Run: python -I tests/linux/test_subdiv_probe.py
"""
import importlib.util
import json
import struct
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
    spec = importlib.util.spec_from_file_location("subdiv_probe", ROOT / "tools" / "geometry" / "subdiv_probe.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules["subdiv_probe"] = mod
    spec.loader.exec_module(mod)
    return mod


def chunk(typ, body, sub=False):
    return struct.pack('<II', typ, len(body) | (0x80000000 if sub else 0)) + body


def mesh_bytes(name, pos, nrm, tris, uv=None, attr=0, dcg=None, per_tri_tex=False, bones=None, container='BOX'):
    """A W3D mesh chunk as the exporter writes it: header, vertices, normals, triangles, shade indices,
    material info, one vertex material, one shader, one texture, one pass with one texture stage."""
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
    mpass = chunk(0x39, struct.pack('<I', 0)) + chunk(0x3A, struct.pack('<I', 0))
    if dcg is not None:
        mpass += chunk(0x3B, np.asarray(dcg, np.uint8).tobytes())
    mpass += chunk(0x48, stage, True)
    infl = b''
    if bones is not None:      # W3dVertInfStruct: uint16 bone, 6 bytes pad
        infl = chunk(0x0E, b''.join(struct.pack('<H6x', b) for b in bones))
    body = (chunk(0x1F, bytes(hdr)) + chunk(0x02, pos.tobytes()) + chunk(0x03, nrm.tobytes()) + infl
            + chunk(0x20, tri.tobytes()) + chunk(0x22, np.arange(len(pos), dtype='<u4').tobytes())
            + chunk(0x28, struct.pack('<IIII', 1, 1, 1, 2 if per_tri_tex else 1))
            + chunk(0x2A, vm, True) + chunk(0x29, bytes(16))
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


if __name__ == "__main__":
    unittest.main()
