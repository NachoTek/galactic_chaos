#!/usr/bin/env python3
"""Capture both Plasma Views after they paint the same held live Frame."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import time

import dbus

from plasma_capture import capture, wait_for_paints

BUS = "org.nachotek.GalacticChaos.WorldService"
WORLD = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"

# Seed 24301, survey density 1200, adjacent 1920x1080 Views. A headless sweep
# of the repaired two-output Survey World measured central mass 16 near
# (1920.004, 454.020), radius 3.753, at this tick.
REFERENCE_TICK = 6502
# The 4x reference hold reaches this tick after ~90s in the nested two-output
# Plasma session; other geometries keep the original 65s live search budget.
REFERENCE_SEARCH_SECONDS = 100.0
FALLBACK_SEARCH_SECONDS = 65.0


def bodies(frame, layout):
    left, right = layout["views"]
    seam = layout["marker"]["x"]
    top = max(left["y"], right["y"])
    bottom = min(view["y"] + view["height"] for view in (left, right))
    return [obj for obj in frame["objects"]
            if str(obj["kind"]) in ("central", "central-mass", "blackhole", "black-hole")
            and top + 20 < float(obj["y"]) < bottom - 20
            and float(obj["radius"]) >= 2 and abs(float(obj["x"]) - seam) <= 9]


def check_held_frame(world, plasma, layout, evidence, tick, deadline):
    views = layout["views"]
    names = [view["id"] for view in views]
    paints = wait_for_paints(evidence / "plasmashell.log", views, tick, deadline)
    if not paints:
        print(f"Both Views did not paint held tick {tick} within the search window")
        return False

    frame = world.SnapshotRender(byte_arrays=True, timeout=3)
    if frame["tick"] != tick:
        raise RuntimeError(f"World render tick {frame['tick']} differs from painted tick {tick}")
    nearby = bodies(frame, layout)
    if not nearby:
        print(f"No qualifying body at held tick {tick}")
        return False

    left = views[0]
    seam = layout["marker"]["x"]
    capture(plasma, views, evidence, tick, "real-seam")
    after = world.SnapshotRender(byte_arrays=True, timeout=3)
    if after["tick"] != tick:
        raise RuntimeError(f"World render tick advanced during capture: {tick}/{after['tick']}")
    checker = Path(__file__).with_name("check-real-seam.py")
    for obj in sorted(nearby, key=lambda body: abs(float(body["x"]) - seam)):
        print(f"id={obj['id']}, kind={obj['kind']}, x={float(obj['x']):.3f}, "
              f"y={float(obj['y']):.3f}, radius={float(obj['radius']):.3f}, "
              f"elapsedUsec={int(frame['elapsedUsec'])}, render ticks={tick}/{int(after['tick'])}",
              flush=True)
        command = [sys.executable, str(checker),
                   *(str(evidence / f"real-seam-{name}.png") for name in names),
                   "--seam-x", str(seam), "--world-x", str(float(obj["x"])),
                   "--world-y", str(float(obj["y"])), "--left-origin-x", str(left["x"]),
                   "--object-id", str(obj["id"])]
        with (evidence / "real-seam-pixels.log").open("a") as log:
            print(*paints, sep="\n", file=log, flush=True)
            if subprocess.run(command, stdout=log, check=False).returncode == 0:
                return True
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--layout", type=argparse.FileType(), required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    layout = json.load(args.layout)
    views = layout["views"]
    if any(view["y"] != 0 for view in views):
        parser.error("live pixel comparison requires zero-origin View rows")
    reference = all((view["x"], view["width"], view["height"], view["dpr"])
                    == (i * 1920, 1920, 1080, 1) for i, view in enumerate(views))
    bus = dbus.SessionBus()
    world = dbus.Interface(bus.get_object(BUS, WORLD), IFACE)
    plasma = dbus.Interface(bus.get_object("org.kde.plasmashell", "/PlasmaShell"),
                           "org.kde.PlasmaShell")
    deadline = time.monotonic() + (REFERENCE_SEARCH_SECONDS if reference
                                   else FALLBACK_SEARCH_SECONDS)
    attempted = False
    try:
        world.SetSpeed(4.0)
        if reference and world.SetCaptureTick(REFERENCE_TICK):
            attempted = True
            print(f"Hunting the seeded crossing at render tick {REFERENCE_TICK}", flush=True)
            if check_held_frame(world, plasma, layout, args.evidence, REFERENCE_TICK, deadline):
                return 0
            world.SetCaptureTick(0)
        while time.monotonic() < deadline:
            frame = world.SnapshotRender(byte_arrays=True, timeout=3)
            if bodies(frame, layout):
                # Leave a small lead for the service to arm the capture.
                tick = int(frame["tick"]) + 24
                if world.SetCaptureTick(tick):
                    attempted = True
                    if check_held_frame(world, plasma, layout, args.evidence, tick, deadline):
                        return 0
                    world.SetCaptureTick(0)
            time.sleep(0.08)
        print("Search window ended without matching seam pixels")
        return 1 if attempted else 2
    finally:
        world.SetCaptureTick(0)
        world.SetSpeed(1.0)


if __name__ == "__main__":
    raise SystemExit(main())
