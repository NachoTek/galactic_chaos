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
import argparse
import json
import os
import struct

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

BUS = "org.nachotek.GalacticChaos.WorldService"
PATH = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"

def probe_layout(topology):
    left, right = sorted(topology, key=lambda view: view["x"])
    seam = right["x"]
    top = max(left["y"], right["y"])
    bottom = min(view["y"] + view["height"] for view in (left, right))
    if left["x"] + left["width"] != seam or bottom - top < 240:
        raise ValueError("slicing probes need two horizontally adjacent Views")
    marker_y = top + (bottom - top) * 0.375
    probes = []
    for view, side, colour in ((left, "left", "red"), (right, "right", "green")):
        for suffix, fx, fy in (("", 0.25, 0.375), ("2", 0.7, 0.8125)):
            probes.append(dict(id=f"probe-{side}{suffix}", view=view["id"],
                               x=view["x"] + fx * view["width"],
                               y=view["y"] + fy * view["height"], colour=colour))
    return dict(views=[left, right], probes=probes, marker=dict(x=seam, y=marker_y))


def probe_objects(layout, misposition):
    colours = {"red": (1, 0.12, 0.12), "green": (0.12, 1, 0.12)}
    for probe in layout["probes"]:
        x = probe["x"]
        if misposition and probe["id"] == "probe-right2":
            x = layout["marker"]["x"] - 100
        yield object_dict((probe["id"], "star", x, probe["y"], 14, 1,
                           *colours[probe["colour"]]))
    marker = layout["marker"]
    yield object_dict(("probe-seam", "star", marker["x"], marker["y"], 60, 1, 1, 1, 1))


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
    def __init__(self, bus, objects=()):
        super().__init__(bus, PATH)
        self.speed = 1.0
        self.tick = 1
        self.objects = list(objects)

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


class DenseSeamWorld(ProbeWorld):
    """A held native Star and diffuse halo in a signed, mixed-DPR layout."""

    # x=800 is the seam and x=1404 is in the gap before Virtual-2.
    positions = {"before": (748, 160), "during": (802, 160), "after": (852, 160),
                 "gap": (1404, 160), "negative": (-4, 160)}

    def __init__(self, bus):
        super().__init__(bus)
        self.points = dbus.ByteArray(b"")

    @dbus.service.method(IFACE, in_signature="", out_signature="a{sv}")
    def SnapshotRender(self):
        snapshot = self._snapshot()
        snapshot["nativeStars"] = dbus.Boolean(True)
        snapshot["starPoints"] = self.points
        return snapshot

    @dbus.service.method(IFACE, in_signature="av", out_signature="b")
    def SetTopology(self, outputs):
        return True

    @dbus.service.method(IFACE, in_signature="s", out_signature="t")
    def HoldFrame(self, stage):
        x, y = self.positions[stage]
        # Only the point batch draws the Star. The Canvas object supplies its
        # diffuse halo without drawing a second Star at the tracked position.
        star = object_dict(("tracked-star", "halo", x, y, 1, 1, 1, 0, 1))
        star.update(diffuseRadius=dbus.Double(36), diffuseR=dbus.Double(0),
                    diffuseG=dbus.Double(1), diffuseB=dbus.Double(0))
        self.objects = [star]
        # Match the 24-byte gc::StarPoint payload from src/render/starpoints.h.
        self.points = dbus.ByteArray(struct.pack("=ddBBBBI", x, y, 173, 0, 173, 173, 0))
        self.tick += 1
        print(f"{stage} tick={self.tick} id=tracked-star x={x} y={y} halo=36", flush=True)
        self.RenderFrame(self.tick, 1000000 * self.tick, self.points, self.objects)
        return self.tick

    @dbus.service.signal(IFACE, signature="ttayav")
    def RenderFrame(self, tick, elapsed_usec, points, objects):
        pass

    @dbus.service.method(IFACE, in_signature="", out_signature="")
    def SendFdBurst(self):
        # Every update is complete, but only tick 4 should reach the View.
        # Different positions distinguish both halves of each payload.
        for tick, x in ((2, 160), (4, 320), (3, 480)):
            point = struct.pack("=ddBBBBf", x, 160, 240, 0, 240, 255, 0)
            objects = [object_dict(
                (f"burst-{tick}", "star", x, 240, 16, 1, 0, 1, 0)
            )]
            scene = json.dumps(objects).encode()
            fd = os.memfd_create("gc-fd-burst")
            try:
                os.write(fd, point)
                self.RenderFrameFd(tick, tick * 8333, dbus.types.UnixFd(fd),
                                   dbus.ByteArray(scene))
            finally:
                os.close(fd)
            if tick > self.tick:
                self.tick = tick
                self.objects = objects
                self.points = dbus.ByteArray(point)

    @dbus.service.signal(IFACE, signature="tthay")
    def RenderFrameFd(self, tick, elapsed_usec, points, scene_json):
        pass


def main():
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--topology", type=argparse.FileType())
    mode.add_argument("--dense-seam", action="store_true")
    parser.add_argument("--layout-out", type=argparse.FileType("w"))
    parser.add_argument("--misposition", action="store_true")
    args = parser.parse_args()
    if args.topology is not None:
        layout = probe_layout(json.load(args.topology))
        if args.layout_out:
            json.dump(layout, args.layout_out, indent=2)
            args.layout_out.close()

    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    # Keep the BusName alive: a dropped reference releases the well-known name.
    global _NAME
    _NAME = dbus.service.BusName(BUS, bus)
    if args.dense_seam:
        world = DenseSeamWorld(bus)
        print("probe-worldservice: ready for held dense seam frames", flush=True)
    else:
        world = ProbeWorld(bus, probe_objects(layout, args.misposition))
        for obj in world.objects:
            print(f"{obj['id']}: x={obj['x']} y={obj['y']}", flush=True)
    GLib.MainLoop().run()


if __name__ == "__main__":
    main()
