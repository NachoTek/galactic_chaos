#!/usr/bin/env python3
"""Pixel assertion: one real simulated body is visible in BOTH containment views.

Companion to runtime/real-seam-crossing.py. That script freezes a live World at
a tick where a real simulation body (a star, central mass or black hole — not a
synthetic probe) straddles the output seam. This script reads the two
containment images captured at that tick and asserts, by pixels:

  * the left image's right-hand seam band shows the body;
  * the right image's left-hand seam band shows the body;
  * both slivers sit at the same vertical position (same body, same y), and that
    position matches the World y the service reported.

The body is drawn by both views because the star layer clips by bounds overlap,
not centre-in-view: an object whose glow extent crosses the seam is painted by
each canvas and clipped to its own rectangle. The two halves are the two
half-open views of ONE body in ONE World.

Exit status 0 only when every assertion holds.
"""
import argparse
import statistics
import subprocess
import sys

PASSED = []
FAILED = []

# RGB24 quantization can make a dimmer edge pixel round to a luminance within
# one unit of an off-edge pixel. Keep the edge peak bound to the strongest
# whole-band pixel, but allow that bounded measurement noise near a tie.
EDGE_PEAK_TOLERANCE = 1.0


def record(ok, message):
    (PASSED if ok else FAILED).append(message)
    print(("PASS  " if ok else "FAIL  ") + message)


def image_size(path):
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0",
         "-show_entries", "stream=width,height", "-of", "csv=p=0", path],
        capture_output=True, text=True, check=True).stdout.strip()
    width, height = out.split(",")[:2]
    return int(width), int(height)


