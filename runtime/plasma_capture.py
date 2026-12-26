"""Capture Plasma containment images after verifying per-View paint ticks."""
from datetime import datetime, timezone
import time

def capture(plasma, views, evidence, tick, label):
    for view in views:
        name = view["id"]
        path = evidence / f"{label}-{name}.png"
        path.unlink(missing_ok=True)
        grabbed = plasma.grabContainmentImage(name, view["width"], view["height"], str(path),
                                               timeout=3)
        if not grabbed or not path.is_file():
            raise RuntimeError(f"could not capture {name}")
        with (evidence / "capture-times.txt").open("a") as log:
            print(datetime.now(timezone.utc).isoformat(), label, name, tick, file=log)


def painted_at(log, names, tick):
    painted = {}
    for line in log.read_text(errors="replace").splitlines():
        if line.startswith("galacticchaos.pacing.paint:"):
            _, _, name, actual_tick, _ = line.split()
            painted[name] = (int(actual_tick), line)
    if all(name in painted and painted[name][0] == tick for name in names):
        return [painted[name][1] for name in names]
    return []


def wait_for_paints(log, views, tick, deadline):
    names = [view["id"] for view in views]
    while time.monotonic() < deadline:
        paints = painted_at(log, names, tick)
        if paints:
            return paints
        time.sleep(0.05)
    return []
