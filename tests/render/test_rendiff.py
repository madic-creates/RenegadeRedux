#!/usr/bin/env python3
"""Unit tests for tests/render/rendiff.py. Run: python -I tests/render/test_rendiff.py"""
import importlib.util
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("rendiff", HERE / "rendiff.py")
rendiff = importlib.util.module_from_spec(spec)
spec.loader.exec_module(rendiff)


def write_tga(path: Path, width: int, height: int, rgb: bytes):
    header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, width, height, 24, 0x20)
    bgr = bytearray()
    for i in range(0, len(rgb), 3):
        bgr += bytes((rgb[i + 2], rgb[i + 1], rgb[i]))
    path.write_bytes(header + bytes(bgr))


class RendiffTests(unittest.TestCase):
    def test_compare_reports_max_channel_diff(self):
        base = bytes([10, 10, 10, 20, 20, 20])
        cand = bytes([10, 10, 13, 20, 40, 20])
        mean, changed_pct, psnr, max_diff, _ = rendiff.compare(base, cand, 2, 1, 8)
        self.assertEqual(max_diff, 20)
        self.assertAlmostEqual(changed_pct, 50.0)
        self.assertAlmostEqual(mean, 23 / 6)

    def test_json_output(self):
        with tempfile.TemporaryDirectory() as d:
            a, b, out = Path(d) / "a", Path(d) / "b", Path(d) / "out"
            a.mkdir()
            b.mkdir()
            write_tga(a / "v1.tga", 2, 1, bytes([0, 0, 0, 100, 100, 100]))
            write_tga(b / "v1.tga", 2, 1, bytes([0, 0, 0, 100, 105, 100]))
            write_tga(a / "v2.tga", 1, 1, bytes([1, 2, 3]))
            report = Path(d) / "r.json"
            proc = subprocess.run([sys.executable, "-I", str(HERE / "rendiff.py"), str(a), str(b), "--out", str(out),
                                   "--json", str(report)], capture_output=True, text=True)
            self.assertEqual(proc.returncode, 1, proc.stderr)  # v2 missing
            data = json.loads(report.read_text())
            self.assertFalse(data["pass"])
            v1, v2 = data["views"]
            self.assertEqual(v1["view"], "v1")
            self.assertEqual(v1["max_diff"], 5)
            self.assertEqual(v1["changed_pct"], 0.0)
            self.assertEqual(v1["result"], "pass")
            self.assertEqual(v2["result"], "MISSING")
            self.assertIsNone(v2["mean"])


if __name__ == "__main__":
    unittest.main()
