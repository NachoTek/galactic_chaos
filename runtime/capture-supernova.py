#!/usr/bin/env python3
"""Record exact Supernova Frames or an unheld 1× trace in private Plasma."""
import argparse
import json
from pathlib import Path
import time

import dbus

from plasma_capture import capture, painted_at

BUS = "org.nachotek.GalacticChaos.WorldService"
WORLD = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("outputs", type=int, choices=(1, 2))
    parser.add_argument("seed")
    parser.add_argument("mode", choices=("parity", "live"))
    parser.add_argument("ticks")
    args = parser.parse_args()
    ticks = [int(tick) for tick in args.ticks.split(",")]
    if not ticks or ticks[0] <= 0 or ticks != sorted(set(ticks)):
        parser.error("ticks must be positive and strictly increasing")

    bus = dbus.SessionBus()
    proxy = bus.get_object(BUS, WORLD)
    world = dbus.Interface(proxy, IFACE)
    props = dbus.Interface(proxy, dbus.PROPERTIES_IFACE)
    plasma = dbus.Interface(bus.get_object("org.kde.plasmashell", "/PlasmaShell"),
                           "org.kde.PlasmaShell")
    views = [dict(id=f"Virtual-{i}", x=i * 1920, y=0, width=1920, height=1080, dpr=1)
             for i in range(args.outputs)]
    names = [view["id"] for view in views]
    paint_log = args.evidence / "plasmashell.log"
    print(json.dumps(dict(seed=args.seed, density=1200, scene="survey", ticks=ticks,
                          views=views, mode=args.mode)), flush=True)

    try:
        for tick in ticks:
            deadline = time.monotonic() + 180
            if args.mode == "parity":
                while not world.SetCaptureTick(tick, timeout=5):
                    now = int(props.Get(IFACE, "worldTick", timeout=5))
                    if now >= tick or time.monotonic() >= deadline:
                        raise RuntimeError(f"Capture tick {tick} rejected at World tick {now}")
                    time.sleep(0.1)
                print(f"Armed {tick}", flush=True)

            while time.monotonic() < deadline:
                now = int(props.Get(IFACE, "worldTick", timeout=5))
                if now >= tick:
                    break
                time.sleep(0.25)
            if now < tick:
                raise RuntimeError(f"World reached {now} while waiting for {tick}")
            speed = float(props.Get(IFACE, "speed", timeout=5))
            if speed != 1:
                raise RuntimeError(f"Unexpected playback speed {speed}")
            if args.mode == "live":
                print(f"1× World reached {now} (target {tick})", flush=True)
                continue

            if now != tick:
                raise RuntimeError(f"World overshot held tick {tick}: {now}")
            paints = []
            while time.monotonic() < deadline:
                paints = painted_at(paint_log, names, tick)
                if paints:
                    break
                time.sleep(0.05)
            before = world.SnapshotRender(byte_arrays=True, timeout=5)
            if not paints or before["tick"] != tick:
                raise RuntimeError(f"World {now}, render {before['tick']}, expected View paints {tick}")
            capture(plasma, views, args.evidence, tick, str(tick))
            after = int(world.SnapshotRender(byte_arrays=True, timeout=5)["tick"])
            if after != tick:
                raise RuntimeError(f"Render advanced during capture: {tick}/{after}")
            clouds = [dict(obj) for obj in before["objects"]
                      if obj["kind"] in ("supernova-remnant", "shock-front")]
            print(*paints, sep="\n", flush=True)
            print(json.dumps(dict(world=now, renderBefore=int(before["tick"]),
                                  renderAfter=after, speed=speed, clouds=clouds)), flush=True)
    finally:
        if args.mode == "parity":
            world.SetCaptureTick(0, timeout=5)


if __name__ == "__main__":
    main()
