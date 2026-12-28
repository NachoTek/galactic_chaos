"""Synthetic seam-checker calibration tests.

These cover the bounded RGB quantization tolerance around a near tie between
the true edge sliver and a slightly brighter off-edge pixel, while keeping
clearly displaced and absent edge slivers failing.
"""
from __future__ import annotations

import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "runtime" / "check-real-seam.py"


def write_png(path: Path, width: int, height: int, pixels: bytearray) -> None:
    def chunk(kind: bytes, data: bytes) -> bytes:
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))

    rows = bytearray()
    stride = width * 3
    for y in range(height):
        rows.append(0)
        rows.extend(pixels[y * stride:(y + 1) * stride])
    data = (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(rows)))
            + chunk(b"IEND", b""))
    path.write_bytes(data)


def blank(width: int, height: int, rgb=(10, 10, 10)) -> bytearray:
    return bytearray(bytes(rgb) * (width * height))


def fill_disk(pixels: bytearray, width: int, height: int,
              cx: float, cy: float, radius: float, rgb) -> None:
    for y in range(max(0, int(cy - radius)), min(height, int(cy + radius) + 1)):
        for x in range(max(0, int(cx - radius)), min(width, int(cx + radius) + 1)):
            if (x - cx) ** 2 + (y - cy) ** 2 <= radius * radius:
                base = 3 * (y * width + x)
                pixels[base:base + 3] = bytes(rgb)


def set_pixel(pixels: bytearray, width: int, x: int, y: int, rgb) -> None:
    base = 3 * (y * width + x)
    pixels[base:base + 3] = bytes(rgb)


def run_checker(left: Path, right: Path, *, world_y: float = 32.0):
    return subprocess.run(
        [
            sys.executable, str(CHECKER), str(left), str(right),
            "--seam-x", "64", "--world-x", "64", "--world-y", str(world_y),
            "--left-origin-x", "0", "--object-id", "sentinel",
        ],
        capture_output=True, text=True, check=False,
    )


class RealSeamCheckerTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.width = 64
        self.height = 64
        left = blank(self.width, self.height)
        fill_disk(left, self.width, self.height, 64, 32, 4, (240, 240, 240))
        self.left = self.base / "left.png"
        write_png(self.left, self.width, self.height, left)

    def test_near_tie_quantization_passes_edge_attribution(self) -> None:
        right = blank(self.width, self.height)
        fill_disk(right, self.width, self.height, 0, 32, 4, (240, 240, 240))
        # 0.21 luminance above the true edge peak: the brightest whole-band
        # pixel is off-edge (x=14) but within bounded quantization tolerance.
        set_pixel(right, self.width, 14, 36, (241, 240, 240))
        right_path = self.base / "near-tie.png"
        write_png(right_path, self.width, self.height, right)

        result = run_checker(self.left, right_path)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("best=240.2 at (14,36)", result.stdout)
        self.assertIn("edge_peak=240.0", result.stdout)
        self.assertIn("PASS  the right sliver hugs the seam edge", result.stdout)
        self.assertIn("passed: 5  failed: 0", result.stdout)

    def test_strong_off_edge_sliver_fails_edge_attribution(self) -> None:
        right = blank(self.width, self.height)
        fill_disk(right, self.width, self.height, 0, 32, 4, (30, 30, 30))
        fill_disk(right, self.width, self.height, 14, 32, 3, (220, 220, 220))
        right_path = self.base / "displaced.png"
        write_png(right_path, self.width, self.height, right)

        result = run_checker(self.left, right_path)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("PASS  right containment draws the same body at its left edge",
                      result.stdout)
        self.assertIn("FAIL  the right sliver hugs the seam edge", result.stdout)
        self.assertIn("passed: 4  failed: 1", result.stdout)

    def test_absent_edge_sliver_fails_presence(self) -> None:
        right = blank(self.width, self.height)
        right_path = self.base / "absent.png"
        write_png(right_path, self.width, self.height, right)

        result = run_checker(self.left, right_path)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("FAIL  right containment draws the same body at its left edge",
                      result.stdout)
        self.assertIn("FAIL  one side is missing the body", result.stdout)
        self.assertIn("passed: 1  failed: 2", result.stdout)


if __name__ == "__main__":
    unittest.main()
