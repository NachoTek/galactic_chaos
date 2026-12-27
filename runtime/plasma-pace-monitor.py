#!/usr/bin/env python3
"""Sample service CPU, clock mapping and public World1 diagnostics.

Runs inside the disposable nested Plasma session started by
runtime/measure-plasma-pace.sh. Process CPU is read directly from
/proc/<pid>/stat, which includes exited threads (summing /proc/<pid>/task can
decrease when encoder threads exit). An asynchronous Properties.GetAll
captures the public additive diagnostics
(worldTick/worldElapsedUsec) alongside the published tick/elapsedUsec. All
analysis timestamps use Linux CLOCK_MONOTONIC explicitly (paired with wall
milliseconds for human reference only), matching the service traces and
measurement window endpoints.
"""
from __future__ import annotations

import argparse
import json
import os
import signal
import sys
import time

try:
    import dbus
    import dbus.mainloop.glib
    from gi.repository import GLib
except ImportError:  # distro site-packages is outside the default path
    version = f"python{sys.version_info.major}.{sys.version_info.minor}"
    sys.path.insert(0, f"/usr/lib/{version}/site-packages")
    import dbus
    import dbus.mainloop.glib
    from gi.repository import GLib

SERVICE = "org.nachotek.GalacticChaos.WorldService"
PATH = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"
CLK_TCK = os.sysconf("SC_CLK_TCK")
MONO_CLOCK = time.CLOCK_MONOTONIC


def mono_ns() -> int:
    return time.clock_gettime_ns(MONO_CLOCK)


def cpu_usec(pid: int) -> int | None:
    try:
        line = open(f"/proc/{pid}/stat", "r", encoding="utf-8").read()
    except OSError:
        return None
    end = line.rfind(")")
    if end < 0:
        return None
    fields = line[end + 2 :].split()
    if len(fields) < 13:
        return None
    try:
        total_ticks = int(fields[11]) + int(fields[12])
    except ValueError:
        return None
    return int(total_ticks * 1_000_000 / CLK_TCK)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True)
    parser.add_argument("--pid", type=int, required=True)
    parser.add_argument("--interval", type=float, default=0.1)
    parser.add_argument("--props-interval", type=float, default=0.2)
    args = parser.parse_args()

    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    obj = bus.get_object(SERVICE, PATH)
    props = dbus.Interface(obj, "org.freedesktop.DBus.Properties")
    loop = GLib.MainLoop()
    out = open(args.output, "w", encoding="utf-8", buffering=1)
    pending = {"call": False}
    state = {"stop": False}

    def write(item):
        out.write(json.dumps(item, sort_keys=True) + "\n")

    write({"kind": "clock", "mono_clock": "CLOCK_MONOTONIC"})

    def on_cpu():
        if state["stop"]:
            loop.quit()
            return False
        write(
            {
                "kind": "cpu",
                "mono_ns": mono_ns(),
                "wall_ms": time.time_ns() // 1_000_000,
                "pid": args.pid,
                "cpu_usec": cpu_usec(args.pid),
            }
        )
        return True

    def on_props_reply(values):
        pending["call"] = False
        item = {
            "kind": "props",
            "mono_ns": mono_ns(),
            "wall_ms": time.time_ns() // 1_000_000,
            "request_mono_ns": pending.get("sent_ns"),
        }
        try:
            item["speed"] = float(values["speed"])
            for key in ("tick", "elapsedUsec", "worldTick", "worldElapsedUsec"):
                item[key] = int(values[key])
        except Exception as exc:  # keep CPU sampling alive
            item["error"] = str(exc)
        write(item)

    def on_props_error(error):
        pending["call"] = False
        write(
            {
                "kind": "props",
                "mono_ns": mono_ns(),
                "wall_ms": time.time_ns() // 1_000_000,
                "request_mono_ns": pending.get("sent_ns"),
                "error": str(error),
            }
        )

    def request_props():
        if state["stop"]:
            return False
        # Do not queue a pile of calls behind a CPU-bound main thread; allow
        # one in flight, re-request after it completes or times out.
        now = mono_ns()
        if pending["call"] and now - pending.get("sent_ns", now) < 3_000_000_000:
            return True
        pending["call"] = True
        pending["sent_ns"] = now
        try:
            props.GetAll(
                IFACE,
                timeout=5.0,
                reply_handler=on_props_reply,
                error_handler=on_props_error,
            )
        except Exception as exc:
            pending["call"] = False
            write(
                {
                    "kind": "props",
                    "mono_ns": mono_ns(),
                    "wall_ms": time.time_ns() // 1_000_000,
                    "error": str(exc),
                }
            )
        return True

    def stop(_signum, _frame):
        state["stop"] = True
        GLib.idle_add(loop.quit)

    signal.signal(signal.SIGTERM, stop)
    signal.signal(signal.SIGINT, stop)
    GLib.timeout_add(int(args.interval * 1000), on_cpu)
    GLib.timeout_add(int(args.props_interval * 1000), request_props)
    try:
        loop.run()
    finally:
        out.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
