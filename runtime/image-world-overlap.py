#!/usr/bin/env python3
"""World-space content overlap between two containment images.

Each containment image is the render of one half-open output view. To compare
content meaningfully, pixels are mapped back to signed logical World
coordinates: a pixel (x, y) in the image whose view origin is (ox, oy) is World
(ox+x, oy+y). Two correct view slices then occupy disjoint World regions, so
their intersection must be near zero (only deliberate seam glow can overlap).

This is stronger than comparing pixels at the same local coordinate: two
different objects at the same local position in different views are *not*
duplicates, and must not count as overlap.

Usage:
  image-world-overlap.py A.png B.png --shift-x 1280 [--height 800]

Prints: both=<n> onlyA=<n> onlyB=<n> overlap=<pct>
"""
import argparse
import subprocess
import sys


def image_size(path):
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0",
         "-show_entries", "stream=width,height", "-of", "csv=p=0", path],
        capture_output=True, text=True, check=True).stdout.strip()
    width, height = out.split(",")[:2]
    return int(width), int(height)


def raw_pixels(path):
    return subprocess.run(
        ["ffmpeg", "-v", "quiet", "-i", path, "-f", "rawvideo",
         "-pix_fmt", "rgb24", "-"],
        capture_output=True, check=True).stdout


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("a")
    parser.add_argument("b")
    parser.add_argument("--shift-x", type=int, default=0,
                        help="World x offset of image B's view origin")
    parser.add_argument("--shift-y", type=int, default=0)
    args = parser.parse_args(argv)

    aw, ah = image_size(args.a)
    bw, bh = image_size(args.b)
    a = raw_pixels(args.a)
    b = raw_pixels(args.b)

    # World canvas large enough for both views.
    origin_min_x = min(0, args.shift_x)
    origin_max_x = max(aw, args.shift_x + bw)
    origin_min_y = min(0, args.shift_y)
    origin_max_y = max(ah, args.shift_y + bh)
    ww = origin_max_x - origin_min_x
    wh = origin_max_y - origin_min_y
    occupied = bytearray(ww * wh)

    total_a = 0
    for y in range(ah):
        row = y * aw * 3
        for x in range(aw):
            base = row + 3 * x
            if max(a[base], a[base + 1], a[base + 2]) > 100:
                total_a += 1
                wx = x + 0 - origin_min_x
                wy = y + 0 - origin_min_y
                occupied[wy * ww + wx] = 1

    both = only_b = total_b = 0
    for y in range(bh):
        row = y * bw * 3
        for x in range(bw):
            base = row + 3 * x
            if max(b[base], b[base + 1], b[base + 2]) > 100:
                total_b += 1
                wx = x + args.shift_x - origin_min_x
                wy = y + args.shift_y - origin_min_y
                if 0 <= wx < ww and 0 <= wy < wh and occupied[wy * ww + wx]:
                    both += 1
                else:
                    only_b += 1

    only_a = total_a - both
    union = both + only_a + only_b
    pct = (100.0 * both / union) if union else 0.0
    print(f"both={both} onlyA={only_a} onlyB={only_b} overlap={pct:.1f}%")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
