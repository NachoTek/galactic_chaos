#!/usr/bin/env python3
"""Report how much content two containment images share.

Used by runtime/nested-plasma-check.sh as a diagnostic: if the wallpaper's
per-view projection is active, the two outputs show different slices of one
World; if it is not (the topology source is unfed), both views render the same
World origin and almost every bright pixel lines up.

Prints: both=<n> onlyA=<n> onlyB=<n> overlap=<pct>
"""
import subprocess
import sys


def raw_pixels(path):
    return subprocess.run(
        ["ffmpeg", "-v", "quiet", "-i", path, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
        capture_output=True,
    ).stdout


def main(argv):
    if len(argv) != 3:
        print("usage: image-overlap.py A.png B.png", file=sys.stderr)
        return 2
    a = raw_pixels(argv[1])
    b = raw_pixels(argv[2])
    n = min(len(a), len(b)) // 3
    both = only_a = only_b = 0
    for i in range(n):
        base = 3 * i
        ba = max(a[base], a[base + 1], a[base + 2]) > 100
        bb = max(b[base], b[base + 1], b[base + 2]) > 100
        if ba and bb:
            both += 1
        elif ba:
            only_a += 1
        elif bb:
            only_b += 1
    total = both + only_a + only_b
    pct = (100.0 * both / total) if total else 0.0
    print(f"both={both} onlyA={only_a} onlyB={only_b} overlap={pct:.1f}%")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
