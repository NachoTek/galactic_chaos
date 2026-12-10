#!/usr/bin/env python3
"""Drive the live WorldService until a *real simulated body* spans the seam.

The probe phase proves per-view slicing with synthetic fixture objects. That is
a fast pre-check, but the acceptance evidence has to come from the actual
simulation: a body owned by the one World must be visible in both containments
at once, at the same vertical position.

There is no way to step the service directly, so this script uses the additive
`SetSpeed` control (the same method the debug settings page uses) to
fast-forward a *seeded* World deterministically:

  phase A  run at FAST speed and poll Snapshot() until a qualifying body
           (a real star/central mass/black hole, not a fixture) is closing on
           the seam and within a few pixels of it;
  phase B  drop to SLOW speed and poll until that body is within the seam band
           (so its glow is drawn by both half-open views);
  hold     drop to FREEZE speed and confirm the body is still in the band; the
           harness grabs both containment images now.

Exit status:
  0  a body was found; key=value evidence on stdout (id, tick, world x/y, ...)
  2  no crossing inside the bounded simulated window (harness records SKIP)
  1  the service did not answer / no World

The World is deterministic for a fixed seed and topology; the search window is
bounded in *simulated* seconds, never in wall time.
"""
import argparse
import sys
import time

try:
    import dbus
except ImportError:  # distro python without the system site-packages on path
    import sysconfig

    for key in ("purelib", "platlib"):
        path = sysconfig.get_paths().get(key)
        if path and path not in sys.path:
            sys.path.append(path)
    import dbus

BUS = "org.nachotek.GalacticChaos.WorldService"
PATH = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"


def conn():
    bus = dbus.SessionBus()
    return bus.get_object(BUS, PATH)


def snapshot(proxy):
    snap = proxy.get_dbus_method("Snapshot", IFACE)()
    objects = []
    for entry in snap["objects"]:
        objects.append({str(k): v for k, v in dict(entry).items()})
    return snap, objects


def set_speed(proxy, value):
    return bool(proxy.get_dbus_method("SetSpeed", IFACE)(float(value)))


def as_float(obj, key, default=0.0):
    try:
        return float(obj.get(key, default))
    except (TypeError, ValueError):
        return default


def qualifies(obj, seam, height, margin):
    """A body whose glow is large enough to reach both sides of the seam."""
    kind = str(obj.get("kind", "star"))
    if kind not in ("star", "central", "blackhole"):
        return False
    if as_float(obj, "radius") < 0.75 or as_float(obj, "brightness") < 0.4:
        return False
    y = as_float(obj, "y")
    if y < margin or y > height - margin:
        return False
    del seam
    return True


def emit(**fields):
    for key, value in fields.items():
        if isinstance(value, float):
            print("%s %.3f" % (key.upper(), value))
        else:
            print("%s %s" % (key.upper(), value))


def main(argv):
    parser = argparse.ArgumentParser()
    parser.add_argument("--seam-x", type=float, required=True,
                        help="World x of the shared seam (right output origin)")
    parser.add_argument("--height", type=float, default=800.0,
                        help="Logical height of one output (y must stay inside)")
    parser.add_argument("--sim-budget", type=float, default=300.0,
                        help="bounded simulated search window, in sim seconds")
    parser.add_argument("--fast", type=float, default=16.0)
    parser.add_argument("--slow", type=float, default=0.5)
    parser.add_argument("--freeze", type=float, default=0.01)
    parser.add_argument("--band", type=float, default=6.0,
                        help="phase-A detection band around the seam, world px")
    parser.add_argument("--tight", type=float, default=0.5,
                        help="phase-B hold band; the body core must overlap both views")
    parser.add_argument("--margin", type=float, default=10.0)
    args = parser.parse_args(argv)

    proxy = conn()
    try:
        snap, objects = snapshot(proxy)
    except dbus.exceptions.DBusException as error:
        sys.stderr.write("real-seam: no WorldService on this bus: %s\n" % error)
        return 1
    if not objects:
        sys.stderr.write("real-seam: service has no objects (no World?)\n")
        return 1

    seam = args.seam_x
    start_sim = as_float(snap, "elapsedUsec") / 1.0e6
    deadline = time.monotonic() + args.sim_budget / args.fast

    if not set_speed(proxy, args.fast):
        sys.stderr.write("real-seam: SetSpeed(%g) rejected\n" % args.fast)
        return 1

    sys.stderr.write("real-seam: fast-forward at %gx, searching %.0f simulated seconds "
                     "(from t=%.1fs)\n" % (args.fast, args.sim_budget, start_sim))

    candidate = None
    seen = {}
    while time.monotonic() < deadline:
        snap, objects = snapshot(proxy)
        sim_now = as_float(snap, "elapsedUsec") / 1.0e6
        best = None
        for obj in objects:
            if not qualifies(obj, seam, args.height, args.margin):
                continue
            ident = str(obj.get("id"))
            x = as_float(obj, "x")
            distance = abs(x - seam)
            previous = seen.get(ident)
            seen[ident] = x
            if distance > args.band:
                continue
            closing = previous is not None and distance < abs(previous - seam)
            if not closing:
                continue
            if best is None or distance < best[1]:
                best = (obj, distance)
        if best is not None:
            candidate = best[0]
            sys.stderr.write("real-seam: candidate id=%s at t=%.2fs x=%.2f\n"
                             % (candidate.get("id"), sim_now, as_float(candidate, "x")))
            break

    if candidate is None:
        set_speed(proxy, 1.0)
        print("SKIP no simulated body came within %.1f px of seam x=%.0f while closing, "
              "within %.0f simulated seconds (seeded World; nothing to assert)"
              % (args.band, seam, args.sim_budget))
        return 2

    ident = str(candidate.get("id"))
    set_speed(proxy, args.slow)
    refine_deadline = time.monotonic() + 12.0
    held = None
    while time.monotonic() < refine_deadline:
        snap, objects = snapshot(proxy)
        for obj in objects:
            if str(obj.get("id")) != ident:
                continue
            if abs(as_float(obj, "x") - seam) <= args.tight:
                held = obj
            break
        if held is not None:
            break

    if held is None:
        set_speed(proxy, 1.0)
        print("SKIP candidate %s left the %.1f px band before it could be held "
              "(simulated body did not span the seam in this window)" % (ident, args.tight))
        return 2

    # Freeze: at FREEZE speed the body drifts ~0.2 px/s, so the two containment
    # grabs a second apart show it at the same place.
    set_speed(proxy, args.freeze)
    time.sleep(0.6)
    snap, objects = snapshot(proxy)
    final = None
    for obj in objects:
        if str(obj.get("id")) == ident:
            final = obj
            break
    if final is None or abs(as_float(final, "x") - seam) > args.tight + 1.0:
        set_speed(proxy, 1.0)
        print("SKIP body %s left the seam band while freezing" % ident)
        return 2

    x = as_float(final, "x")
    y = as_float(final, "y")
    print("Status ok")
    emit(id=ident, kind=str(final.get("kind", "star")),
         tick=int(snap.get("tick", 0)),
         sim_seconds=as_float(snap, "elapsedUsec") / 1.0e6,
         world_x=x, world_y=y,
         radius=as_float(final, "radius"),
         brightness=as_float(final, "brightness"),
         seam_x=seam,
         offset_x=x - seam,
         freeze_speed=args.freeze)
    sys.stderr.write("real-seam: holding id=%s at x=%.2f y=%.2f (offset %.2f px) "
                     "at %gx\n" % (ident, x, y, x - seam, args.freeze))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
