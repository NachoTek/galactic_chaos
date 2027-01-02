"""Physics-8 merger checker contracts.

These tests build a lightweight synthetic installed-Plasma capture under a
temporary directory and exercise the stand-alone evidence checker.  They do
not install Plasma, launch a compositor, or use a GPU.
"""
from __future__ import annotations

import hashlib
import json
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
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
REFERENCE_TICKS = (12871, 12990, 12991, 13111)
CONSECUTIVE_TICKS = tuple(range(12988, 12995))
STAR_COUNTS = {
    12871: 16850,
    12988: 16519,
    12989: 16517,
    12990: 16511,
    12991: 16499,
    12992: 16497,
    12993: 16496,
    12994: 16491,
    13111: 16218,
}
CORE_POSITIONS = {
    12988: {
        "2": (786.991, 485.443),
        "4": (865.741, 429.564),
        "6": (785.631, 477.368),
        "8": (748.743, 538.756),
        "10": (833.630, 552.202),
    },
    12989: {
        "2": (787.020, 485.430),
        "4": (865.759, 429.558),
        "6": (785.489, 477.450),
        "8": (748.777, 538.736),
        "10": (833.653, 552.180),
    },
    12990: {
        "2": (787.049, 485.417),
        "4": (865.778, 429.553),
        "6": (785.346, 477.533),
        "8": (748.810, 538.715),
        "10": (833.675, 552.157),
    },
    12991: {
        "2": (786.468, 482.868),
        "4": (865.796, 429.547),
        "8": (748.844, 538.695),
        "10": (833.697, 552.135),
    },
    12992: {
        "2": (786.441, 482.886),
        "4": (865.813, 429.541),
        "8": (748.878, 538.674),
        "10": (833.719, 552.112),
    },
    12993: {
        "2": (786.414, 482.904),
        "4": (865.831, 429.536),
        "8": (748.911, 538.654),
        "10": (833.741, 552.090),
    },
    12994: {
        "2": (786.388, 482.921),
        "4": (865.849, 429.530),
        "8": (748.944, 538.634),
        "10": (833.763, 552.068),
    },
}

SMOOTH_BASE: np.ndarray | None = None


def view(index: int = 0) -> dict:
    return {"id": f"Virtual-{index}", "x": index * 1920, "y": 0,
            "width": 1920, "height": 1080, "dpr": 1}


def smooth_base() -> np.ndarray:
    global SMOOTH_BASE
    if SMOOTH_BASE is None:
        rng = np.random.default_rng(897)
        low = np.clip(rng.normal(22, 48, (9, 16, 3)), 2, 180).astype(np.uint8)
        SMOOTH_BASE = np.asarray(
            Image.fromarray(low).resize((1920, 1080), Image.Resampling.BICUBIC),
            dtype=np.uint8,
        )
    return SMOOTH_BASE


def merger_frame(tick: int) -> Image.Image:
    """Evolving dark field with a distinct two-core and merged-core patch."""
    frame = smooth_base().astype(np.int16).copy()
    phase = tick - 12988
    for index in range(24):
        y = 60 + ((index * 137) % 960)
        x = max(4, min(1920 - 9, 60 + ((index * 53) % 500) + phase * 2))
        frame[y:y + 5, x:x + 5] = (220, 200, 180)
    patch_rng = np.random.default_rng(111 if tick <= 12990 else 222)
    patch = patch_rng.integers(40, 235, (33, 33, 3))
    # Rows 465..497, columns 770..802 cover both pre-merge cores and the
    # merged core at the physics-8 coordinates.
    frame[465:498, 770:803] = patch
    return Image.fromarray(np.clip(frame, 0, 255).astype(np.uint8))


