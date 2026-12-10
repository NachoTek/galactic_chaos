#!/usr/bin/env python3
"""Coverage check: each containment image must contain only its own slice.

Used by runtime/nested-plasma-check.sh after the probe phase. The probe
WorldService (runtime/probe-worldservice.py) publishes fixed objects in signed
logical World coordinates:

    probe-left / probe-left2   red    -> left output only
    probe-right / probe-right2 green  -> right output only
    probe-seam                 white  -> centred on the seam, visible on both

For each captured containment image we assert, by pixel coverage (not an
overlap percentage):
  * the left image contains the red probe objects at the expected local
    coordinates and contains NO green pixels;
  * the right image contains the green probe objects at their expected local
    coordinates and contains NO red pixels;
  * the white seam object appears on both sides of the seam, at the same
    vertical position (deliberate seam continuity).

Exit status 0 only when every assertion holds. Prints PASS/FAIL lines with the
measured counts and centroids so the evidence is self-describing.
"""
import argparse
import json
import subprocess
import sys

# Must match runtime/probe-worldservice.py.
PROBES = [
    ("probe-left", 300.0, 300.0, "red"),
    ("probe-left2", 900.0, 650.0, "red"),
    ("probe-right", 2260.0, 300.0, "green"),
    ("probe-right2", 1900.0, 650.0, "green"),
    ("probe-seam", 1280.0, 300.0, "white"),
]

PASSED = []
FAILED = []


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


def raw_pixels(path):
    return subprocess.run(
        ["ffmpeg", "-v", "quiet", "-i", path, "-f", "rawvideo",
         "-pix_fmt", "rgb24", "-"],
        capture_output=True, check=True).stdout


def classify(r, g, b):
    if r > 140 and g > 140 and b > 140:
        return "white"
    if r > 110 and r > 1.7 * g and r > 1.7 * b:
        return "red"
    if g > 110 and g > 1.7 * r and g > 1.7 * b:
        return "green"
    return None


class Image:
    def __init__(self, path):
        self.path = path
        self.width, self.height = image_size(path)
        self.data = raw_pixels(path)
        if len(self.data) < self.width * self.height * 3:
            raise RuntimeError(f"{path}: short raw pixel buffer")

    def pixel(self, x, y):
        base = 3 * (y * self.width + x)
        return self.data[base], self.data[base + 1], self.data[base + 2]

    def count(self, wanted):
        n = 0
        for y in range(self.height):
            row = y * self.width * 3
            for x in range(self.width):
                base = row + 3 * x
                if classify(self.data[base], self.data[base + 1], self.data[base + 2]) == wanted:
                    n += 1
        return n

    def centroid(self, wanted):
        sx = sy = n = 0
        for y in range(self.height):
            row = y * self.width * 3
            for x in range(self.width):
                base = row + 3 * x
                if classify(self.data[base], self.data[base + 1], self.data[base + 2]) == wanted:
                    sx += x
                    sy += y
                    n += 1
        if n == 0:
            return None, 0
        return (sx / n, sy / n), n

    def has_near(self, cx, cy, wanted, box=26):
        x0 = max(0, int(cx) - box)
        x1 = min(self.width - 1, int(cx) + box)
        y0 = max(0, int(cy) - box)
        y1 = min(self.height - 1, int(cy) + box)
        for y in range(y0, y1 + 1):
            row = y * self.width * 3
            for x in range(x0, x1 + 1):
                base = row + 3 * x
                if classify(self.data[base], self.data[base + 1], self.data[base + 2]) == wanted:
                    return True
        return False

    def band_count(self, x0, x1, y0, y1, wanted):
        n = 0
        x0 = max(0, x0)
        x1 = min(self.width, x1)
        y0 = max(0, y0)
        y1 = min(self.height, y1)
        for y in range(y0, y1):
            row = y * self.width * 3
            for x in range(x0, x1):
                base = row + 3 * x
                if classify(self.data[base], self.data[base + 1], self.data[base + 2]) == wanted:
                    n += 1
        return n


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("left")
    parser.add_argument("right")
    parser.add_argument("--seam-x", type=float, required=True,
                        help="World x of the shared seam (right origin)")
    parser.add_argument("--height", type=int, default=800)
    args = parser.parse_args(argv)

    left = Image(args.left)
    right = Image(args.right)
    print(json.dumps({
        "left": [left.width, left.height],
        "right": [right.width, right.height],
        "seamX": args.seam_x,
    }))

    counts = {
        "left": {c: left.count(c) for c in ("red", "green", "white")},
        "right": {c: right.count(c) for c in ("red", "green", "white")},
    }
    print("coverage " + json.dumps(counts))
    lc, rc = counts["left"], counts["right"]

    # 1. Each view contains its own side's objects at the expected local
    #    coordinates.
    for ident, wx, wy, colour in PROBES:
        if colour == "white":
            continue
        img = left if colour == "red" else right
        local_x = wx - (0.0 if colour == "red" else args.seam_x)
        ok = img.has_near(local_x, wy, colour)
        record(ok, f"{colour} probe {ident} at world ({wx:.0f},{wy:.0f}) "
                   f"-> local ({local_x:.0f},{wy:.0f}) present in "
                   f"{'left' if img is left else 'right'} image")

    # 2. No leakage: the left view must contain no green pixels at all and the
    #    right view no red pixels.
    record(lc["green"] == 0, f"left image contains no green (right-side) pixels (got {lc['green']})")
    record(rc["red"] == 0, f"right image contains no red (left-side) pixels (got {rc['red']})")
    record(lc["red"] > 100, f"left image shows the red probes ({lc['red']} red pixels)")
    record(rc["green"] > 100, f"right image shows the green probes ({rc['green']} green pixels)")

    # 3. Seam continuity: the white object centred on the seam appears on both
    #    sides, at the same vertical position.
    left_seam = left.band_count(left.width - 50, left.width, 0, left.height, "white")
    right_seam = right.band_count(0, 50, 0, right.height, "white")
    record(left_seam > 50, f"left image shows the seam-crossing object at its right edge ({left_seam} white px)")
    record(right_seam > 50, f"right image shows the seam-crossing object at its left edge ({right_seam} white px)")

    left_centroid, _ = left.centroid("white")
    right_centroid, _ = right.centroid("white")
    if left_centroid and right_centroid:
        same_row = abs(left_centroid[1] - right_centroid[1]) <= 12
        record(same_row,
               f"seam object has the same vertical position on both sides "
               f"(left y={left_centroid[1]:.1f}, right y={right_centroid[1]:.1f})")
    else:
        record(False, "seam object centroid missing")

    print(f"passed: {len(PASSED)}  failed: {len(FAILED)}")
    return 0 if not FAILED else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
