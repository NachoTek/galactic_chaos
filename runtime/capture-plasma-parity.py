#!/usr/bin/env python3
"""Drive exact-tick and lifecycle visual-parity captures in private Plasma.

The shell harness starts an isolated compositor, plasmashell and the staged
WorldService.  This script only speaks the frozen World1/Plasma D-Bus API: it
holds exact World ticks before grabbing containment images, verifies completed
per-View paints, records compact state receipts, and keeps the start of a late
join deterministic by holding the World at the join tick before selecting the
second output's wallpaper.
"""
from __future__ import annotations

import json
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

import dbus

BUS = "org.nachotek.GalacticChaos.WorldService"
WORLD = "/org/nachotek/GalacticChaos/World"
IFACE = "org.nachotek.GalacticChaos.World1"
CENTRAL_KINDS = ("central", "central-mass", "blackhole", "black-hole")
STAR_IDENTITY_SEEDS = (8, 126)
COMPACT_STAR_ID_FLOOR = 41472


class CaptureError(RuntimeError):
    pass


class Driver:
    def __init__(self, run_dir: Path) -> None:
        self.run_dir = run_dir
        self.plan = json.loads((run_dir / "plan.json").read_text(encoding="utf-8"))
        self.views = list(self.plan["views"])
        self.view_by_id = {view["id"]: view for view in self.views}
        self.names = [view["id"] for view in self.views]
        self.calls_path = run_dir / "calls.tsv"
        self.receipts_path = run_dir / "receipts.jsonl"
        self.times_path = run_dir / "capture-times.txt"
        self.paint_log = run_dir / "plasmashell.log"
        self.service_log = run_dir / "service.log"
        self.calls_path.write_text(
            "phase\tview\tstart_ms\tend_ms\timage\n", encoding="utf-8"
        )
        self.receipts_path.write_text("", encoding="utf-8")

        bus = dbus.SessionBus()
        proxy = bus.get_object(BUS, WORLD)
        self.world = dbus.Interface(proxy, IFACE)
        self.props = dbus.Interface(proxy, dbus.PROPERTIES_IFACE)
        self.plasma = dbus.Interface(
            bus.get_object("org.kde.plasmashell", "/PlasmaShell"),
            "org.kde.PlasmaShell",
        )

    # ---- World state / topology -----------------------------------------
    def property(self, name: str):
        return self.props.Get(IFACE, name, timeout=5)

    def wait_topology(self, timeout: float = 30.0) -> None:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                configured = bool(self.property("topologyConfigured"))
                frame = self.snapshot_render()
            except dbus.DBusException:
                time.sleep(0.1)
                continue
            if configured and frame.get("views"):
                topology = [
                    {
                        "id": str(view.get("id")),
                        "x": float(view.get("x", 0)),
                        "y": float(view.get("y", 0)),
                        "width": float(view.get("w", view.get("width", 0))),
                        "height": float(view.get("h", view.get("height", 0))),
                        "dpr": float(view.get("dpr", 1)),
                    }
                    for view in frame["views"]
                ]
                for view in topology:
                    for key in ("x", "y", "width", "height", "dpr"):
                        if view[key].is_integer():
                            view[key] = int(view[key])
                (self.run_dir / "topology.json").write_text(
                    json.dumps(topology, indent=2) + "\n", encoding="utf-8"
                )
                return
            time.sleep(0.1)
        raise CaptureError("WorldService topology was not configured in time")

    def snapshot_render(self) -> dict:
        return self.world.SnapshotRender(byte_arrays=True, timeout=15)

    def compatibility_snapshot(self) -> dict:
        return self.world.Snapshot(timeout=15)

    def wait_published_tick(self, target: int, timeout: float = 5.0) -> None:
        deadline = time.monotonic() + timeout
        while True:
            tick = int(self.property("tick"))
            if tick == target:
                return
            if tick > target:
                raise CaptureError(
                    f"published tick {tick} passed held tick {target}"
                )
            if time.monotonic() >= deadline:
                raise CaptureError(
                    f"published tick {tick} did not catch up to held {target}"
                )
            time.sleep(0.02)

    def full_star_identity(self, expected_tick: int) -> tuple[int, list[int]]:
        self.wait_published_tick(expected_tick)
        snapshot = self.compatibility_snapshot()
        tick = int(snapshot.get("tick", -1))
        if tick != expected_tick:
            raise CaptureError(
                f"compatibility Snapshot tick {tick} != held {expected_tick}"
            )
        count = 0
        ids = []
        for item in list(snapshot.get("objects") or []):
            if str(item.get("kind", "")) != "star":
                continue
            count += 1
            ident = int(str(item.get("id")))
            if ident > COMPACT_STAR_ID_FLOOR:
                ids.append(ident)
        return count, sorted(set(ids))

    def world_tick(self) -> int:
        return int(self.property("worldTick"))

    def speed(self) -> float:
        return float(self.property("speed"))

    def compact_state(self, phase: str, expected_tick: int | None = None) -> dict:
        frame = self.snapshot_render()
        objects = list(frame.get("objects") or [])
        points = frame.get("starPoints") or b""
        try:
            native_points = len(points) // 24
        except TypeError:
            native_points = int(points.get("size", 0)) // 24
        star_ids = []
        star_extra = 0
        centrals = []
        nebulae = []
        for item in objects:
            kind = str(item.get("kind", ""))
            if kind == "star":
                star_ids.append(int(str(item.get("id"))))
                if not bool(item.get("nativeCore")):
                    star_extra += 1
            elif kind in CENTRAL_KINDS:
                centrals.append({
                    "id": item.get("id"),
                    "kind": kind,
                    "x": float(item.get("x", 0.0)),
                    "y": float(item.get("y", 0.0)),
                    "radius": float(item.get("radius", 0.0)),
                })
            elif kind == "nebula":
                nebulae.append({
                    "id": item.get("id"),
                    "x": float(item.get("x", 0.0)),
                    "y": float(item.get("y", 0.0)),
                    "radius": float(item.get("radius", 0.0)),
                    "brightness": float(item.get("brightness", 0.0)),
                })
        star_count = native_points + star_extra
        if (expected_tick is not None
                and int(self.plan.get("seed", -1)) in STAR_IDENTITY_SEEDS):
            # SnapshotRender omits native-only Stars; the compatibility
            # Snapshot carries the complete published object set.
            star_count, star_ids = self.full_star_identity(expected_tick)
        return {
            "phase": phase,
            "tick": int(frame.get("tick", -1)),
            "elapsedUsec": int(frame.get("elapsedUsec", 0)),
            "starCount": star_count,
            "starIds": sorted(set(star_ids)),
            "centrals": centrals,
            "nebulae": nebulae,
            "wallTimeMs": int(time.time() * 1000),
        }

    def write_receipt(self, receipt: dict) -> None:
        with self.receipts_path.open("a", encoding="utf-8") as out:
            out.write(json.dumps(receipt, separators=(",", ":")) + "\n")
            out.flush()

    def record_state(self, phase: str, expected_tick: int | None = None) -> dict:
        receipt = self.compact_state(phase, expected_tick)
        if (expected_tick is not None
                and int(receipt.get("tick", -1)) != expected_tick):
            raise CaptureError(
                f"receipt {phase} recorded tick {receipt.get('tick')} "
                f"!= held {expected_tick}"
            )
        self.write_receipt(receipt)
        return receipt

    # ---- Paint trace / capture ------------------------------------------
    def paint_latest(self) -> dict[str, tuple[int, int]]:
        latest: dict[str, tuple[int, int]] = {}
        try:
            text = self.paint_log.read_text(encoding="utf-8", errors="replace")
        except FileNotFoundError:
            return latest
        for line in text.splitlines():
            if not line.startswith("galacticchaos.pacing.paint:"):
                continue
            fields = line.split()
            if len(fields) < 5:
                continue
            name, tick, quality = fields[2], int(fields[3]), int(fields[4])
            latest[name] = (tick, quality)
        return latest

    def wait_paints(self, target_tick: int, names=None, *,
                    after_ms: int | None = None,
                    timeout: float = 120.0) -> None:
        names = list(names or self.names)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            lines = self.paint_log.read_text(
                encoding="utf-8", errors="replace"
            ).splitlines()
            latest = {}
            for line in lines:
                if not line.startswith("galacticchaos.pacing.paint:"):
                    continue
                fields = line.split()
                if len(fields) < 5:
                    continue
                name = fields[2]
                tick = int(fields[3])
                time_ms = int(fields[1])
                if name in latest:
                    if time_ms >= latest[name][0]:
                        latest[name] = (time_ms, tick)
                else:
                    latest[name] = (time_ms, tick)
            if all(
                name in latest
                and latest[name][1] == target_tick
                and (after_ms is None or latest[name][0] >= after_ms)
                for name in names
            ):
                return
            time.sleep(0.03)
        raise CaptureError(
            f"Views {names} did not complete a paint of tick {target_tick} "
            f"(latest {self.paint_latest()})"
        )

    def capture(self, label: str, views=None) -> None:
        views = views or self.views
        for view in views:
            name = view["id"]
            path = self.run_dir / f"{label}-{name}.png"
            path.unlink(missing_ok=True)
            start = int(time.time() * 1000)
            grabbed = self.plasma.grabContainmentImage(
                name, int(round(view["width"])), int(round(view["height"])),
                str(path), timeout=10,
            )
            end = int(time.time() * 1000)
            if not grabbed or not path.is_file() or path.stat().st_size == 0:
                raise CaptureError(f"could not capture {label} {name}")
            with self.calls_path.open("a", encoding="utf-8") as out:
                out.write(
                    f"{label}\t{name}\t{start}\t{end}\t{path.name}\n"
                )
                out.flush()
            with self.times_path.open("a", encoding="utf-8") as out:
                out.write(
                    f"{datetime.now(timezone.utc).isoformat()} {label} "
                    f"{name} {self.snapshot_render().get('tick')}\n"
                )

    # ---- Tick holding ----------------------------------------------------
    def arm_tick(self, target: int, timeout: float = 600.0) -> None:
        deadline = time.monotonic() + timeout
        while True:
            if self.world.SetCaptureTick(int(target), timeout=5):
                break
            now = self.world_tick()
            if now >= target:
                raise CaptureError(
                    f"capture tick {target} rejected at World tick {now}"
                )
            if time.monotonic() >= deadline:
                raise CaptureError(f"timed out arming capture tick {target}")
            time.sleep(0.02)

    def wait_world_tick(self, target: int, timeout: float = 900.0) -> None:
        deadline = time.monotonic() + timeout
        while True:
            now = self.world_tick()
            if now >= target:
                if now != target:
                    raise CaptureError(
                        f"World overshot held tick {target}: now {now}"
                    )
                return
            if time.monotonic() >= deadline:
                raise CaptureError(
                    f"timed out waiting for World tick {target} (at {now})"
                )
            time.sleep(0.02)

    def wait_render_tick(self, target: int, timeout: float = 30.0) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            frame = self.snapshot_render()
            if int(frame.get("tick", -1)) == target:
                return frame
            time.sleep(0.02)
        frame = self.snapshot_render()
        raise CaptureError(
            f"render tick stalled at {frame.get('tick')} waiting for {target}"
        )

    def hold_and_wait(self, target: int, names=None,
                      timeout: float = 900.0) -> None:
        self.arm_tick(target, timeout=timeout)
        self.wait_world_tick(target, timeout=timeout)
        self.wait_paints(target, names)
        self.wait_render_tick(target)

    def release(self) -> None:
        self.world.SetCaptureTick(0, timeout=5)

    # ---- Modes -----------------------------------------------------------
    def run_held(self) -> None:
        ticks = sorted(int(tick) for tick in self.plan.get("ticks", []))
        for tick in ticks:
            self.hold_and_wait(tick)
            if abs(self.speed() - 1.0) > 1e-6:
                raise CaptureError(f"unexpected playback speed {self.speed()}")
            before = self.snapshot_render()
            if int(before.get("tick", -1)) != tick:
                raise CaptureError(
                    f"render tick {before.get('tick')} != held {tick}"
                )
            self.capture(str(tick))
            after = self.snapshot_render()
            if int(after.get("tick", -1)) != tick:
                raise CaptureError(
                    f"render tick advanced during capture {tick}: "
                    f"{after.get('tick')}"
                )
            self.record_state(str(tick), tick)
        for tick in sorted(int(value)
                           for value in self.plan.get("extra_state_ticks", [])):
            self.arm_tick(tick)
            self.wait_world_tick(tick)
            self.wait_render_tick(tick)
            self.record_state(f"state-{tick}", tick)

    def select_second_view(self) -> int:
        script = (
            "desktops().filter(d => d.screen === 1).forEach("
            "d => d.wallpaperPlugin = 'org.nachotek.galactic-chaos'); "
            "print('selected')"
        )
        selected_ms = int(time.time() * 1000)
        self.plasma.evaluateScript(script, timeout=10)
        return selected_ms

    def cycle_at(self, tick: int, timeout: float = 5.0) -> tuple[int, float]:
        deadline = time.monotonic() + timeout
        while True:
            if self.service_log.is_file():
                row = None
                for line in self.service_log.read_text(
                        encoding="utf-8", errors="replace").splitlines():
                    if not line.startswith("galacticchaos.visual.cycle:"):
                        continue
                    fields = line.split(": ", 1)[1].split()
                    if len(fields) != 3:
                        continue
                    if int(fields[0]) == tick:
                        row = (int(fields[1]), float(fields[2]))
                if row is not None:
                    return row
            if time.monotonic() >= deadline:
                raise CaptureError(f"missing Cycle trace at held tick {tick}")
            time.sleep(0.01)

    def run_lifecycle(self) -> None:
        views = self.views
        if len(views) != 2:
            raise CaptureError("lifecycle mode needs two Views")
        big_bang_tick = int(self.plan.get("big_bang_tick", 120))
        late_tick = int(self.plan.get("late_join_tick", 600))
        offsets = sorted(int(value) for value in
                         self.plan.get("restart_offsets", [24, 120, 360]))
        try:
            # Fresh Big Bang: hold tick 120 before either View has another frame.
            self.hold_and_wait(big_bang_tick, [views[0]["id"]])
            self.capture("big-bang", [views[0]])
            self.record_state("big-bang", big_bang_tick)

            # Chain directly to the exact late-join tick while still held; never
            # release into live playback where the World can race past 600.
            self.arm_tick(late_tick)
            self.wait_world_tick(late_tick)
            self.wait_render_tick(late_tick)
            selected_ms = self.select_second_view()
            self.wait_paints(late_tick, [views[1]["id"]], after_ms=selected_ms)
            self.wait_paints(late_tick, [views[0]["id"]])
            self.capture("late-join")
            self.record_state("late-join", late_tick)

            # Chain held probes through collapse until the authoritative Cycle
            # trace reports Cycle 1, then recover the exact restart tick from
            # its age.  Probe steps stay below the earliest capture offset.
            probe = max(1200, late_tick + 12)
            self.hold_and_wait(probe)
            while True:
                cycle, age = self.cycle_at(probe)
                if cycle >= 1:
                    break
                probe += 12
                self.hold_and_wait(probe)
            if cycle != 1:
                raise CaptureError(
                    f"first restart reported Cycle {cycle} at tick {probe}"
                )
            restart = probe - int(round(age * 120.0))
            current = self.world_tick()
            for offset in offsets:
                target = restart + offset
                if target <= current:
                    raise CaptureError(
                        f"restart-{offset} target tick {target} is not ahead "
                        f"of World tick {current}"
                    )
                phase = f"restart-{offset}"
                self.hold_and_wait(target)
                self.capture(phase)
                self.record_state(phase, target)
                current = target
        finally:
            self.release()

    def run_seam_motion(self) -> None:
        views = self.views
        if len(views) != 2:
            raise CaptureError("seam-motion mode needs two Views")
        seam_tick = int(self.plan.get("seam_tick", 450))
        motion_tick = int(self.plan.get("motion_tick", 570))
        delay = float(self.plan.get("decorative_delay", 4.0))
        try:
            self.hold_and_wait(seam_tick)
            self.capture("seam-before")
            self.record_state("seam-before", seam_tick)
            time.sleep(max(0.0, delay))
            self.capture("seam-decorative")
            self.record_state("seam-decorative", seam_tick)
            self.arm_tick(motion_tick)
            self.wait_world_tick(motion_tick)
            self.wait_paints(motion_tick)
            self.wait_render_tick(motion_tick)
            self.capture("seam-after")
            self.record_state("seam-after", motion_tick)
        finally:
            self.release()


def main(argv: list[str]) -> int:
    if len(argv) != 1:
        print("usage: capture-plasma-parity.py RUN_DIR", file=sys.stderr)
        return 2
    run_dir = Path(argv[0])
    driver = Driver(run_dir)
    driver.wait_topology()
    mode = driver.plan.get("mode")
    print(f"capture mode={mode} seed={driver.plan.get('seed')} "
          f"views={len(driver.views)}", flush=True)
    if mode == "held":
        driver.run_held()
    elif mode == "lifecycle":
        driver.run_lifecycle()
    elif mode == "seam-motion":
        driver.run_seam_motion()
    else:
        raise CaptureError(f"unknown capture mode {mode!r}")
    print("capture complete", flush=True)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv[1:]))
    except (CaptureError, dbus.DBusException) as exc:
        print(f"capture failed: {exc}", file=sys.stderr)
        raise SystemExit(1)
