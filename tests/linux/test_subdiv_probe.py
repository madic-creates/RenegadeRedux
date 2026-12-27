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


def mesh_bytes(name, pos, nrm, tris, uv=None, attr=0, dcg=None, per_tri_tex=False):
    """A W3D mesh chunk as the exporter writes it: header, vertices, normals, triangles, shade indices,
    material info, one vertex material, one shader, one texture, one pass with one texture stage."""
    pos = np.asarray(pos, np.float32)
    nrm = np.asarray(nrm, np.float32)
    tris = np.asarray(tris, np.uint32)
    hdr = bytearray(116)
    struct.pack_into('<II', hdr, 0, 0x40002, attr)
    hdr[8:24] = name.encode().ljust(16, b'\0')
    hdr[24:40] = b'BOX'.ljust(16, b'\0')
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
    body = (chunk(0x1F, bytes(hdr)) + chunk(0x02, pos.tobytes()) + chunk(0x03, nrm.tobytes())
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

    def hlod(self, names, bones):
        sub = b''.join(chunk(0x704, struct.pack('<I', b) + n.encode().ljust(32, b'\0')) for n, b in zip(names, bones))
        arr = chunk(0x703, struct.pack('<If', len(names), 0.0)) + sub
        hdr = struct.pack('<II', 0x10000, 1) + b'BOX'.ljust(16, b'\0') + b'BOX'.ljust(16, b'\0')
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

    def test_skinned_and_capped_meshes_skipped(self):
        pos, nrm, tris = octahedron()
        raw = mesh_bytes("SKIN", pos, nrm, tris, attr=0x20000)
        out, info = self.run_file(raw, levels=1, crease_deg=35)
        self.assertEqual(out, raw)
        self.assertIn("skin", info["SKIN"]["skipped"])
        raw = mesh_bytes("BIG", pos, nrm, tris)
        out, info = self.run_file(raw, levels=2, crease_deg=35, max_tris=100)
        self.assertEqual(out, raw)
        self.assertIn("cap", info["BIG"]["skipped"])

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
