"""Installed-Plasma visual parity capture/check contracts.

These tests stay at two lightweight boundaries: the opt-in capture command
line and the evidence checker that consumes staged Plasma output plus Viewer
reference PNGs.  They build synthetic evidence trees under a temporary
directory, so they do not install, start Plasma, or use a GPU.
"""
from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / "runtime" / "plasma-visual-parity.sh"
CAPTURE = ROOT / "runtime" / "capture-plasma-parity.py"
CHECKER = ROOT / "runtime" / "check-plasma-parity.py"

STARTUP = (
    "worldservice: topology=deferred to first client (SetTopology) outputs=[] "
    "seed={seed} publish_hz=5.00 render_hz=36.00 log_ticks=4 speed=1.00x "
    "scene=survey density=1200\n"
)
RENDERER = (
    "qt.rhi.general: OpenGL VENDOR: NVIDIA Corporation "
    "RENDERER: NVIDIA GeForce RTX 3070/PCIe/SSE2 "
    "VERSION: OpenGL ES 3.2 NVIDIA 620.85.02\n"
)

FAKE_DBUS = """\
import json
import os
import time
from pathlib import Path


class DBusException(Exception):
    pass


PROPERTIES_IFACE = "org.freedesktop.DBus.Properties"
RUN_DIR = Path(os.environ["GC_FAKE_CAPTURE_RUN"])
LOG_PATH = Path(os.environ["GC_FAKE_CAPTURE_LOG"])
PLAN = json.loads((RUN_DIR / "plan.json").read_text(encoding="utf-8"))
VIEWS = list(PLAN["views"])
MODE = PLAN["mode"]
SEED = int(PLAN["seed"])
LIVE_STEP = int(os.environ.get("GC_FAKE_LIVE_STEP", "175"))
RESTART_TICK = int(os.environ.get("GC_FAKE_RESTART_TICK", "1483"))
PUBLISH_LAG = int(os.environ.get("GC_FAKE_PUBLISH_LAG", "0"))
SERVICE_LOG = RUN_DIR / "service.log"
PAINT_LOG = RUN_DIR / "plasmashell.log"
VIEW_MAP = [
    {
        "id": item["id"],
        "x": item["x"],
        "y": item["y"],
        "w": item["width"],
        "h": item["height"],
        "dpr": item.get("dpr", 1),
    }
    for item in VIEWS
]
STATE = {
    "world_tick": 0,
    "render_tick": 0,
    "capture_tick": 0,
    "active": [VIEWS[0]["id"]] if MODE == "lifecycle" else [v["id"] for v in VIEWS],
    "published_tick": 0,
    "pending_publish_tick": 0,
    "publish_polls": 0,
}


def wall_ms():
    return int(time.time() * 1000)


def log_line(parts):
    with LOG_PATH.open("a", encoding="utf-8") as out:
        out.write("\\t".join(str(part) for part in parts) + "\\n")


def full_star_ids(tick):
    if SEED == 8:
        ids = [11, 41472, 41479]
        for first_tick, last_tick, ident in (
            (3387, 3466, 41485), (3568, 3879, 41486),
            (3748, 10**9, 41487),
        ):
            if first_tick <= tick < last_tick:
                ids.append(ident)
        # Star 41488 forms and is consumed at Tick 3928, so it is never in
        # the displayed post-tick membership.
        return ids
    if SEED == 126:
        return [100, 41478, 41479]
    return [11, 41473]


def cycle_info(tick):
    if tick >= RESTART_TICK and MODE == "lifecycle":
        return 1, (tick - RESTART_TICK) / 120.0
    if MODE == "lifecycle" and tick >= 521:
        return 0, 4.341667
    return 0, tick / 120.0


def write_paint(name, tick):
    with PAINT_LOG.open("a", encoding="utf-8") as out:
        out.write(
            f"galacticchaos.pacing.paint: {wall_ms()} {name} {tick} 0\\n"
        )


def record_hold(tick):
    STATE["render_tick"] = tick
    cycle, age = cycle_info(tick)
    with SERVICE_LOG.open("a", encoding="utf-8") as out:
        out.write(
            f"galacticchaos.pacing.publish: {wall_ms()} {tick} "
            f"{tick * 8333} 100 5 0\\n"
        )
        out.write(
            f"galacticchaos.visual.cycle: {tick} {cycle} {age:.6f}\\n"
        )
    for name in list(STATE["active"]):
        write_paint(name, tick)
    STATE["pending_publish_tick"] = tick
    if PUBLISH_LAG <= 0:
        STATE["published_tick"] = tick
    else:
        STATE["publish_polls"] = 0


def render_objects(tick):
    objects = [{
        "id": "900", "kind": "central", "x": 100.0, "y": 100.0, "radius": 5.0,
    }]
    if SEED == 8 and tick >= 3748:
        objects.append({
            "id": "41487", "kind": "star", "nativeCore": True,
            "x": 10.0, "y": 20.0, "radius": 1.0,
        })
    elif SEED == 126:
        objects.append({
            "id": "41479", "kind": "star", "nativeCore": True,
            "x": 10.0, "y": 20.0, "radius": 1.0,
        })
    return objects


def snapshot_objects(tick):
    return [{
        "id": str(ident),
        "kind": "star",
        "x": 10.0,
        "y": 20.0,
        "radius": 1.0,
        "brightness": 1.0,
        "r": 1.0,
        "g": 1.0,
        "b": 1.0,
    } for ident in full_star_ids(tick)]


class WorldObject:
    def SnapshotRender(self, byte_arrays=False, timeout=None):
        return {
            "tick": STATE["render_tick"],
            "elapsedUsec": STATE["render_tick"] * 8333,
            "objects": render_objects(STATE["render_tick"]),
            "starPoints": b"\\0" * (24 * 2),
            "views": VIEW_MAP,
            "topologyConfigured": True,
        }

    def Snapshot(self, timeout=None):
        tick = STATE["published_tick"]
        return {
            "tick": tick,
            "elapsedUsec": tick * 8333,
            "objects": snapshot_objects(tick),
            "views": VIEW_MAP,
        }

    def SetCaptureTick(self, tick, timeout=None):
        tick = int(tick)
        if STATE["capture_tick"] == 0 and STATE["world_tick"] > 0 and tick != 0:
            STATE["world_tick"] += LIVE_STEP
        ok = not (tick != 0 and tick <= STATE["world_tick"])
        log_line(("set", tick, STATE["world_tick"], int(ok)))
        if ok:
            STATE["capture_tick"] = tick
        return ok

    def Get(self, interface, prop, timeout=None):
        if prop == "topologyConfigured":
            return True
        if prop == "speed":
            return 1.0
        if prop == "tick":
            if STATE["published_tick"] < STATE["pending_publish_tick"]:
                if STATE["publish_polls"] < PUBLISH_LAG:
                    STATE["publish_polls"] += 1
                else:
                    STATE["published_tick"] = STATE["pending_publish_tick"]
            return STATE["published_tick"]
        if prop == "worldTick":
            if STATE["capture_tick"] == 0:
                STATE["world_tick"] += LIVE_STEP
            elif STATE["world_tick"] < STATE["capture_tick"]:
                STATE["world_tick"] = STATE["capture_tick"]
                record_hold(STATE["world_tick"])
            return STATE["world_tick"]
        raise DBusException(f"unknown property {prop}")


class PlasmaObject:
    def evaluateScript(self, script, timeout=None):
        if "d.screen === 1" in script:
            second = VIEWS[1]["id"]
            if second not in STATE["active"]:
                STATE["active"].append(second)
            write_paint(second, STATE["render_tick"])
            log_line(("select", STATE["render_tick"]))
        return True

    def grabContainmentImage(self, name, width, height, path, timeout=None):
        Path(path).write_bytes(b"\\x89PNG\\r\\n\\x1a\\nfake")
        return True


WORLD = WorldObject()
PLASMA = PlasmaObject()


class Proxy:
    def __init__(self, target):
        self._target = target

    def __getattr__(self, name):
        return getattr(self._target, name)


class SessionBus:
    def get_object(self, bus_name, path):
        if bus_name == "org.nachotek.GalacticChaos.WorldService":
            return Proxy(WORLD)
        return Proxy(PLASMA)


def Interface(obj, interface):
    return obj


def SessionBusFactory():
    return SessionBus()
"""


