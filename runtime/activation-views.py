#!/usr/bin/env python3
"""Read the live WorldService Snapshot and print its configured World extent.

Used by runtime/nested-plasma-check.sh's activation phase: the service was
started by D-Bus activation (no argv/env), so the only way it has a World is if
the wallpaper client published the real output set. We print the union bounds
and each view so the harness can compare them with the nested compositor's
own output probe.
"""
import sys

import dbus

BUS = "org.nachotek.GalacticChaos.WorldService"
PATH = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"


def main():
    bus = dbus.SessionBus()
    obj = bus.get_object(BUS, PATH)
    snapshot = obj.get_dbus_method("Snapshot", IFACE)()
    views = [dict(v) for v in snapshot["views"]]
    configured = bool(snapshot.get("topologyConfigured", False))
    print("CONFIGURED %d" % configured)
    print("COUNT %d" % len(views))
    if not views:
        print("BOUNDS 0 0 0 0")
        return 0
    xs = [float(v["x"]) for v in views]
    ys = [float(v["y"]) for v in views]
    rights = [float(v["x"]) + float(v["w"]) for v in views]
    bottoms = [float(v["y"]) + float(v["h"]) for v in views]
    print("BOUNDS %.0f %.0f %.0f %.0f" % (min(xs), min(ys), max(rights), max(bottoms)))
    for view in sorted(views, key=lambda v: (float(v["x"]), str(v["id"]))):
        print("VIEW %s %.0f %.0f %.0f %.0f %.3f" % (
            view["id"], float(view["x"]), float(view["y"]),
            float(view["w"]), float(view["h"]), float(view.get("dpr", 1.0))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