def apply_coalescence_overlay(
    path: Path,
    *,
    patches: tuple[tuple[int, int], ...] = (
        (160, 300), (700, 1300), (200, 1400),
    ),
    size: int = 33,
    low: int = 40,
    high: int = 235,
) -> None:
    """Add a strong persistent post-coalescence change outside the local core."""
    with Image.open(path) as opened:
        frame = np.asarray(opened.convert("RGB"), dtype=np.uint8).copy()
    rng = np.random.default_rng(333)
    for top, left in patches:
        frame[top:top + size, left:left + size] = rng.integers(
            low, high, (size, size, 3), dtype=np.uint8
        )
    write_png(path, Image.fromarray(frame))


COALESCENCE_DRIFT_PATCHES = (
    (120, 1300), (220, 1450), (320, 1600), (600, 1350),
    (700, 1500), (800, 1650), (900, 1400),
)
LOW_AMPLITUDE_DRIFT_PATCHES = (
    (150, 300), (300, 1400), (700, 600), (850, 1500), (500, 1200),
)
STRONG_CONTROL_PATCHES = ((160, 1200), (800, 1600))


def apply_low_amplitude_drift(path: Path, amplitude: int = 45) -> None:
    """Add independent low-amplitude drift below the 64-level strong mask."""
    with Image.open(path) as opened:
        frame = np.asarray(opened.convert("RGB"), dtype=np.int16).copy()
    rng = np.random.default_rng(444)
    for top, left in COALESCENCE_DRIFT_PATCHES:
        noise = rng.integers(-amplitude, amplitude + 1, (33, 33, 3))
        region = frame[top:top + 33, left:left + 33]
        frame[top:top + 33, left:left + 33] = np.clip(
            region + noise, 0, 255
        )
    write_png(path, Image.fromarray(frame.astype(np.uint8)))


def set_patch_color(
    path: Path,
    patches: tuple[tuple[int, int], ...],
    value: int,
) -> None:
    with Image.open(path) as opened:
        frame = np.asarray(opened.convert("RGB"), dtype=np.uint8).copy()
    for top, left in patches:
        frame[top:top + 33, left:left + 33] = value
    write_png(path, Image.fromarray(frame))


def apply_patch_delta(
    path: Path,
    patches: tuple[tuple[int, int], ...],
    sign: int,
) -> None:
    with Image.open(path) as opened:
        frame = np.asarray(opened.convert("RGB"), dtype=np.uint8).copy()
    offsets = np.random.default_rng(555).integers(
        70, 111, (33, 33, 3)
    )
    for top, left in patches:
        frame[top:top + 33, left:left + 33] = np.clip(
            128 + sign * offsets, 0, 255
        ).astype(np.uint8)
    write_png(path, Image.fromarray(frame))


def low_amplitude_frame(tick: int) -> Image.Image:
    """Low-amplitude motion with no channel change reaching 64."""
    frame = np.asarray(smooth_base(), dtype=np.int16).copy()
    rng = np.random.default_rng(1000 + tick)
    for top, left in LOW_AMPLITUDE_DRIFT_PATCHES:
        noise = rng.integers(-25, 26, (25, 25, 3))
        region = frame[top:top + 25, left:left + 25]
        frame[top:top + 25, left:left + 25] = np.clip(
            region + noise, 0, 255
        )
    patch_rng = np.random.default_rng(111 if tick <= 12990 else 222)
    frame[455:515, 760:820] = patch_rng.integers(90, 151, (60, 60, 3))
    for top, left in STRONG_CONTROL_PATCHES:
        frame[top:top + 33, left:left + 33] = 128
    return Image.fromarray(frame.astype(np.uint8))


def write_low_amplitude_consecutive(run_dir: Path, refs: Path) -> None:
    for tick in CONSECUTIVE_TICKS:
        write_png(
            run_dir / f"{tick}-Virtual-0.png",
            low_amplitude_frame(tick),
        )
    for tick in (12990, 12991):
        rel = f"seed897-single/survey-{tick}.png"
        write_png(refs / rel, low_amplitude_frame(tick))
        refresh_reference_hash(refs, rel)