def pattern(seed: int, size=(1920, 1080)) -> Image.Image:
    arr = np.random.default_rng(seed).integers(0, 256, (68, 120, 3), dtype=np.uint8)
    return Image.fromarray(arr).resize(size, Image.Resampling.NEAREST)


def write_png(path: Path, seed: int, size=(1920, 1080)) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    pattern(seed, size).save(path)


def view(index: int) -> dict:
    return {"id": f"Virtual-{index}", "x": index * 1920, "y": 0,
            "width": 1920, "height": 1080, "dpr": 1}


def write_references(root: Path, group: str, names: dict[int, str],
                     pattern_seed=lambda tick: tick * 17) -> None:
    refs = root / "references"
    (refs / group).mkdir(parents=True, exist_ok=True)
    lines = []
    for tick, name in names.items():
        path = refs / group / name
        write_png(path, pattern_seed(tick))
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        lines.append(f"{digest}  {group}/{name}\n")
    (refs / "frames.sha256").write_text("".join(sorted(lines)), encoding="utf-8")


def write_plan(run_dir: Path, *, seed: int, views: list[dict], mode: str,
               ticks=None, phases=None, extra_state_ticks=None,
               world_config=None, decorative_delay=4.0,
               big_bang_tick=120, late_join_activate_tick=520,
               late_join_tick=600, restart_offsets=(24, 120, 360),
               seam_tick=450, motion_tick=570) -> None:
    plan = {
        "mode": mode,
        "seed": seed,
        "density": 1200,
        "scene": "survey",
        "views": views,
        "ticks": list(ticks or []),
        "extra_state_ticks": list(extra_state_ticks or []),
        "phases": list(phases or []),
        "world_config": world_config,
        "decorative_delay": decorative_delay,
        "big_bang_tick": big_bang_tick,
        "late_join_activate_tick": late_join_activate_tick,
        "late_join_tick": late_join_tick,
        "restart_offsets": list(restart_offsets),
        "seam_tick": seam_tick,
        "motion_tick": motion_tick,
        "quality": 0,
    }
    (run_dir / "plan.json").write_text(json.dumps(plan, indent=2) + "\n",
                                       encoding="utf-8")


def write_shell_logs(run_dir: Path, seed: int, views: list[dict]) -> None:
    (run_dir / "service.log").write_text(
        STARTUP.format(seed=seed)
        + f"worldservice: topology configured by first client ({len(views)} outputs)\n",
        encoding="utf-8",
    )
    lines = [RENDERER, "qml: TOPOLOGY startup speed=1 applied by screen='Virtual-0'\n"]
    for view_info in views:
        lines.append(
            f"qml: TOPOLOGY root screen='{view_info['id']}' view={view_info['id']} "
            f"rect={view_info['x']},{view_info['y']} "
            f"{view_info['width']}x{view_info['height']} dpr={view_info['dpr']} matched\n"
        )
    (run_dir / "plasmashell.log").write_text("".join(lines), encoding="utf-8")
    (run_dir / "topology.json").write_text(json.dumps(views) + "\n", encoding="utf-8")


def append_trace(path: Path, lines: list[str]) -> None:
    with path.open("a", encoding="utf-8") as out:
        out.writelines(lines)