class Image:
    def __init__(self, path):
        self.path = path
        self.width, self.height = image_size(path)
        self.data = subprocess.run(
            ["ffmpeg", "-v", "quiet", "-i", path, "-f", "rawvideo",
             "-pix_fmt", "rgb24", "-"],
            capture_output=True, check=True).stdout
        if len(self.data) < self.width * self.height * 3:
            raise RuntimeError(f"{path}: short raw pixel buffer")

    def luminance(self, x, y):
        base = 3 * (y * self.width + x)
        r, g, b = self.data[base], self.data[base + 1], self.data[base + 2]
        return 0.2126 * r + 0.7152 * g + 0.0722 * b

    def background(self):
        """Median luminance of a strided sample; these frames are mostly empty sky."""
        step = max(1, (self.width * self.height) // 20000)
        values = []
        for index in range(0, self.width * self.height, step):
            base = 3 * index
            r, g, b = self.data[base], self.data[base + 1], self.data[base + 2]
            values.append(0.2126 * r + 0.7152 * g + 0.0722 * b)
        return statistics.median(values)

    def band(self, x0, x1, cy, half, edge_x0=None, edge_x1=None):
        """Brightest pixel, edge sub-band and above-threshold blob in a band."""
        x0 = max(0, x0)
        x1 = min(self.width, x1)
        edge_x0 = x0 if edge_x0 is None else max(x0, min(edge_x0, x1))
        edge_x1 = x1 if edge_x1 is None else max(edge_x0, min(edge_x1, x1))
        y0 = max(0, int(cy) - half)
        y1 = min(self.height, int(cy) + half + 1)
        background = self.background()
        threshold = max(11.0, background + 7.0)
        pixels = []
        best = (-1.0, 0, 0)
        edge_best = (-1.0, 0, 0)
        edge_count = 0
        for y in range(y0, y1):
            for x in range(x0, x1):
                lum = self.luminance(x, y)
                if lum > best[0]:
                    best = (lum, x, y)
                if edge_x0 <= x < edge_x1:
                    if lum > edge_best[0]:
                        edge_best = (lum, x, y)
                    if lum >= threshold:
                        edge_count += 1
                if lum >= threshold:
                    pixels.append((x, y, lum))
        if not pixels:
            return {"threshold": threshold, "background": background, "count": 0,
                    "best": best[0], "best_x": best[1], "best_y": best[2],
                    "edge_best": edge_best[0], "edge_best_x": edge_best[1],
                    "edge_best_y": edge_best[2], "edge_count": edge_count,
                    "centroid_y": None}
        cy_sum = sum(p[1] for p in pixels) / len(pixels)
        return {"threshold": threshold, "background": background, "count": len(pixels),
                "best": best[0], "best_x": best[1], "best_y": best[2],
                "edge_best": edge_best[0], "edge_best_x": edge_best[1],
                "edge_best_y": edge_best[2], "edge_count": edge_count,
                "centroid_y": cy_sum}


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("left")
    parser.add_argument("right")
    parser.add_argument("--seam-x", type=float, required=True)
    parser.add_argument("--world-x", type=float, required=True)
    parser.add_argument("--world-y", type=float, required=True)
    parser.add_argument("--left-origin-x", type=float, default=0.0)
    parser.add_argument("--object-id", default="?")
    parser.add_argument("--window", type=int, default=18)
    parser.add_argument("--half", type=int, default=12)
    args = parser.parse_args(argv)

    left = Image(args.left)
    right = Image(args.right)
    local_left = args.world_x - args.left_origin_x
    local_right = args.world_x - args.seam_x
    print(f"object {args.object_id}: world x={args.world_x:.2f} y={args.world_y:.2f} "
          f"-> left local x={local_left:.2f}, right local x={local_right:.2f}")

    # Left view: the body is at (or just past) the right edge of the canvas.
    lw = left.width
    edge_columns = args.window // 2 + 1
    left_band = left.band(lw - args.window, lw, args.world_y, args.half,
                          lw - edge_columns, lw)
    # Right view: the same body resumes at the left edge.
    right_band = right.band(0, min(args.window, right.width), args.world_y, args.half,
                            0, edge_columns)
    for label, band in (("left", left_band), ("right", right_band)):
        print(f"{label} seam band: background={band['background']:.1f} "
              f"threshold={band['threshold']:.1f} count={band['count']} "
              f"best={band['best']:.1f} at ({band['best_x']},{band['best_y']}) "
              f"edge_peak={band['edge_best']:.1f} at "
              f"({band['edge_best_x']},{band['edge_best_y']}) "
              f"edge_count={band['edge_count']} "
              f"centroid_y={band['centroid_y']}")

    record(left_band["count"] >= 2,
           f"left containment draws the body at its right edge "
           f"({left_band['count']} px above threshold, peak {left_band['best']:.0f})")
    record(right_band["count"] >= 2,
           f"right containment draws the same body at its left edge "
           f"({right_band['count']} px above threshold, peak {right_band['best']:.0f})")

    if left_band["count"] and right_band["count"]:
        dy = abs(left_band["centroid_y"] - right_band["centroid_y"])
        record(dy <= 5.0,
               f"the two slivers are the same body at the same y "
               f"(left y={left_band['centroid_y']:.1f}, right y={right_band['centroid_y']:.1f}, "
               f"delta {dy:.1f} px)")
        record(abs(left_band["centroid_y"] - args.world_y) <= 12.0
               and abs(right_band["centroid_y"] - args.world_y) <= 12.0,
               f"both slivers sit at the World y the service reported "
               f"({args.world_y:.1f})")
        # The body must be split by the seam, not duplicated inside one view:
        # the right view's sliver must have real above-threshold pixels in the
        # edge sub-band, with a peak matching the strongest whole-band pixel up
        # to bounded RGB quantization noise. A strong off-edge object cannot
        # substitute for a missing edge sliver.
        right_edge_hugs = (
            right_band["edge_count"] >= 2
            and right_band["edge_best"] >= right_band["best"] - EDGE_PEAK_TOLERANCE
        )
        record(right_edge_hugs,
               f"the right sliver hugs the seam edge "
               f"(edge peak {right_band['edge_best']:.1f} vs band peak "
               f"{right_band['best']:.1f}, {right_band['edge_count']} px)")
    else:
        record(False, "one side is missing the body, so continuity cannot hold")

    print(f"passed: {len(PASSED)}  failed: {len(FAILED)}")
    return 0 if not FAILED else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
