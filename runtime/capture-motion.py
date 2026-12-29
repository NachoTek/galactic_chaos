#!/usr/bin/env python3
"""Grab timestamped Views and the exact live World render state in each."""
import argparse
import json
from pathlib import Path
import time

import dbus

from plasma_capture import capture, wait_for_paints

WORLD_BUS = "org.nachotek.GalacticChaos.WorldService"
WORLD_PATH = "/org/nachotek/GalacticChaos/World"
WORLD_INTERFACE = "org.nachotek.GalacticChaos.World1"
TICKS_PER_SECOND = 120
# A seeded survey Frame with visible central masses in both reference Views.
REFERENCE_TICK = 1479


def snapshot(world):
    return world.SnapshotRender(byte_arrays=True, timeout=5)


def arm(world, lead):
    for _ in range(3):
        tick = int(snapshot(world)["tick"]) + lead
        if world.SetCaptureTick(tick):
            return tick
        lead *= 2
    raise RuntimeError("could not arm a future render tick")


def capture_state(world, plasma, views, evidence, tick, label, deadline):
    paints = wait_for_paints(evidence / "plasmashell.log", views, tick, deadline)
    if not paints:
        raise RuntimeError(f"Views did not paint motion capture tick {tick}")
    frame = snapshot(world)
    if frame["tick"] != tick:
        raise RuntimeError(f"wanted render tick {tick}, got {frame['tick']}")
    capture(plasma, views, evidence, tick, label)
    if snapshot(world)["tick"] != tick:
        raise RuntimeError(f"render tick advanced during {label} capture")
    # Retain the positioned World objects, excluding the bulk native point
    # payload. Central masses and nebulae have stable IDs across the two Frames.
    objects = [{key: obj[key] for key in ("id", "kind", "x", "y", "radius")}
               for obj in frame["objects"] if str(obj["kind"]) != "star"]
    state = dict(tick=tick, elapsedUsec=int(frame["elapsedUsec"]),
                 views=views, objects=objects, paints=paints)
    (evidence / f"{label}.json").write_text(json.dumps(state, indent=2) + "\n")
    print(f"{label}: render tick {tick}, elapsedUsec={state['elapsedUsec']}, "
          f"{len(objects)} scene objects", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--topology", type=argparse.FileType(), required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--speed", type=float, required=True)
    parser.add_argument("--seconds", type=float, required=True)
    parser.add_argument("--freeze", action="store_true")
    args = parser.parse_args()
    if args.speed <= 0 or args.seconds <= 0:
        parser.error("speed and capture interval must be positive")

    bus = dbus.SessionBus()
    world = dbus.Interface(bus.get_object(WORLD_BUS, WORLD_PATH), WORLD_INTERFACE)
    plasma = dbus.Interface(bus.get_object("org.kde.plasmashell", "/PlasmaShell"),
                           "org.kde.PlasmaShell")
    views = json.load(args.topology)
    try:
        if not world.SetSpeed(args.speed):
            raise RuntimeError(f"speed {args.speed} rejected")
        reference = args.speed == 1 and args.seconds == 5 and all(
            (view["width"], view["height"], view["dpr"]) == (1920, 1080, 1) for view in views)
        if reference and world.SetCaptureTick(REFERENCE_TICK):
            first = REFERENCE_TICK
        else:
            first = arm(world, max(4, round(0.5 * args.speed * TICKS_PER_SECOND)))
        capture_state(world, plasma, views, args.evidence, first, "motion-before",
                      time.monotonic() + (45 if reference else 20))
        if args.freeze:
            time.sleep(args.seconds)
            second = first
        else:
            second = first + max(1, round(args.seconds * args.speed * TICKS_PER_SECOND))
            if not world.SetCaptureTick(second):
                raise RuntimeError(f"could not arm the second render tick {second}")
        capture_state(world, plasma, views, args.evidence, second, "motion-after",
                      time.monotonic() + max(30, args.seconds * 4))
    finally:
        world.SetCaptureTick(0)
        world.SetSpeed(1.0)


if __name__ == "__main__":
    main()
