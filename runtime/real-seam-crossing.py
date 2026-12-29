#!/usr/bin/env python3
"""Capture both Plasma Views after they paint the same held live Frame."""
import argparse
import json
import math
from pathlib import Path
import subprocess
import sys
import time

import dbus

from plasma_capture import capture, wait_for_paints

BUS = "org.nachotek.GalacticChaos.WorldService"
WORLD = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"

REFERENCE_SEARCH_SECONDS = 45.0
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


def check_held_frame(world, props, plasma, layout, evidence, tick, deadline):
    views = layout["views"]
    names = [view["id"] for view in views]
    paints = wait_for_paints(evidence / "plasmashell.log", views, tick, deadline)
    if not paints:
        live = props.Get(IFACE, "worldTick", timeout=5)
        render = world.SnapshotRender(byte_arrays=True, timeout=5)["tick"]
        print(f"Requested tick {tick}, World {live}, render {render}, missing matching View paints")
        return False

    frame = world.SnapshotRender(byte_arrays=True, timeout=3)
    if frame["tick"] != tick or props.Get(IFACE, "worldTick", timeout=5) != tick:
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
        # Measure the centered body inside its own projected footprint, so a
        # brighter arm of the Galaxy outside that footprint cannot win.
        if abs(float(obj["x"]) - seam) <= 1.0:
            aperture = math.ceil(2 * float(obj["radius"]) + abs(float(obj["x"]) - seam))
            command.extend(["--window", str(aperture), "--half", str(aperture)])
        with (evidence / "real-seam-pixels.log").open("a") as log:
            print(*paints, sep="\n", file=log, flush=True)
            if subprocess.run(command, stdout=log, check=False).returncode == 0:
                return True
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--layout", type=argparse.FileType(), required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--reference-tick", type=int)
    args = parser.parse_args()
    layout = json.load(args.layout)
    views = layout["views"]
    if any(view["y"] != 0 for view in views):
        parser.error("live pixel comparison requires zero-origin View rows")
    reference = args.reference_tick
    bus = dbus.SessionBus()
    world_object = bus.get_object(BUS, WORLD)
    world = dbus.Interface(world_object, IFACE)
    props = dbus.Interface(world_object, dbus.PROPERTIES_IFACE)
    plasma = dbus.Interface(bus.get_object("org.kde.plasmashell", "/PlasmaShell"),
                           "org.kde.PlasmaShell")
    deadline = time.monotonic() + (REFERENCE_SEARCH_SECONDS if reference
                                   else FALLBACK_SEARCH_SECONDS)
    attempted = False
    try:
        if reference:
            if not world.SetCaptureTick(reference):
                raise RuntimeError(f"World rejected reference tick {reference}")
            print(f"Capturing the seeded crossing at render tick {reference}", flush=True)
            return 0 if check_held_frame(world, props, plasma, layout, args.evidence,
                                         reference, deadline) else 1
        world.SetSpeed(4.0)
        while time.monotonic() < deadline:
            frame = world.SnapshotRender(byte_arrays=True, timeout=3)
            if bodies(frame, layout):
                # Leave a small lead for the service to arm the capture.
                tick = int(frame["tick"]) + 24
                if world.SetCaptureTick(tick):
                    attempted = True
                    if check_held_frame(world, props, plasma, layout, args.evidence, tick, deadline):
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
