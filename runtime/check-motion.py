#!/usr/bin/env python3
"""Check that a feature of the live World moved in the captured View."""
import argparse
import json
import math
import subprocess

import numpy as np

PATCH_RADIUS = 6
SEARCH_TOLERANCE = 2
MIN_SHIFT = 3
# The independent World position constrains the search. Allow the patch to
# change as the textured mass rotates or the decorative backdrop drifts.
MIN_CORRELATION = 0.65
MIN_SCORE_GAIN = 0.12


def luminance_frame(path, view):
    size = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
         "stream=width,height", "-of", "csv=p=0", path],
        capture_output=True, text=True, check=True).stdout.strip()
    expected = f"{view['width']},{view['height']}"
    if size != expected:
        raise ValueError(f"{path}: expected {expected} pixels, got {size}")
    pixels = subprocess.run(
        ["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo",
         "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    rgb = np.frombuffer(pixels, dtype=np.uint8).reshape(view["height"], view["width"], 3)
    return rgb @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)


def patch(image, x, y):
    radius = PATCH_RADIUS
    patch = image[y - radius:y + radius + 1, x - radius:x + radius + 1].copy()
    patch -= patch.mean()
    return patch


def score(template, before_norm, image, x, y):
    other = patch(image, x, y)
    norm = before_norm * np.linalg.norm(other)
    return float(np.sum(template * other) / norm) if norm else 0.0


def track(before, after, old_state, new_state, view):
    origin_x, origin_y = view["x"], view["y"]
    height, width = before.shape
    margin = PATCH_RADIUS + SEARCH_TOLERANCE
    offsets = range(-SEARCH_TOLERANCE, SEARCH_TOLERANCE + 1)
    later = {obj["id"]: obj for obj in new_state["objects"]}
    for old in old_state["objects"]:
        new = later.get(old["id"])
        if new is None or old["kind"] != new["kind"]:
            continue
        x, y = round(old["x"] - origin_x), round(old["y"] - origin_y)
        tx, ty = round(new["x"] - origin_x), round(new["y"] - origin_y)
        if not (margin <= x < width - margin and margin <= tx < width - margin
                and margin <= y < height - margin and margin <= ty < height - margin):
            continue
        distance = math.hypot(new["x"] - old["x"], new["y"] - old["y"])
        if distance < MIN_SHIFT:
            continue
        template = patch(before, x, y)
        strength = np.linalg.norm(template)
        if strength / math.sqrt(template.size) < 3:
            continue
        # The held World ticks predict the shift independently of the images.
        # A two-pixel tolerance allows for rasterization at the object center.
        moved, px, py = max((score(template, strength, after, tx + dx, ty + dy),
                             tx + dx, ty + dy)
                            for dx in offsets for dy in offsets)
        stationary = max(score(template, strength, after, x + dx, y + dy)
                         for dx in offsets for dy in offsets)
        if (moved >= MIN_CORRELATION and moved - stationary >= MIN_SCORE_GAIN
                and math.hypot(px - x, py - y) >= MIN_SHIFT):
            yield (old["id"], old["kind"], x, y, px, py, distance, moved, stationary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image_a")
    parser.add_argument("image_b")
    parser.add_argument("--state-a", type=argparse.FileType(), required=True)
    parser.add_argument("--state-b", type=argparse.FileType(), required=True)
    parser.add_argument("--label", required=True)
    args = parser.parse_args()

    old, new = json.load(args.state_a), json.load(args.state_b)
    view = next(view for view in old["views"] if view["id"] == args.label)
    if view not in new["views"]:
        parser.error(f"{args.label}: View changed between captures")
    before = luminance_frame(args.image_a, view)
    after = luminance_frame(args.image_b, view)
    print(f"{args.label}: render ticks {old['tick']} -> {new['tick']}; "
          f"elapsedUsec {old['elapsedUsec']} -> {new['elapsedUsec']}")
    if np.array_equal(before, after):
        print("FAIL: identical luminance frames")
        return 1
    if old["tick"] >= new["tick"]:
        print("FAIL: the World render tick did not advance")
        return 1
    found = list(track(before, after, old, new, view))
    for ident, kind, x, y, px, py, distance, moved, still in found:
        print(f"  {kind} {ident}: ({x},{y}) -> ({px},{py}), "
              f"World displacement={distance:.1f}px, correlation={moved:.3f}, "
              f"stationary={still:.3f}")
    print(f"{'PASS' if found else 'FAIL'}: {len(found)} displaced World features")
    return 0 if found else 1


if __name__ == "__main__":
    raise SystemExit(main())
