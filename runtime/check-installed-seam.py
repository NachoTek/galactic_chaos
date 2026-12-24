#!/usr/bin/env python3
"""Assert the tracked Star and halo in the signed Plasma containment captures."""
import re
import sys
from pathlib import Path

from PIL import Image, ImageChops


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def check():
    evidence = Path(sys.argv[1])
    views = {}
    for line in (evidence / "views.txt").read_text().splitlines():
        name, x, y, w, h, dpr = re.search(
            r"screen='([^']+)' .*rect=(-?\d+),(-?\d+) (\d+)x(\d+) dpr=([\d.]+) matched",
            line,
        ).groups()
        views[name] = (int(x), int(y), int(w), int(h), float(dpr))

    names = ["Virtual-0", "Virtual-1", "Virtual-2"]
    left, right, third = (views[name] for name in names)
    require(left[0] + left[2] == right[0] == 800 and left[:2] == (0, 0),
            f"expected an adjacent seam at x=800, got {views}")
    require(left[4] != right[4] and right[0] + right[2] < 1404 < third[0],
            f"expected mixed DPRs and a gap containing the gap Star, got {views}")
    print(f"effective Views (x, y, width, height, DPR): {views}")

    frames = re.findall(r"^(\w+) tick=(\d+) id=tracked-star x=(-?\d+) y=(-?\d+) halo=36$",
                        (evidence / "frames.log").read_text(), re.MULTILINE)
    require([frame[0] for frame in frames] == ["negative", "before", "during", "after", "gap"],
            f"missing held frames: {frames}")
    require(all(int(a[1]) < int(b[1]) for a, b in zip(frames, frames[1:])),
            f"non-monotonic held frames: {frames}")

    expected = {
        "before": ({names[0]}, {names[0]}),
        "during": ({names[1]}, {names[0], names[1]}),
        "after": ({names[1]}, {names[1]}),
        "gap": (set(), set()),
        "negative": (set(), {names[0]}),
    }
    for phase, tick, x, y in frames:
        points, halos = set(), set()
        for name, (vx, vy, w, h, _) in views.items():
            with Image.open(evidence / f"{phase}-{name}.png") as capture:
                image = capture.convert("RGB")
            sx, sy = image.width / w, image.height / h
            px, py = (int(x) - vx) * sx, (int(y) - vy) * sy
            # A point is a one-pixel premultiplied magenta vertex. The green
            # halo's coverage extends into both Views while the point crosses.
            red, green, blue = image.split()
            point_mask = ImageChops.subtract(ImageChops.darker(red, blue), green)
            halo_mask = ImageChops.subtract(green, ImageChops.lighter(red, blue))
            point_mask = point_mask.point(lambda intensity: 255 if intensity > 65 else 0)
            halo_mask = halo_mask.point(lambda intensity: 255 if intensity > 12 else 0)
            magenta = point_mask.histogram()[255]
            green = halo_mask.histogram()[255]
            for mask, extent in [(point_mask, 2), (halo_mask, 36)]:
                bounds = mask.getbbox()
                if bounds:
                    radius_x, radius_y = extent * sx + 1, extent * sy + 1
                    x0, y0, x1, y1 = bounds
                    require(px - radius_x <= x0 < x1 <= px + radius_x
                            and py - radius_y <= y0 < y1 <= py + radius_y,
                            f"{phase} {name}: pixels outside projected bounds: {bounds}")
            print(f"{phase} tick={tick} {name} image={image.size} "
                  f"projected=({px:.1f},{py:.1f}) point_pixels={magenta} halo_pixels={green}")
            if magenta:
                points.add(name)
            if green >= 20:
                halos.add(name)

        require((points, halos) == expected[phase],
                f"{phase}: expected {expected[phase]}, got point={points}, halo={halos}")
    print("PASS: the tracked native Star crosses the mixed-DPR seam, and the halo clips at the gap and negative coordinates")


if __name__ == "__main__":
    check()