def refresh_reference_hash(refs: Path, rel: str) -> None:
    digest = hashlib.sha256((refs / rel).read_bytes()).hexdigest()
    lines = []
    for line in (refs / "frames.sha256").read_text(encoding="utf-8").splitlines():
        parts = line.split(None, 1)
        if len(parts) == 2 and parts[1].strip() == rel:
            line = f"{digest}  {rel}"
        lines.append(line)
    (refs / "frames.sha256").write_text(
        "\n".join(lines) + "\n", encoding="utf-8"
    )


def write_png(path: Path, image: Image.Image) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path, compress_level=1)


def write_references(root: Path) -> Path:
    refs = root / "references"
    group = refs / "seed897-single"
    group.mkdir(parents=True, exist_ok=True)
    lines = []
    for tick in REFERENCE_TICKS:
        path = group / f"survey-{tick}.png"
        write_png(path, merger_frame(tick))
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        lines.append(f"{digest}  seed897-single/survey-{tick}.png\n")
    (refs / "frames.sha256").write_text("".join(sorted(lines)), encoding="utf-8")
    return refs


def centrals(tick: int) -> list[dict]:
    if tick in CORE_POSITIONS:
        positions = CORE_POSITIONS[tick]
    elif tick < 12990:
        positions = CORE_POSITIONS[12988]
    else:
        positions = CORE_POSITIONS[12991]
    result = []
    for ident, (x, y) in positions.items():
        radius = 8.0 if ident == "2" and tick >= 12991 else (
            5.5 if ident == "2" else 3.0
        )
        result.append({
            "id": ident,
            "kind": "blackhole" if ident in ("2", "6", "10") else "central",
            "x": x,
            "y": y,
            "radius": radius,
        })
    return result


def write_merger_evidence(base: Path) -> tuple[Path, Path, Path]:
    evidence = base / "evidence"
    run_dir = evidence / "runs" / "merger"
    run_dir.mkdir(parents=True)
    refs = write_references(base)
    views = [view(0)]
    ticks = sorted(STAR_COUNTS)

    plan = {
        "mode": "held",
        "seed": 897,
        "density": 1200,
        "scene": "survey",
        "views": views,
        "ticks": ticks,
        "extra_state_ticks": [],
        "phases": [],
        "world_config": None,
        "decorative_delay": 4.0,
        "big_bang_tick": 120,
        "late_join_activate_tick": 520,
        "late_join_tick": 600,
        "restart_offsets": [24, 120, 360],
        "seam_tick": 450,
        "motion_tick": 570,
        "quality": 0,
    }
    (run_dir / "plan.json").write_text(json.dumps(plan, indent=2) + "\n",
                                       encoding="utf-8")
    (run_dir / "service.log").write_text(
        STARTUP.format(seed=897)
        + "worldservice: topology configured by first client (1 outputs)\n",
        encoding="utf-8",
    )
    shell = [
        RENDERER,
        "qml: TOPOLOGY startup speed=1 applied by screen='Virtual-0'\n",
        "qml: TOPOLOGY root screen='Virtual-0' view=Virtual-0 "
        "rect=0,0 1920x1080 dpr=1 matched\n",
    ]
    calls = ["phase\tview\tstart_ms\tend_ms\timage\n"]
    receipts = []
    service_lines = []
    for index, tick in enumerate(ticks):
        start = 100_000 + index * 10_000
        end = start + 50
        image = f"{tick}-Virtual-0.png"
        write_png(run_dir / image, merger_frame(tick))
        calls.append(f"{tick}\tVirtual-0\t{start}\t{end}\t{image}\n")
        shell.append(
            f"galacticchaos.pacing.paint: {start - 10} Virtual-0 {tick} 0\n"
        )
        galaxies = 5 if tick <= 12990 else 4
        service_lines.append(
            f"galacticchaos.pacing.publish: {start} {tick} {tick * 8333} "
            f"41472 {galaxies} 0\n"
            f"galacticchaos.visual.cycle: {tick} 0 {tick / 120:.6f}\n"
        )
        count = STAR_COUNTS[tick]
        receipts.append({
            "phase": str(tick),
            "tick": tick,
            "elapsedUsec": tick * 8333,
            "starCount": count,
            "starIds": list(range(1, min(count, 8) + 1)),
            "centrals": centrals(tick),
            "nebulae": [],
            "wallTimeMs": start,
        })
    (run_dir / "calls.tsv").write_text("".join(calls), encoding="utf-8")
    (run_dir / "receipts.jsonl").write_text(
        "".join(json.dumps(item) + "\n" for item in receipts),
        encoding="utf-8",
    )
    (run_dir / "plasmashell.log").write_text("".join(shell), encoding="utf-8")
    with (run_dir / "service.log").open("a", encoding="utf-8") as out:
        out.writelines(service_lines)
    (run_dir / "topology.json").write_text(json.dumps(views) + "\n",
                                           encoding="utf-8")
    manifest = {
        "schema": 1,
        "physics_version": 8,
        "references": str(refs),
        "cases": ["merger"],
        "runs": {"merger": plan},
        "host": {
            "checkout_sha": "a" * 40,
            "staged_service_sha256": "b" * 64,
        },
    }
    (evidence / "manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )
    return evidence, refs, run_dir


def run_checker(evidence: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(CHECKER), str(evidence)],
        capture_output=True, text=True, timeout=60,
    )