def write_held_run(
    evidence: Path,
    name: str,
    *,
    seed: int,
    ticks: list[int],
    views=None,
    pattern_seed=lambda tick: tick * 17,
    star_ids=None,
    centrals=None,
    nebulae=None,
    extra_state_ticks=(),
    state_receipts=None,
) -> dict:
    views = views or [view(0)]
    run_dir = evidence / "runs" / name
    run_dir.mkdir(parents=True)
    write_shell_logs(run_dir, seed, views)
    write_plan(run_dir, seed=seed, views=views, mode="held", ticks=ticks,
               extra_state_ticks=list(extra_state_ticks))

    calls = ["phase\tview\tstart_ms\tend_ms\timage\n"]
    receipts = []
    service_lines = []
    shell = (run_dir / "plasmashell.log").read_text(encoding="utf-8")
    for index, tick in enumerate(ticks):
        start = 100_000 + index * 10_000
        end = start + 50
        for offset, view_info in enumerate(views):
            image = f"frame-{tick}-{view_info['id']}.png"
            write_png(run_dir / image, pattern_seed(tick))
            calls.append(
                f"{tick}\t{view_info['id']}\t{start + offset}\t"
                f"{end + offset}\t{image}\n"
            )
            shell += (
                f"galacticchaos.pacing.paint: {start - 10 + offset} "
                f"{view_info['id']} {tick} 0\n"
            )
        service_lines.append(
            f"galacticchaos.pacing.publish: {start} {tick} {tick * 8333} "
            f"41472 5 0\n"
            f"galacticchaos.visual.cycle: {tick} 0 {tick / 120:.6f}\n"
        )
        ids = list(star_ids(tick)) if callable(star_ids) else list(star_ids or [1, 2])
        receipt = {
            "phase": str(tick),
            "tick": tick,
            "elapsedUsec": tick * 8333,
            "starCount": len(ids),
            "starIds": ids,
            "centrals": (centrals(tick) if callable(centrals) else centrals)
            or [{"id": 1, "kind": "central", "x": 960.0, "y": 540.0, "radius": 4.0}],
            "nebulae": (nebulae(tick) if callable(nebulae) else nebulae) or [],
            "wallTimeMs": start,
        }
        receipts.append(receipt)
    for index, (tick, custom) in enumerate((state_receipts or {}).items()):
        custom_ids = list(custom.get("starIds", [1, 2]))
        receipt = {
            "phase": f"state-{tick}",
            "tick": tick,
            "elapsedUsec": tick * 8333,
            "starCount": int(custom.get("starCount", len(custom_ids))),
            "starIds": custom_ids,
            "centrals": custom.get("centrals", []),
            "nebulae": custom.get("nebulae", []),
            "wallTimeMs": 100_000 + len(ticks) * 10_000 + index * 100,
        }
        receipts.append(receipt)
    (run_dir / "calls.tsv").write_text("".join(calls), encoding="utf-8")
    (run_dir / "receipts.jsonl").write_text(
        "".join(json.dumps(item) + "\n" for item in receipts), encoding="utf-8"
    )
    (run_dir / "plasmashell.log").write_text(shell, encoding="utf-8")
    append_trace(run_dir / "service.log", service_lines)
    return run_dir


def write_manifest(evidence: Path, cases: list[str], refs: Path,
                   runs: dict) -> None:
    manifest = {
        "schema": 1,
        "physics_version": 8,
        "references": str(refs),
        "cases": cases,
        "runs": runs,
        "host": {
            "checkout_sha": "a" * 40,
            "staged_service_sha256": "b" * 64,
        },
    }
    (evidence / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n",
                                            encoding="utf-8")


def run_checker(evidence: Path, *extra: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(CHECKER), str(evidence), *extra],
        capture_output=True, text=True, timeout=60,
    )


def write_fake_dbus(base: Path) -> Path:
    fake = base / "fake-dbus"
    fake.mkdir(parents=True, exist_ok=True)
    (fake / "dbus.py").write_text(FAKE_DBUS, encoding="utf-8")
    return fake


def run_capture(
    run_dir: Path,
    fake: Path,
    *,
    live_step: int = 175,
    restart_tick: int = 1483,
    publish_lag: int = 0,
) -> subprocess.CompletedProcess[str]:
    log = run_dir / "dbus-calls.log"
    log.write_text("", encoding="utf-8")
    env = os.environ.copy()
    env["PYTHONPATH"] = str(fake) + os.pathsep + env.get("PYTHONPATH", "")
    env["GC_FAKE_CAPTURE_RUN"] = str(run_dir)
    env["GC_FAKE_CAPTURE_LOG"] = str(log)
    env["GC_FAKE_LIVE_STEP"] = str(live_step)
    env["GC_FAKE_RESTART_TICK"] = str(restart_tick)
    env["GC_FAKE_PUBLISH_LAG"] = str(publish_lag)
    return subprocess.run(
        [sys.executable, str(CAPTURE), str(run_dir)],
        capture_output=True, text=True, timeout=30, env=env,
    )


def capture_sets(run_dir: Path) -> list[tuple[int, int, bool]]:
    sets = []
    for line in (run_dir / "dbus-calls.log").read_text(
            encoding="utf-8").splitlines():
        fields = line.split("\t")
        if fields and fields[0] == "set":
            sets.append((int(fields[1]), int(fields[2]), fields[3] == "1"))
    return sets


def capture_receipts(run_dir: Path) -> dict[str, dict]:
    return {
        row["phase"]: row
        for row in (
            json.loads(line)
            for line in (run_dir / "receipts.jsonl").read_text(
                encoding="utf-8").splitlines()
            if line.strip()
        )
    }


def capture_calls(run_dir: Path) -> list[tuple[str, str, str]]:
    rows = []
    for line in (run_dir / "calls.tsv").read_text(
            encoding="utf-8").splitlines()[1:]:
        fields = line.split("\t")
        rows.append((fields[0], fields[1], fields[4]))
    return rows


def paint_rows(run_dir: Path) -> dict[str, list[tuple[int, int]]]:
    rows: dict[str, list[tuple[int, int]]] = {}
    for line in (run_dir / "plasmashell.log").read_text(
            encoding="utf-8").splitlines():
        if not line.startswith("galacticchaos.pacing.paint:"):
            continue
        fields = line.split()
        rows.setdefault(fields[2], []).append((int(fields[1]), int(fields[3])))
    return rows


