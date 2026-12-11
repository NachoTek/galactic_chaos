#!/usr/bin/env python3
"""Two-frame motion assertion for the nested-Plasma harness.

Used by runtime/nested-plasma-check.sh in the "visible motion" phase. Two real
containment images of the SAME output are captured at least five seconds (of
paced/simulated time) apart while the shipped wallpaper is running. This script
asserts, from pixels alone, that the wallpaper visibly moved:

  * a threshold fraction of lit pixels changed (the scene is very dark, so a
    whole-frame fraction would be meaningless);
  * enough pixels changed in absolute terms;
  * the change is object DISPLACEMENT, not noise: at least a threshold fraction
    of lit pixels in frame A must have no lit counterpart within a small radius
    in frame B, and vice versa. A tiny sub-pixel jitter (antialiasing, encoder
    noise, threshold flicker) leaves every lit pixel matched in place; bodies
    that moved tens of pixels leave their old positions empty and light up new
    ones. This is a stronger test than a global centroid shift, which cancels
    for a symmetric swarm.
  * the two frames have identical dimensions.

When the wallpaper is not animating (frozen service, speed at the 0.01 floor,
or a still fixture), the captures are identical within encoder noise: the
changed fraction is low and every lit pixel still has a in-place counterpart,
so this script exits non-zero. That negative case is part of the acceptance
evidence: the harness run with --motion-speed 0.01 shows this check FAILing.

Exit status 0 only when every assertion holds. Prints PASS/FAIL lines and the
measured numbers so the summary is self-describing.
"""
import argparse
import math
import subprocess
import sys

PASSED = []
FAILED = []

LIT_FLOOR = 24       # luminance below this is not "lit" wallpaper content
PIXEL_DELTA = 12     # max channel difference that counts as a changed pixel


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


class Frame:
    def __init__(self, path):
        self.path = path
        self.width, self.height = image_size(path)
        self.data = raw_pixels(path)
        if len(self.data) < self.width * self.height * 3:
            raise RuntimeError(f"{path}: short raw pixel buffer ({len(self.data)} bytes)")


def luminance(r, g, b):
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def unmatched(lit_a, lit_b, radius):
    """Count lit pixels in `lit_a` with no lit pixel of `lit_b` within radius."""
    n = 0
    for (x, y) in lit_a:
        matched = False
        for dy in range(-radius, radius + 1):
            for dx in range(-radius, radius + 1):
                if (x + dx, y + dy) in lit_b:
                    matched = True
                    break
            if matched:
                break
        if not matched:
            n += 1
    return n


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("image_a")
    parser.add_argument("image_b")
    parser.add_argument("--label", default="view")
    parser.add_argument("--lit-floor", type=float, default=LIT_FLOOR)
    parser.add_argument("--pixel-delta", type=int, default=PIXEL_DELTA)
    parser.add_argument("--min-changed-fraction", type=float, default=0.05,
                        help="fraction of lit pixels that must change")
    parser.add_argument("--min-changed-pixels", type=int, default=80)
    parser.add_argument("--match-radius", type=int, default=2,
                        help="a lit pixel within this Chebyshev radius counts as "
                             "'still in place'")
    parser.add_argument("--min-unmatched-fraction", type=float, default=0.10,
                        help="fraction of lit pixels that must have moved out of place")
    args = parser.parse_args(argv)

    a = Frame(args.image_a)
    b = Frame(args.image_b)
    label = args.label

    print(f"{label}: {a.width}x{a.height} vs {b.width}x{b.height}")
    if (a.width, a.height) != (b.width, b.height):
        record(False, f"{label}: frame sizes differ")
        print(f"passed: {len(PASSED)}  failed: {len(FAILED)}")
        return 1

    width, height = a.width, a.height
    lit_a = set()
    lit_b = set()
    lit_union = 0
    changed_lit = 0
    centroid_a = [0.0, 0.0]
    centroid_b = [0.0, 0.0]
    changed_min_x = changed_max_x = -1
    changed_min_y = changed_max_y = -1

    for y in range(height):
        row = y * width
        for x in range(width):
            base = 3 * (row + x)
            r0 = a.data[base]
            g0 = a.data[base + 1]
            b0 = a.data[base + 2]
            r1 = b.data[base]
            g1 = b.data[base + 1]
            b1 = b.data[base + 2]
            is_a = luminance(r0, g0, b0) >= args.lit_floor
            is_b = luminance(r1, g1, b1) >= args.lit_floor
            if not (is_a or is_b):
                continue
            if is_a:
                lit_a.add((x, y))
                centroid_a[0] += x
                centroid_a[1] += y
            if is_b:
                lit_b.add((x, y))
                centroid_b[0] += x
                centroid_b[1] += y
            lit_union += 1
            if (abs(r1 - r0) > args.pixel_delta or abs(g1 - g0) > args.pixel_delta
                    or abs(b1 - b0) > args.pixel_delta):
                changed_lit += 1
                if changed_min_x < 0 or x < changed_min_x:
                    changed_min_x = x
                if x > changed_max_x:
                    changed_max_x = x
                if changed_min_y < 0 or y < changed_min_y:
                    changed_min_y = y
                if y > changed_max_y:
                    changed_max_y = y

    if not lit_a or not lit_b:
        record(False, f"{label}: a frame has no lit pixels (cannot assert motion)")
        print(f"passed: {len(PASSED)}  failed: {len(FAILED)}")
        return 1

    changed_fraction = changed_lit / lit_union
    print(f"{label}: lit_a={len(lit_a)} lit_b={len(lit_b)} lit_union={lit_union} "
          f"changed_lit={changed_lit} changed_fraction={changed_fraction:.3f}")
    record(changed_lit >= args.min_changed_pixels,
           f"{label}: {changed_lit} lit pixels changed (>= {args.min_changed_pixels})")
    record(changed_fraction >= args.min_changed_fraction,
           f"{label}: {changed_fraction * 100:.1f}% of lit pixels changed "
           f"(>= {args.min_changed_fraction * 100:.0f}%)")

    shift_a = unmatched(lit_a, lit_b, args.match_radius) / len(lit_a)
    shift_b = unmatched(lit_b, lit_a, args.match_radius) / len(lit_b)
    print(f"{label}: unmatched beyond {args.match_radius}px  "
          f"A->B={shift_a:.3f}  B->A={shift_b:.3f}")
    record(shift_a >= args.min_unmatched_fraction,
           f"{label}: {shift_a * 100:.1f}% of frame A's lit content moved out of place "
           f"(>= {args.min_unmatched_fraction * 100:.0f}%: displacement, not noise)")
    record(shift_b >= args.min_unmatched_fraction,
           f"{label}: {shift_b * 100:.1f}% of frame B's lit content is newly in place "
           f"(>= {args.min_unmatched_fraction * 100:.0f}%)")

    centroid_shift = 0.0
    if centroid_a and centroid_b:
        ax, ay = centroid_a[0] / len(lit_a), centroid_a[1] / len(lit_a)
        bx, by = centroid_b[0] / len(lit_b), centroid_b[1] / len(lit_b)
        centroid_shift = math.hypot(bx - ax, by - ay)
    print(f"{label}: bright-pixel centroid shift={centroid_shift:.2f}px "
          f"(diagnostic; a symmetric swarm can keep it small)")
    if changed_min_x >= 0:
        print(f"{label}: changed-pixel bounds x[{changed_min_x},{changed_max_x}] "
              f"y[{changed_min_y},{changed_max_y}]")

    print(f"passed: {len(PASSED)}  failed: {len(FAILED)}")
    return 0 if not FAILED else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
