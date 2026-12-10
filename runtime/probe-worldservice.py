#!/usr/bin/env python3
"""Deterministic World1 probe service for the nested Plasma slicing check.

The real `galactic-chaos-worldservice` owns a live simulation whose object
positions are not controlled by the harness. To prove that each wallpaper
containment renders *only its own half-open slice* of the one World, the
harness needs objects at known World coordinates: one on each side of the
output seam and one straddling it.

This script speaks the same frozen v1 protocol (`Snapshot`, `QueryDelta`,
`SetSpeed`, the `speed` property and the `Delta` signal) on the same bus name /
path / interface, but publishes a fixed object set. It is a test fixture, not
the production service; the harness only uses it for the image-coverage check.
"""
import sys

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

BUS = "org.nachotek.GalacticChaos.WorldService"
PATH = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"

# Probe objects in signed logical World coordinates. The default nested layout
# is two 1280x800 outputs at (0,0) and (1280,0), so the seam is world x=1280.
#   left  (red)   x=300  -> only the left containment
#   left2 (red)   x=900, y=650
#   right (green) x=2260 -> only the right containment
#   right2(green) x=1900, y=650
#   seam  (white) x=1280, radius 40 -> straddles the seam, visible on both
PROBES = [
    # id, kind, x, y, radius, brightness, r, g, b
    ("probe-left", "star", 300.0, 300.0, 14.0, 1.0, 1.0, 0.12, 0.12),
    ("probe-left2", "star", 900.0, 650.0, 14.0, 1.0, 1.0, 0.12, 0.12),
    ("probe-right", "star", 2260.0, 300.0, 14.0, 1.0, 0.12, 1.0, 0.12),
    ("probe-right2", "star", 1900.0, 650.0, 14.0, 1.0, 0.12, 1.0, 0.12),
    ("probe-seam", "star", 1280.0, 300.0, 60.0, 1.0, 1.0, 1.0, 1.0),
]


def object_dict(spec):
    ident, kind, x, y, radius, brightness, r, g, b = spec
    return dbus.Dictionary(
        {
            "id": dbus.String(ident),
            "kind": dbus.String(kind),
            "x": dbus.Double(x),
            "y": dbus.Double(y),
            "radius": dbus.Double(radius),
            "brightness": dbus.Double(brightness),
            "r": dbus.Double(r),
            "g": dbus.Double(g),
            "b": dbus.Double(b),
        },
        signature="sv",
    )


class ProbeWorld(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, PATH)
        self.speed = 1.0
        self.tick = 1
        self.objects = [object_dict(spec) for spec in PROBES]

    def _snapshot(self):
        return dbus.Dictionary(
            {
                "tick": dbus.UInt64(self.tick),
                "elapsedUsec": dbus.UInt64(1000000 * self.tick),
                "revision": dbus.UInt32(1),
                "objects": dbus.Array(self.objects, signature="v"),
            },
            signature="sv",
        )

    @dbus.service.method(IFACE, in_signature="", out_signature="a{sv}")
    def Snapshot(self):
        return self._snapshot()

    @dbus.service.method(IFACE, in_signature="t", out_signature="a{sv}")
    def QueryDelta(self, since_tick):
        return dbus.Dictionary(
            {
                "fromTick": dbus.UInt64(self.tick),
                "toTick": dbus.UInt64(self.tick),
                "deltas": dbus.Array([], signature="v"),
            },
            signature="sv",
        )

    @dbus.service.method(IFACE, in_signature="d", out_signature="b")
    def SetSpeed(self, speed):
        self.speed = float(speed)
        return True

    @dbus.service.method(
        dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v"
    )
    def Get(self, interface, prop):
        if interface not in (IFACE, dbus.PROPERTIES_IFACE):
            raise dbus.exceptions.DBusException(
                "unknown interface", name="org.freedesktop.DBus.Error.UnknownInterface"
            )
        if prop == "speed":
            return dbus.Double(self.speed)
        if prop == "tick":
            return dbus.UInt64(self.tick)
        if prop == "elapsedUsec":
            return dbus.UInt64(1000000 * self.tick)
        if prop == "revision":
            return dbus.UInt32(1)
        raise dbus.exceptions.DBusException(
            "unknown property %s" % prop,
            name="org.freedesktop.DBus.Error.UnknownProperty",
        )

    @dbus.service.method(
        dbus.PROPERTIES_IFACE, in_signature="s", out_signature="a{sv}"
    )
    def GetAll(self, interface):
        if interface not in (IFACE, dbus.PROPERTIES_IFACE):
            raise dbus.exceptions.DBusException(
                "unknown interface", name="org.freedesktop.DBus.Error.UnknownInterface"
            )
        return dbus.Dictionary(
            {
                "speed": dbus.Double(self.speed),
                "tick": dbus.UInt64(self.tick),
                "elapsedUsec": dbus.UInt64(1000000 * self.tick),
                "revision": dbus.UInt32(1),
            },
            signature="sv",
        )

    @dbus.service.signal(IFACE, signature="ttaa{sv}")
    def Delta(self, tick, elapsed_usec, changes):
        pass


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    # Keep the BusName alive: a dropped reference releases the well-known name.
    global _NAME
    _NAME = dbus.service.BusName(BUS, bus)
    ProbeWorld(bus)
    sys.stderr.write(
        "probe-worldservice: publish %d fixed probe objects, seam x=1280\n"
        % len(PROBES)
    )
    sys.stderr.flush()
    GLib.MainLoop().run()


if __name__ == "__main__":
    main()