class CliTests(unittest.TestCase):
    def test_bad_case_rejected_before_touching_evidence(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            result = subprocess.run(
                ["bash", str(HARNESS), "/no/such/build", str(evidence),
                 "--case", "bogus"],
                capture_output=True, text=True, timeout=20,
            )
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertFalse(evidence.exists())

    def test_missing_reference_dir_rejected_before_install(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            result = subprocess.run(
                ["bash", str(HARNESS), "/no/such/build", str(evidence),
                 "--references", str(Path(tmp) / "missing")],
                capture_output=True, text=True, timeout=20,
            )
            self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
            self.assertIn("reference", (result.stdout + result.stderr).lower())
            self.assertFalse(evidence.exists())

    def test_help_lists_cases_without_installing(self) -> None:
        result = subprocess.run(
            ["bash", str(HARNESS), "--help"],
            capture_output=True, text=True, timeout=20,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name in ("survey", "lifecycle", "passage", "starburst",
                     "dust-poor", "merger", "seam", "seam-motion"):
            self.assertIn(name, result.stdout)
        self.assertIn(".verification/reference116-extended", result.stdout)


class ReferenceCaseTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.evidence = self.base / "evidence"
        self.evidence.mkdir()

    def write_passage(self, *, bad_reference=False, mismatch_paint=False) -> Path:
        ticks = [3200, 3333, 3387, 3568, 3865]
        write_references(
            self.base, "seed8-single",
            {tick: f"survey-{tick}.png" for tick in ticks},
            pattern_seed=(lambda tick: 999 if bad_reference else tick * 17),
        )
        write_held_run(self.evidence, "seed8", seed=8, ticks=ticks)
        if mismatch_paint:
            log = self.evidence / "runs/seed8/plasmashell.log"
            log.write_text(
                log.read_text(encoding="utf-8").replace(
                    "galacticchaos.pacing.paint: 99990 Virtual-0 3200 0",
                    "galacticchaos.pacing.paint: 99990 Virtual-0 3201 0",
                ),
                encoding="utf-8",
            )
        write_manifest(self.evidence, ["passage"], self.base / "references",
                       {"seed8": {"seed": 8}})
        return self.evidence

    def test_valid_passage_evidence_and_reference_hash_pass(self) -> None:
        evidence = self.write_passage()
        result = run_checker(evidence)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("RESULT: PASS", result.stdout)
        self.assertIn("correlation", result.stdout)

    def test_automatic_q1_paint_fails_reference_quality_gate(self) -> None:
        evidence = self.write_passage()
        log = evidence / "runs/seed8/plasmashell.log"
        log.write_text(
            log.read_text(encoding="utf-8").replace(
                "galacticchaos.pacing.paint: 99990 Virtual-0 3200 0",
                "galacticchaos.pacing.paint: 99990 Virtual-0 3200 1",
            ),
            encoding="utf-8",
        )
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("quality", result.stdout.lower())
        self.assertIn("Q0", result.stdout)

    def test_plan_quality_must_be_explicit_integer_q0(self) -> None:
        evidence = self.write_passage()
        plan_path = evidence / "runs/seed8/plan.json"
        original = json.loads(plan_path.read_text(encoding="utf-8"))
        cases = (
            ("omitted", None),
            ("string", "0"),
            ("float", 0.0),
            ("boolean", False),
            ("q1", 1),
            ("q2", 2),
        )
        for label, quality in cases:
            with self.subTest(plan=label):
                plan = dict(original)
                if label == "omitted":
                    plan.pop("quality", None)
                else:
                    plan["quality"] = quality
                plan_path.write_text(
                    json.dumps(plan, indent=2) + "\n", encoding="utf-8"
                )
                result = run_checker(evidence)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("quality", result.stdout.lower())
                self.assertIn("Q0", result.stdout)

    def test_plan_q1_or_q2_with_matching_paints_fails(self) -> None:
        evidence = self.write_passage()
        plan_path = evidence / "runs/seed8/plan.json"
        log_path = evidence / "runs/seed8/plasmashell.log"
        original = json.loads(plan_path.read_text(encoding="utf-8"))
        original_log = log_path.read_text(encoding="utf-8")
        for label, quality in (("q1", 1), ("q2", 2)):
            with self.subTest(quality=label):
                plan = dict(original)
                plan["quality"] = quality
                plan_path.write_text(
                    json.dumps(plan, indent=2) + "\n", encoding="utf-8"
                )
                log_path.write_text(
                    original_log.replace(" 0\n", f" {quality}\n"),
                    encoding="utf-8",
                )
                result = run_checker(evidence)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("quality", result.stdout.lower())
                self.assertIn("Q0", result.stdout)

    def test_actual_q1_fails_even_with_omitted_plan_quality(self) -> None:
        evidence = self.write_passage()
        plan_path = evidence / "runs/seed8/plan.json"
        plan = json.loads(plan_path.read_text(encoding="utf-8"))
        plan.pop("quality", None)
        plan_path.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")
        log = evidence / "runs/seed8/plasmashell.log"
        log.write_text(
            log.read_text(encoding="utf-8").replace(
                "galacticchaos.pacing.paint: 99990 Virtual-0 3200 0",
                "galacticchaos.pacing.paint: 99990 Virtual-0 3200 1",
            ),
            encoding="utf-8",
        )
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("quality", result.stdout.lower())
        self.assertIn("Q0", result.stdout)

    def test_different_reference_image_fails(self) -> None:
        evidence = self.write_passage(bad_reference=True)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("reference", result.stdout.lower())
        self.assertIn("RESULT: FAIL", result.stdout)

    def test_wrong_painted_tick_fails(self) -> None:
        evidence = self.write_passage(mismatch_paint=True)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Virtual-0", result.stdout)
        self.assertIn("3200", result.stdout)

    def test_altered_reference_hash_fails(self) -> None:
        evidence = self.write_passage()
        ref = self.base / "references/seed8-single/survey-3200.png"
        write_png(ref, 12345)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("sha256", result.stdout.lower())

    def test_starburst_checks_post_tick_star_membership(self) -> None:
        ticks = [3387, 3568, 3748, 3928, 4108]
        write_references(self.base, "seed8-single",
                         {tick: f"survey-{tick}.png" for tick in ticks})
        expected = {
            3387: [41485],
            3568: [41486],
            3748: [41486, 41487],
            3928: [41487],
            4108: [41487],
        }
        write_held_run(
            self.evidence, "seed8", seed=8, ticks=ticks,
            star_ids=lambda tick: expected[tick],
            nebulae=lambda tick: [{"id": 41483, "x": 10.0, "y": 20.0,
                                   "radius": 40.0}],
        )
        write_manifest(self.evidence, ["starburst"], self.base / "references",
                       {"seed8": {"seed": 8}})
        ok = run_checker(self.evidence)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertIn("41485", ok.stdout)
        self.assertIn("41487", ok.stdout)

        path = self.evidence / "runs/seed8/receipts.jsonl"
        rows = [json.loads(line) for line in path.read_text().splitlines()]

        def check_rejected(phase: str, star_ids: list[int],
                           expected_text: str) -> None:
            for row in rows:
                row["starIds"] = list(expected[int(row["phase"])])
                row["starCount"] = len(row["starIds"])
                if row["phase"] == phase:
                    row["starIds"] = star_ids
                    row["starCount"] = len(star_ids)
            path.write_text(
                "".join(json.dumps(row) + "\n" for row in rows)
            )
            bad = run_checker(self.evidence)
            self.assertNotEqual(bad.returncode, 0)
            self.assertIn(expected_text, bad.stdout)

        # The transient birth-and-consumption of 41488 at 3928 leaves it
        # absent from the displayed post-tick membership.
        check_rejected("3928", [41487, 41488], "unexpected [41488]")
        # Star 41487 remains displayed after its 3748 birth.
        check_rejected("3928", [], "missing [41487]")
        # Preceding burst births and consumptions are also pinned.
        check_rejected("3568", [41485, 41486], "unexpected [41485]")
        check_rejected("3748", [41487], "missing [41486]")

    def test_dust_poor_rejects_new_star_by_tick_3000(self) -> None:
        ticks = [1230, 1231, 1550, 1952]
        write_references(self.base, "seed126-single",
                         {tick: f"survey-{tick}.png" for tick in ticks})
        baseline = [10, 41478, 41479]
        consumed = [10, 41479]

        def star_ids(tick):
            # Consumptions reduce the count; they are not new births.
            return consumed if tick >= 1550 else baseline

        write_held_run(
            self.evidence, "dust-poor", seed=126, ticks=ticks,
            star_ids=star_ids,
            nebulae=lambda tick: [{"id": 41485, "x": 200.0, "y": 200.0,
                                   "radius": 80.0}] if tick == 1231 else [],
            extra_state_ticks=[3000],
            state_receipts={3000: {"starIds": consumed, "nebulae": [
                {"id": 41485, "x": 200.0, "y": 200.0, "radius": 80.0}]}},
        )
        write_manifest(self.evidence, ["dust-poor"], self.base / "references",
                       {"dust-poor": {"seed": 126}})
        ok = run_checker(self.evidence)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertIn("Stars 3 -> 2", ok.stdout)

        path = self.evidence / "runs/dust-poor/receipts.jsonl"
        rows = [json.loads(line) for line in path.read_text().splitlines()]
        for row in rows:
            if row["phase"] == "state-3000":
                row["starIds"] = consumed + [13]
                row["starCount"] = len(row["starIds"])
        path.write_text("".join(json.dumps(row) + "\n" for row in rows))
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("new Star", bad.stdout)
        self.assertIn("13", bad.stdout)

    def test_merger_requires_consecutive_frames_and_two_to_one_transition(self) -> None:
        ref_ticks = [12871, 12990, 12991, 13111]
        consecutive = list(range(12988, 12995))
        core_positions = {
            12988: {"2": (786.99, 485.44), "4": (865.74, 429.56),
                    "6": (785.63, 477.37), "8": (748.74, 538.76),
                    "10": (833.63, 552.20)},
            12989: {"2": (787.02, 485.43), "4": (865.76, 429.56),
                    "6": (785.49, 477.45), "8": (748.78, 538.74),
                    "10": (833.65, 552.18)},
            12990: {"2": (787.05, 485.42), "4": (865.78, 429.55),
                    "6": (785.35, 477.53), "8": (748.81, 538.72),
                    "10": (833.67, 552.16)},
            12991: {"2": (786.47, 482.87), "4": (865.80, 429.55),
                    "8": (748.84, 538.69), "10": (833.70, 552.13)},
            12992: {"2": (786.44, 482.89), "4": (865.81, 429.54),
                    "8": (748.88, 538.67), "10": (833.72, 552.11)},
            12993: {"2": (786.41, 482.90), "4": (865.83, 429.54),
                    "8": (748.91, 538.65), "10": (833.74, 552.09)},
            12994: {"2": (786.39, 482.92), "4": (865.85, 429.53),
                    "8": (748.94, 538.63), "10": (833.76, 552.07)},
        }
        star_counts = {12871: 11, 12988: 10, 12989: 9, 12990: 8,
                       12991: 7, 12992: 6, 12993: 5, 12994: 4,
                       13111: 3}

        def centrals(tick):
            positions = core_positions.get(
                tick, core_positions[12988] if tick < 12990
                else core_positions[12991])
            return [
                {"id": ident, "kind": "central", "x": x, "y": y,
                 "radius": 8.0 if ident == "2" and tick >= 12991 else 5.0}
                for ident, (x, y) in positions.items()
            ]

        low = np.clip(
            np.random.default_rng(897).normal(22, 48, (9, 16, 3)), 2, 180
        ).astype(np.uint8)
        base = np.asarray(
            Image.fromarray(low).resize((1920, 1080), Image.Resampling.BICUBIC),
            dtype=np.uint8,
        )

        def merger_frame(tick):
            frame = base.astype(np.int16).copy()
            phase = tick - 12988
            for index in range(24):
                y = 60 + ((index * 137) % 960)
                x = max(4, min(1911, 60 + ((index * 53) % 500) + phase * 2))
                frame[y:y + 5, x:x + 5] = (220, 200, 180)
            patch = np.random.default_rng(
                111 if tick <= 12990 else 222
            ).integers(40, 235, (33, 33, 3))
            frame[465:498, 770:803] = patch
            return Image.fromarray(np.clip(frame, 0, 255).astype(np.uint8))

        refs = self.base / "references"
        group = refs / "seed897-single"
        group.mkdir(parents=True, exist_ok=True)
        ref_hashes = []
        for tick in ref_ticks:
            path = group / f"survey-{tick}.png"
            merger_frame(tick).save(path, compress_level=1)
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            ref_hashes.append(f"{digest}  seed897-single/survey-{tick}.png\n")
        (refs / "frames.sha256").write_text(
            "".join(sorted(ref_hashes)), encoding="utf-8"
        )
        ticks = sorted(set(ref_ticks + consecutive))
        run_dir = write_held_run(
            self.evidence, "merger", seed=897, ticks=ticks,
            star_ids=lambda tick: list(range(1, star_counts[tick] + 1)),
            centrals=centrals,
        )
        for tick in ticks:
            merger_frame(tick).save(
                run_dir / f"frame-{tick}-Virtual-0.png", compress_level=1
            )
        # Publish trace galaxy counts drop by one at 12991.
        service = self.evidence / "runs/merger/service.log"
        lines = []
        for line in service.read_text(encoding="utf-8").splitlines():
            if line.startswith("galacticchaos.pacing.publish:"):
                parts = line.split()
                tick = int(parts[2])
                parts[5] = str(6 if tick <= 12990 else 5)
                line = " ".join(parts)
            lines.append(line)
        service.write_text("\n".join(lines) + "\n", encoding="utf-8")
        write_manifest(self.evidence, ["merger"], self.base / "references",
                       {"merger": {"seed": 897}})
        ok = run_checker(self.evidence)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)

        # Drop one consecutive frame from calls/receipts.
        calls = self.evidence / "runs/merger/calls.tsv"
        rows = calls.read_text().splitlines(True)
        calls.write_text("".join(row for row in rows if not row.startswith("12992\t")))
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("12992", bad.stdout)


    def test_seam_uses_unbroken_single_reference_at_seam_ticks(self) -> None:
        ticks = [3200, 3333, 3387, 3568]
        write_references(self.base, "seed8-single",
                         {tick: f"survey-{tick}.png" for tick in ticks})
        write_held_run(self.evidence, "seed8", seed=8, ticks=ticks)
        write_manifest(self.evidence, ["seam"], self.base / "references",
                       {"seed8": {"seed": 8}})
        result = run_checker(self.evidence)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("seam reference", result.stdout)

    def write_survey(self, *, pattern_seed=lambda tick: tick * 17) -> None:
        ticks = [120, 720]
        write_references(
            self.base, "seed24301-single",
            {tick: f"survey-{tick}.png" for tick in ticks},
            pattern_seed=pattern_seed,
        )
        write_held_run(self.evidence, "survey", seed=24301, ticks=ticks)
        write_manifest(self.evidence, ["survey"], self.base / "references",
                       {"survey": {"seed": 24301}})

    def test_survey_records_big_bang_and_developed_reference_shape(self) -> None:
        self.write_survey()
        ok = run_checker(self.evidence)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertIn("survey", ok.stdout)
        self.assertIn(
            "survey: tick 120 installed Plasma reference correlation",
            ok.stdout,
        )
        self.assertIn(
            "survey: tick 720 installed Plasma reference correlation",
            ok.stdout,
        )
        self.assertIn("seed24301-single/survey-120.png", ok.stdout)
        self.assertIn("seed24301-single/survey-720.png", ok.stdout)

    def test_survey_mismatched_reference_image_fails(self) -> None:
        self.write_survey(pattern_seed=lambda tick: 999 + tick)
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("survey: tick 120", bad.stdout)
        self.assertIn("seed24301-single/survey-120.png", bad.stdout)
        self.assertIn("correlation", bad.stdout)
        self.assertIn("RESULT: FAIL", bad.stdout)

    def test_survey_missing_reference_file_fails(self) -> None:
        self.write_survey()
        (self.base / "references/seed24301-single/survey-720.png").unlink()
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("seed24301-single/survey-720.png", bad.stdout)
        self.assertIn("RESULT: FAIL", bad.stdout)

    def test_survey_requires_reference_manifest_entries(self) -> None:
        self.write_survey()
        manifest = self.base / "references/frames.sha256"
        manifest.write_text(
            "".join(
                line for line in manifest.read_text().splitlines(True)
                if "seed24301-single/" not in line
            ),
            encoding="utf-8",
        )
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("seed24301-single/survey-120.png", bad.stdout)
        self.assertIn("seed24301-single/survey-720.png", bad.stdout)
        self.assertIn("reference sha256 covers every required", bad.stdout)

    def test_survey_q1_paint_fails_quality_gate(self) -> None:
        self.write_survey()
        log = self.evidence / "runs/survey/plasmashell.log"
        log.write_text(
            log.read_text(encoding="utf-8").replace(
                "galacticchaos.pacing.paint: 99990 Virtual-0 120 0",
                "galacticchaos.pacing.paint: 99990 Virtual-0 120 1",
            ),
            encoding="utf-8",
        )
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("quality", bad.stdout.lower())
        self.assertIn("Q0", bad.stdout)


class CaptureBoundaryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.fake = write_fake_dbus(self.base)

    def make_run(self, name: str, **plan_args) -> Path:
        run = self.base / "runs" / name
        run.mkdir(parents=True)
        (run / "service.log").write_text("", encoding="utf-8")
        (run / "plasmashell.log").write_text("", encoding="utf-8")
        write_plan(run, **plan_args)
        return run

    def test_lifecycle_capture_chains_exact_holds_without_release(self) -> None:
        views = [view(0), view(1)]
        restart = 1483
        run = self.make_run(
            "lifecycle", seed=24301, views=views, mode="lifecycle",
            world_config="dust-per-pixel=0.00006,"
                         "star-formation-interval=1,collapse-seconds=8",
        )
        result = run_capture(run, self.fake, restart_tick=restart)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        sets = capture_sets(run)
        positive = [entry for entry in sets if entry[0] > 0]
        self.assertTrue(all(entry[2] for entry in sets))
        self.assertFalse(any(entry[0] == 0 for entry in sets[:-1]))
        self.assertEqual(sets[-1][0], 0)
        self.assertEqual([entry[0] for entry in positive[:2]], [120, 600])
        self.assertEqual(positive[2][0], 1200)
        self.assertEqual(positive[-3][0], restart + 24)
        self.assertEqual(positive[-2][0], restart + 120)
        self.assertEqual(positive[-1][0], restart + 360)
        self.assertIn(1488, [entry[0] for entry in positive])
        self.assertEqual([entry[0] for entry in sets if entry[0] > 0],
                         sorted(entry[0] for entry in sets if entry[0] > 0))
        self.assertEqual(
            [entry[1] for entry in positive[:2]], [0, 120],
            "tick 600 must chain while held at 120 without going live",
        )
        receipts = capture_receipts(run)
        self.assertEqual(receipts["big-bang"]["tick"], 120)
        self.assertEqual(receipts["late-join"]["tick"], 600)
        self.assertEqual(receipts["restart-24"]["tick"], restart + 24)
        self.assertEqual(receipts["restart-120"]["tick"], restart + 120)
        self.assertEqual(receipts["restart-360"]["tick"], restart + 360)
        calls = capture_calls(run)
        self.assertEqual([phase for phase, _, _ in calls if phase == "big-bang"],
                         ["big-bang"])
        self.assertEqual(
            sorted(view_id for phase, view_id, _ in calls
                   if phase == "late-join"),
            ["Virtual-0", "Virtual-1"],
        )
        paints = paint_rows(run)
        self.assertEqual(paints["Virtual-1"][0][1], 600)

    def test_seed8_receipt_uses_compatibility_snapshot_after_publish(self) -> None:
        run = self.make_run(
            "seed8", seed=8, views=[view(0)], mode="held",
            ticks=[3387, 3568, 3748, 3928],
        )
        result = run_capture(run, self.fake, publish_lag=2)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        receipts = capture_receipts(run)
        self.assertEqual(receipts["3387"]["starCount"], 4)
        self.assertEqual(receipts["3387"]["starIds"], [41479, 41485])
        self.assertEqual(receipts["3568"]["starCount"], 4)
        self.assertEqual(receipts["3568"]["starIds"], [41479, 41486])
        self.assertEqual(receipts["3748"]["starIds"],
                         [41479, 41486, 41487])
        self.assertEqual(receipts["3928"]["starIds"], [41479, 41487])
        self.assertEqual(receipts["3928"]["starCount"], 4)
        for phase, receipt in receipts.items():
            self.assertEqual(receipt["tick"], int(phase))
            self.assertTrue(all(ident > 41472
                                for ident in receipt["starIds"]))

    def test_seed126_receipt_retains_compact_identity_and_full_count(self) -> None:
        run = self.make_run(
            "dust-poor", seed=126, views=[view(0)], mode="held",
            ticks=[1230, 1231, 1550, 1952], extra_state_ticks=[3000],
        )
        result = run_capture(run, self.fake)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        receipts = capture_receipts(run)
        for phase in ("1230", "1231", "1550", "1952", "state-3000"):
            self.assertEqual(receipts[phase]["starCount"], 3)
            self.assertEqual(receipts[phase]["starIds"], [41478, 41479])
        self.assertEqual(receipts["state-3000"]["tick"], 3000)

    def test_held_capture_chains_consecutive_merger_ticks(self) -> None:
        ticks = [12871, 12988, 12989, 12990, 12991, 12992, 12993,
                 12994, 13111]
        run = self.make_run(
            "merger", seed=897, views=[view(0)], mode="held", ticks=ticks,
        )
        result = run_capture(run, self.fake)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        sets = capture_sets(run)
        self.assertEqual([entry[0] for entry in sets], ticks)
        self.assertTrue(all(entry[2] for entry in sets))
        receipts = capture_receipts(run)
        for tick in ticks:
            self.assertEqual(receipts[str(tick)]["tick"], tick)
        calls = capture_calls(run)
        self.assertEqual([phase for phase, _, _ in calls],
                         [str(tick) for tick in ticks])

    def test_seam_motion_chains_exact_holds(self) -> None:
        views = [view(0), view(1)]
        run = self.make_run(
            "seam-motion", seed=107, views=views, mode="seam-motion",
            decorative_delay=0.01,
        )
        result = run_capture(run, self.fake)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        sets = capture_sets(run)
        self.assertEqual([entry[0] for entry in sets], [450, 570, 0])
        self.assertTrue(all(entry[2] for entry in sets))
        self.assertEqual([entry[1] for entry in sets[:2]], [0, 450])
        receipts = capture_receipts(run)
        self.assertEqual(receipts["seam-before"]["tick"], 450)
        self.assertEqual(receipts["seam-decorative"]["tick"], 450)
        self.assertEqual(receipts["seam-after"]["tick"], 570)
        calls = capture_calls(run)
        self.assertEqual(
            sorted((phase, view_id) for phase, view_id, _ in calls),
            sorted((phase, view_id)
                   for phase in ("seam-before", "seam-decorative", "seam-after")
                   for view_id in ("Virtual-0", "Virtual-1")),
        )


class LifecycleAndSeamTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.evidence = self.base / "evidence"
        self.evidence.mkdir()
        refs = self.base / "references"
        refs.mkdir()
        (refs / "frames.sha256").write_text("", encoding="utf-8")
        self.refs = refs

    def write_lifecycle(self, *, bad_restart_age=False, first_join_tick=None,
                        bad_receipt_phase=None, restart=1480) -> None:
        views = [view(0), view(1)]
        run = self.evidence / "runs/lifecycle"
        run.mkdir(parents=True)
        write_shell_logs(run, 24301, views)
        write_plan(run, seed=24301, views=views, mode="lifecycle",
                   world_config="dust-per-pixel=0.00006,"
                                "star-formation-interval=1,collapse-seconds=8")
        late_tick = 600
        probes = list(range(1200, 1488, 12)) + [1488]
        clock = 1_000

        def stamp() -> int:
            nonlocal clock
            clock += 50
            return clock

        paints = []
        service = []
        calls = ["phase\tview\tstart_ms\tend_ms\timage\n"]
        receipts = []

        def service_trace(tick: int) -> None:
            cycle = 0 if tick < restart else 1
            if tick >= restart:
                age = (tick - restart) / 120.0
            elif tick >= late_tick:
                age = 4.341667
            else:
                age = tick / 120.0
            service.append(
                f"galacticchaos.pacing.publish: {stamp()} {tick} "
                f"{tick * 8333} 41472 5 0\n"
                f"galacticchaos.visual.cycle: {tick} {cycle} {age:.6f}\n"
            )

        def add_paint(view_id: str, tick: int) -> int:
            time_ms = stamp()
            paints.append(
                f"galacticchaos.pacing.paint: {time_ms} "
                f"{view_id} {tick} 0\n"
            )
            return time_ms

        def add_capture(phase: str, tick: int, view_ids: list[str]) -> None:
            start = stamp()
            end = stamp()
            for view_id in view_ids:
                image = f"{phase}-{view_id}.png"
                write_png(run / image, tick)
                calls.append(
                    f"{phase}\t{view_id}\t{start}\t{end}\t{image}\n"
                )
            receipt_tick = tick + (1 if bad_receipt_phase == phase else 0)
            receipts.append({
                "phase": phase, "tick": receipt_tick,
                "elapsedUsec": receipt_tick * 8333,
                "starCount": 1, "starIds": [1], "centrals": [], "nebulae": [],
                "wallTimeMs": start,
            })

        # Held fresh Big Bang at 120 on Virtual-0.
        service_trace(120)
        add_paint("Virtual-0", 120)
        add_capture("big-bang", 120, ["Virtual-0"])
        # Held late join at 600: Virtual-1 first paints while held.
        if first_join_tick is not None:
            service_trace(first_join_tick)
            add_paint("Virtual-1", first_join_tick)
        service_trace(late_tick)
        add_paint("Virtual-0", late_tick)
        add_paint("Virtual-1", late_tick)
        add_capture("late-join", late_tick, ["Virtual-0", "Virtual-1"])
        # Chained probes through collapse; first Cycle 1 trace is 1488 with
        # age 8/120 so the checker must infer the exact restart tick 1480.
        for tick in probes:
            service_trace(tick)
            add_paint("Virtual-0", tick)
            add_paint("Virtual-1", tick)
        for offset in (24, 120, 360):
            tick = restart + offset
            service_trace(tick)
            add_paint("Virtual-0", tick)
            add_paint("Virtual-1", tick)
            add_capture(f"restart-{offset}", tick,
                        ["Virtual-0", "Virtual-1"])
        if bad_restart_age:
            service.append(
                f"galacticchaos.visual.cycle: {restart + 360} 1 5.000000\n"
            )
        shell = (run / "plasmashell.log").read_text(encoding="utf-8")
        (run / "plasmashell.log").write_text(
            shell + "".join(paints), encoding="utf-8"
        )
        base_service = (run / "service.log").read_text(encoding="utf-8")
        (run / "service.log").write_text(
            base_service + "".join(service), encoding="utf-8"
        )
        (run / "calls.tsv").write_text("".join(calls), encoding="utf-8")
        (run / "receipts.jsonl").write_text(
            "".join(json.dumps(item) + "\n" for item in receipts),
            encoding="utf-8",
        )
        write_manifest(self.evidence, ["lifecycle"], self.refs,
                       {"lifecycle": {"seed": 24301}})

    def test_lifecycle_passes_and_rejects_late_restart_age(self) -> None:
        self.write_lifecycle()
        ok = run_checker(self.evidence)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertIn("late join", ok.stdout.lower())
        self.assertIn("joining View first painted at the held late-join tick",
                      ok.stdout)
        self.assertIn("1480", ok.stdout)

        bad_evidence = self.base / "bad"
        bad_evidence.mkdir()
        self.evidence = bad_evidence
        self.write_lifecycle(bad_restart_age=True)
        bad = run_checker(bad_evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("restart-360", bad.stdout)

    def test_lifecycle_rejects_early_first_join(self) -> None:
        self.write_lifecycle(first_join_tick=570)
        result = run_checker(self.evidence)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("joining View first painted at the held late-join tick",
                      result.stdout)
        self.assertIn("570", result.stdout)

    def test_lifecycle_rejects_held_restart_receipt_mismatch(self) -> None:
        for phase in ("restart-24", "restart-360"):
            with self.subTest(phase=phase):
                evidence = self.base / f"bad-receipt-{phase}"
                evidence.mkdir()
                self.evidence = evidence
                self.write_lifecycle(bad_receipt_phase=phase)
                result = run_checker(evidence)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f"receipt for {phase}", result.stdout)

    def make_seam_images(self) -> Path:
        """Create a two-output seam-motion fixture from the shipped tiles."""
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from seam_parity_fixture import write_seam_evidence
        return write_seam_evidence(self.evidence, self.refs)

    def test_two_output_seam_motion_and_decorative_drift_pass(self) -> None:
        run = self.make_seam_images()
        result = run_checker(self.evidence)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        out = result.stdout
        self.assertIn("seam", out.lower())
        self.assertIn("decorative", out.lower())

        # Frozen decorative control (identical before/delayed frames) fails.
        for view_info in ("Virtual-0", "Virtual-1"):
            src = run / f"seam-before-{view_info}.png"
            (run / f"seam-decorative-{view_info}.png").write_bytes(
                src.read_bytes()
            )
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("decorative", bad.stdout.lower())

    def test_seam_motion_rejects_missing_right_sliver(self) -> None:
        run = self.make_seam_images()
        # Blank the left edge of the right view where the body straddles.
        path = run / "seam-before-Virtual-1.png"
        image = np.asarray(Image.open(path).convert("RGB")).copy()
        image[:, :40] = 18
        Image.fromarray(image).save(path)
        bad = run_checker(self.evidence)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn("seam", bad.stdout.lower())


if __name__ == "__main__":
    unittest.main()