COALESCENCE_METRICS = re.compile(
    r"raw correlation (?P<raw>-?[0-9.]+).*?"
    r"masked signed RGB delta correlation (?P<masked>-?[0-9.]+) >= 0\.95 "
    r"on (?P<strong>[0-9]+) strong-change pixels "
    r"\(Viewer alone (?P<viewer_strong>[0-9]+)\), "
    r"unmasked signed RGB delta correlation (?P<unmasked>-?[0-9.]+), "
    r"predicted-after correlation (?P<predicted>-?[0-9.]+)"
)


def coalescence_metrics(output: str) -> dict[str, int | float]:
    match = COALESCENCE_METRICS.search(output)
    if not match:
        raise AssertionError(f"missing coalescence metrics:\n{output}")
    metrics: dict[str, int | float] = {}
    for name, value in match.groupdict().items():
        if name in {"strong", "viewer_strong"}:
            metrics[name] = int(value)
        else:
            metrics[name] = float(value)
    return metrics


def load_receipts(run_dir: Path) -> list[dict]:
    path = run_dir / "receipts.jsonl"
    return [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()
            if line.strip()]


def save_receipts(run_dir: Path, receipts: list[dict]) -> None:
    (run_dir / "receipts.jsonl").write_text(
        "".join(json.dumps(item) + "\n" for item in receipts),
        encoding="utf-8",
    )


class MergerCheckerTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)

    def make_evidence(self):
        return write_merger_evidence(self.base)

    def test_valid_physics_8_merger_evidence_passes(self) -> None:
        evidence, _, _ = self.make_evidence()
        result = run_checker(evidence)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        output = result.stdout
        self.assertIn("RESULT: PASS", output)
        self.assertIn("Star count", output)
        self.assertIn("core", output.lower())
        self.assertIn("local", output.lower())
        self.assertIn("continuous", output.lower())

    def test_valid_strong_coalescence_transition_passes(self) -> None:
        evidence, refs, run_dir = self.make_evidence()
        for tick in CONSECUTIVE_TICKS:
            if tick >= 12991:
                apply_coalescence_overlay(
                    run_dir / f"{tick}-Virtual-0.png"
                )
        rel = "seed897-single/survey-12991.png"
        apply_coalescence_overlay(refs / rel)
        refresh_reference_hash(refs, rel)
        result = run_checker(evidence)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        metrics = coalescence_metrics(result.stdout)
        self.assertLess(metrics["raw"], 0.99)
        self.assertGreaterEqual(metrics["masked"], 0.95)
        self.assertGreaterEqual(metrics["unmasked"], 0.95)
        self.assertGreaterEqual(metrics["predicted"], 0.99)
        self.assertGreater(metrics["strong"], 0)
        self.assertGreater(metrics["viewer_strong"], 0)
        self.assertIn("RESULT: PASS", result.stdout)

    def test_low_amplitude_independent_drift_excluded_from_signed_metric(
        self,
    ) -> None:
        evidence, _, run_dir = self.make_evidence()
        for tick in CONSECUTIVE_TICKS:
            if tick >= 12991:
                apply_low_amplitude_drift(
                    run_dir / f"{tick}-Virtual-0.png"
                )
        result = run_checker(evidence)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        metrics = coalescence_metrics(result.stdout)
        self.assertLess(metrics["unmasked"], 0.95)
        self.assertGreaterEqual(metrics["masked"], 0.95)
        self.assertGreaterEqual(metrics["predicted"], 0.99)
        self.assertGreater(metrics["strong"], 0)
        self.assertEqual(metrics["viewer_strong"], metrics["strong"])
        self.assertIn("RESULT: PASS", result.stdout)

    def test_coalescence_mismatched_jump_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        for tick in CONSECUTIVE_TICKS:
            if tick >= 12991:
                apply_coalescence_overlay(
                    run_dir / f"{tick}-Virtual-0.png",
                    patches=((160, 300),),
                    size=20,
                )
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        failures = [
            line for line in result.stdout.splitlines()
            if line.startswith("FAIL  ")
        ]
        self.assertEqual(len(failures), 1, result.stdout)
        self.assertIn("12990->12991", failures[0])
        metrics = coalescence_metrics(failures[0])
        self.assertGreaterEqual(metrics["raw"], 0.99)
        self.assertLess(metrics["masked"], 0.95)
        self.assertGreaterEqual(metrics["predicted"], 0.99)

    def test_coalescence_missed_motion_fails(self) -> None:
        evidence, refs, run_dir = self.make_evidence()
        write_low_amplitude_consecutive(run_dir, refs)
        rel = "seed897-single/survey-12991.png"
        apply_patch_delta(refs / rel, STRONG_CONTROL_PATCHES, 1)
        refresh_reference_hash(refs, rel)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        failures = [
            line for line in result.stdout.splitlines()
            if line.startswith("FAIL  ")
        ]
        self.assertEqual(len(failures), 1, result.stdout)
        self.assertIn("12990->12991", failures[0])
        metrics = coalescence_metrics(failures[0])
        self.assertLess(metrics["masked"], 0.95)
        self.assertGreater(metrics["strong"], 0)
        self.assertEqual(metrics["viewer_strong"], metrics["strong"])

    def test_coalescence_wrong_direction_fails(self) -> None:
        evidence, refs, run_dir = self.make_evidence()
        write_low_amplitude_consecutive(run_dir, refs)
        rel = "seed897-single/survey-12991.png"
        apply_patch_delta(refs / rel, STRONG_CONTROL_PATCHES, 1)
        refresh_reference_hash(refs, rel)
        for tick in CONSECUTIVE_TICKS:
            if tick >= 12991:
                apply_patch_delta(
                    run_dir / f"{tick}-Virtual-0.png",
                    STRONG_CONTROL_PATCHES,
                    -1,
                )
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        failures = [
            line for line in result.stdout.splitlines()
            if line.startswith("FAIL  ")
        ]
        self.assertEqual(len(failures), 1, result.stdout)
        self.assertIn("12990->12991", failures[0])
        metrics = coalescence_metrics(failures[0])
        self.assertLess(metrics["masked"], -0.99)
        self.assertGreater(metrics["strong"], 0)
        self.assertEqual(metrics["viewer_strong"], metrics["strong"])

    def test_coalescence_zero_strong_changes_fails(self) -> None:
        evidence, refs, run_dir = self.make_evidence()
        write_low_amplitude_consecutive(run_dir, refs)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        failures = [
            line for line in result.stdout.splitlines()
            if line.startswith("FAIL  ")
        ]
        self.assertEqual(len(failures), 1, result.stdout)
        self.assertIn("12990->12991", failures[0])
        metrics = coalescence_metrics(failures[0])
        self.assertEqual(metrics["strong"], 0)
        self.assertEqual(metrics["viewer_strong"], 0)
        self.assertEqual(metrics["masked"], 0.0)

    def test_constant_star_count_fails_instead_of_old_scripted_preset(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        receipts = load_receipts(run_dir)
        for receipt in receipts:
            if receipt["phase"] in {str(tick) for tick in CONSECUTIVE_TICKS}:
                receipt["starCount"] = STAR_COUNTS[12988]
        save_receipts(run_dir, receipts)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("Star count", result.stdout)
        self.assertIn(str(STAR_COUNTS[12988]), result.stdout)

    def test_increasing_star_count_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        receipts = load_receipts(run_dir)
        for receipt in receipts:
            if receipt["phase"] == "12991":
                receipt["starCount"] = STAR_COUNTS[12990] + 1
        save_receipts(run_dir, receipts)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("Star count", result.stdout)

    def test_wrong_core_identity_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        receipts = load_receipts(run_dir)
        for receipt in receipts:
            if receipt["phase"] == "12990":
                for central in receipt["centrals"]:
                    if str(central["id"]) == "6":
                        central["id"] = "99"
        save_receipts(run_dir, receipts)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        output = result.stdout.lower()
        self.assertIn("core", output)
        self.assertIn("12990", result.stdout)

    def test_wrong_core_location_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        receipts = load_receipts(run_dir)
        for receipt in receipts:
            if receipt["phase"] == "12991":
                for central in receipt["centrals"]:
                    if str(central["id"]) == "2":
                        central["x"] += 2.0
        save_receipts(run_dir, receipts)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        output = result.stdout.lower()
        self.assertIn("location", output)
        self.assertIn("12991", result.stdout)

    def test_missing_frame_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        calls = run_dir / "calls.tsv"
        rows = calls.read_text(encoding="utf-8").splitlines(True)
        calls.write_text(
            "".join(row for row in rows if not row.startswith("12992\t")),
            encoding="utf-8",
        )
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("12992", result.stdout)

    def test_frozen_frame_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        source = run_dir / "12992-Virtual-0.png"
        (run_dir / "12993-Virtual-0.png").write_bytes(source.read_bytes())
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn("frozen", result.stdout.lower())
        self.assertIn("12992", result.stdout)
        self.assertIn("12993", result.stdout)

    def test_black_frame_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        black = Image.fromarray(np.zeros((1080, 1920, 3), dtype=np.uint8))
        write_png(run_dir / "12992-Virtual-0.png", black)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        output = result.stdout.lower()
        self.assertIn("black", output)
        self.assertIn("12992", result.stdout)

    def test_one_frame_jump_fails(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        jump = np.random.default_rng(5).integers(
            0, 256, (1080, 1920, 3), dtype=np.uint8
        )
        write_png(run_dir / "12992-Virtual-0.png", Image.fromarray(jump))
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        output = result.stdout.lower()
        self.assertIn("jump", output)
        self.assertIn("12992", result.stdout)

    def test_swapped_core_images_fail_local_reference_check(self) -> None:
        evidence, _, run_dir = self.make_evidence()
        first = run_dir / "12990-Virtual-0.png"
        second = run_dir / "12991-Virtual-0.png"
        first_bytes, second_bytes = first.read_bytes(), second.read_bytes()
        first.write_bytes(second_bytes)
        second.write_bytes(first_bytes)
        result = run_checker(evidence)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        output = result.stdout.lower()
        self.assertIn("local", output)
        self.assertIn("core", output)
        self.assertIn("swapped", output)


if __name__ == "__main__":
    unittest.main()
