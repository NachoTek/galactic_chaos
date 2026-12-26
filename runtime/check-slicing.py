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
    parser.add_argument("--layout", type=argparse.FileType(), required=True)
    args = parser.parse_args(argv)
    layout = json.load(args.layout)

    left = Image(args.left)
    right = Image(args.right)
    left_view, right_view = layout["views"]
    images = {left_view["id"]: (left, left_view), right_view["id"]: (right, right_view)}
    print(json.dumps(layout))
    for img, view in images.values():
        record((img.width, img.height) == (view["width"], view["height"]),
               f"{view['id']}: {img.width}x{img.height} capture for "
               f"{view['width']}x{view['height']} logical View")

    counts = {
        "left": {c: left.count(c) for c in ("red", "green", "white")},
        "right": {c: right.count(c) for c in ("red", "green", "white")},
    }
    print("coverage " + json.dumps(counts))
    lc, rc = counts["left"], counts["right"]

    # 1. Each view contains its own side's objects at the expected local
    #    coordinates.
    for probe in layout["probes"]:
        img, view = images[probe["view"]]
        x, y = probe["x"] - view["x"], probe["y"] - view["y"]
        colour = probe["colour"]
        record(img.has_near(x, y, colour),
               f"{probe['id']} present in {view['id']} at local ({x:.0f},{y:.0f})")

    # 2. No leakage: the left view must contain no green pixels at all and the
    #    right view no red pixels.
    record(lc["green"] == 0, f"left image contains no green (right-side) pixels (got {lc['green']})")
    record(rc["red"] == 0, f"right image contains no red (left-side) pixels (got {rc['red']})")
    record(lc["red"] > 100, f"left image shows the red probes ({lc['red']} red pixels)")
    record(rc["green"] > 100, f"right image shows the green probes ({rc['green']} green pixels)")

    # 3. Seam continuity: the white object centred on the seam appears on both
    #    sides, at the same vertical position.
    marker_y = layout["marker"]["y"]
    # The Star renderer adds a glow beyond the marker's nominal radius.
    for img, view, edge_x in ((left, left_view, left.width - 1), (right, right_view, 0)):
        y = marker_y - view["y"]
        band = img.band_count(edge_x - 120, edge_x + 121, int(y) - 120, int(y) + 121, "white")
        centroid, total = img.centroid("white")
        record(band > 50 and img.has_near(edge_x, y, "white", box=2)
               and centroid is not None and abs(centroid[1] - y) <= 3
               and abs(centroid[0] - edge_x) <= 60 and band >= 0.9 * total,
               f"{view['id']}: marker half at local edge ({edge_x},{y:.1f}); "
               f"centroid={centroid}, edge pixels={band}/{total}")

    record(0.95 <= (lc["white"] / max(1, rc["white"])) <= 1.05,
           f"marker halves have matching coverage ({lc['white']} and {rc['white']} white pixels)")

    print(f"passed: {len(PASSED)}  failed: {len(FAILED)}")
    return 0 if not FAILED else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
