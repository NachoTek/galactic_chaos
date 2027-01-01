"""Boundary tests for the trusted outcome evidence validator.

Run from the repository root:
    python3 -m unittest discover -s tests/python -v
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import ssl
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[2]
VALIDATOR = ROOT / "runtime" / "validate-outcome-evidence.py"
PUBLISHER = ROOT / "runtime" / "publish-outcome-audit.py"
STAGE = ROOT / "runtime" / "stage-outcome-evidence.py"
RUNTIME = ROOT / "runtime"
sys.path.insert(0, str(RUNTIME))
from plasma_pace_analysis import analyze_run  # noqa: E402
from audit_evidence import NATIVE_TESTS, VISUAL_TESTS
from test_audit_forgejo import _Server, _certificate  # noqa: E402

HEAD = "0123456789abcdef0123456789abcdef01234567"
RUN_ID = "20261227T010203Z-abc12345"
NESTED_RUN = "20261227T010000Z"
REPOSITORY = "NachoTek/galactic-chaos"
PR_NUMBER = 64
STATUS_TOKEN = "forgejo-write-token-0123456789abcdef"
CHECK_IDS = [
    ("native-suite", "desktop"),
    ("viewer-windows", "desktop"),
    ("viewer-cli", "cli"),
    ("viewer-seed-roundtrip", "cli"),
    ("render-contracts", "visual-design"),
    ("nested-plasma-dual-1080p", "animation"),
]


def png_stub() -> bytes:
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", 1920, 1080, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes((1 + 1920 * 3) * 1080)))
            + chunk(b"IEND", b""))


def scenario_log(check_id, tests=None):
    if check_id in ("native-suite", "render-contracts"):
        if tests is None:
            tests = sorted(NATIVE_TESTS if check_id == "native-suite" else VISUAL_TESTS)
        rows = [f"{i}/{len(tests)} Test #{i}: {test} .......... Passed 0.1 sec"
                for i, test in enumerate(tests, 1)]
        return "\n".join([*rows, f"100% tests passed out of {len(tests)}", ""])
    if check_id == "viewer-seed-roundtrip":
        rows = [f"seed {seed} {phase} layout seed: expected {seed}, got {seed}"
                for seed in (9007199254740993, 18446744073709551615)
                for phase in ("saved", "reopened")]
        return "\n".join([*rows, "resaved layout seed: expected 24301, got 24301", ""])
    if check_id == "viewer-windows":
        return ("visible Viewer windows: expected 1, got 1\n" * 2
                + "initial Single-window size: expected (1280, 800), got (1280, 800)\n"
                + "resized Single-window size: expected (1000, 700), got (1000, 700)\n")
    if check_id == "viewer-cli":
        cases = (
            ("--help", 0, "--single-window"),
            ("--single-window --layout baseline-1080p", 2, "cannot be combined"),
            ("--layout /tmp/broken layout.json", 2, "invalid layout JSON"),
            ("--seed invalid", 2, "needs an integer"),
            ("--density 1201", 2, "choose a valid prototype"),
            ("--scene passage", 2, "choose a valid prototype"),
        )
        return "".join(
            f"{args} exit code: expected {code}, got {code}\n"
            f"{args} includes {diagnostic!r}: expected True, got True\n"
            for args, code, diagnostic in cases
        )
    return f"PASS {check_id}\n"


def summary_text(checks: list[str] | None = None) -> str:
    if checks is None:
        checks = [
            "per-view slicing: each containment renders only its own half-open World slice",
            "real seam crossing: same-tick containments align at the body (see real-seam-pixels.log)",
            "simulation pace matches matrix classifier (dense 2 outputs)",
            "missing-module control: staged import rejected with QML errors and no wallpaper Snapshot()",
            "teardown: no processes remain in the private session",
        ]
    passed = len(checks)
    lines = [
        "Galactic Chaos nested Plasma check — summary",
        "generated: 2026-12-27T01:00:00Z",
        "evidence: /sanitized/nested/20261227T010000Z",
        "geometry: 1920x1080 scale=1 outputs=2",
        "",
        "checks:",
    ] + [f"PASS  {check}" for check in checks] + [
        "",
        f"passed: {passed}  failed: 0  skipped: 0",
        "exit code: 0",
        f"RESULT: PASS {passed}/{passed}",
    ]
    return "\n".join(lines) + "\n"


def write_pace(run_dir: Path) -> None:
    windows = [
        ("4x-w1", 4.0, 1.0, 13.0),
        ("4x-w2", 4.0, 13.5, 25.5),
        ("20x-w1", 20.0, 31.0, 43.0),
        ("20x-w2", 20.0, 43.5, 55.5),
    ]
    pace_4, pace_20 = 3.7, 2.5
    sim_cores, pub_ratio, discarded_rate = 0.98, 0.98, 0.4
    settings_time, end_time = 28.0, 58.0

    def sim_time(t: float) -> float:
        return pace_4 * t if t <= settings_time else pace_4 * settings_time + pace_20 * (t - settings_time)

    def speed(t: float) -> float:
        return 4.0 if t <= settings_time else 20.0

    def ticks_and_us(t: float):
        tick = int(round(sim_time(t) * 120.0))
        elapsed_us = int(round(tick * 1_000_000.0 / 120.0))
        pub_tick = min(int(round(tick * pub_ratio)), tick)
        pub_us = min(int(round(pub_tick * 1_000_000.0 / 120.0)), elapsed_us)
        return tick, elapsed_us, pub_tick, pub_us

    meta = {
        "case": "nested-2",
        "workload": "dense",
        "outputs": 2,
        "density": 1200,
        "seed": 24301,
        "window_seconds": 12,
        "windows": 2,
        "warmup": 2,
        "settle": 0,
        "monotonic_clock": "CLOCK_MONOTONIC",
        "commit": HEAD,
        "branch": "nested",
    }
    (run_dir / "meta.json").write_text(json.dumps(meta) + "\n", encoding="utf-8")
    with (run_dir / "windows.tsv").open("w", encoding="utf-8") as handle:
        handle.write("label\tspeed\tstart_mono_ns\tend_mono_ns\tstart_wall_ms\tend_wall_ms\n")
        for label, spd, start, end in windows:
            handle.write(
                f"{label}\t{spd:g}\t{int(start * 1e9)}\t{int(end * 1e9)}\t"
                f"{int(start * 1000)}\t{int(end * 1000)}\n"
            )
    trace = []
    prev_tick = prev_cpu = prev_discard = 0
    for index in range(int(end_time / 0.05) + 1):
        t = index * 0.05
        tick, elapsed_us, _, _ = ticks_and_us(t)
        tick = max(tick, prev_tick)
        cpu_total = int(round(sim_cores * t * 1e9))
        discard_total = int(round(discarded_rate * t * 1e6))
        call_steps = max(0, tick - prev_tick)
        call_cpu = max(0, cpu_total - prev_cpu)
        call_discard = max(0, discard_total - prev_discard)
        trace.append(
            f"galacticchaos.pacing.advance: {int(t * 1e9)} {cpu_total} {tick} "
            f"{discard_total} {tick} {elapsed_us} {speed(t):g} {call_cpu} "
            f"{int(0.05e9)} {call_steps} {call_discard}"
        )
        prev_tick, prev_cpu, prev_discard = tick, cpu_total, discard_total
    stage = {index * 0.1: "world" for index in range(int(end_time / 0.1) + 1)}
    for index in range(int(end_time / 0.25) + 1):
        stage[index * 0.25] = "pub"
    for t in sorted(stage):
        tick, elapsed_us, pub_tick, pub_us = ticks_and_us(t)
        trace.append(
            f"galacticchaos.pacing.world: {int(round(t * 1e9))} {tick} "
            f"{elapsed_us} {pub_tick} {pub_us} {speed(t):g}"
        )
        if stage[t] == "pub":
            trace.append(
                f"galacticchaos.pacing.publication: {int(round(t * 1e9))} "
                f"{pub_tick} {pub_us} {tick} {elapsed_us} {speed(t):g}"
            )
    (run_dir / "service.log").write_text(
        "worldservice: topology=/sanitized/topology.json outputs=[Virtual-0,Virtual-1]\n"
        + "\n".join(trace) + "\n",
        encoding="utf-8",
    )
    monitor = [json.dumps({"kind": "clock", "mono_clock": "CLOCK_MONOTONIC"})]
    for index in range(int(end_time / 0.1) + 1):
        t = index * 0.1
        monitor.append(
            json.dumps(
                {
                    "kind": "cpu",
                    "mono_ns": int(round(t * 1e9)),
                    "wall_ms": int(t * 1000),
                    "pid": 1234,
                    "cpu_usec": int(round(1.6 * t * 1e6)),
                }
            )
        )
    for index in range(int(end_time / 0.2) + 1):
        t = index * 0.2
        if t <= settings_time:
            sim, spd = 3.7 * t, 4.0
        else:
            sim, spd = 3.7 * settings_time + 2.5 * (t - settings_time), 20.0
        tick = int(round(sim * 120.0))
        elapsed = int(round(tick * 1_000_000.0 / 120.0))
        pub_tick = min(int(round(tick * 0.98)), tick)
        pub_us = min(int(round(pub_tick * 1_000_000.0 / 120.0)), elapsed)
        monitor.append(
            json.dumps(
                {
                    "kind": "props",
                    "mono_ns": int(round(t * 1e9)),
                    "wall_ms": int(t * 1000),
                    "speed": spd,
                    "tick": pub_tick,
                    "elapsedUsec": pub_us,
                    "worldTick": tick,
                    "worldElapsedUsec": elapsed,
                }
            )
        )
    (run_dir / "monitor.jsonl").write_text("\n".join(monitor) + "\n", encoding="utf-8")
    (run_dir / "settings-probe.log").write_text(
        "Totals: 3 passed, 0 failed, 0 skipped\n", encoding="utf-8"
    )
    result = analyze_run(run_dir)
    assert result["passed"], result["criteria"]


def build_bundle(bundle: Path, *, head: str = HEAD, run_id: str = RUN_ID) -> None:
    nested = bundle / "nested" / NESTED_RUN
    (nested / "pace").mkdir(parents=True)
    checks = []
    for check_id, profile in CHECK_IDS:
        log = bundle / f"{check_id}.log"
        log.write_text(scenario_log(check_id), encoding="utf-8")
        checks.append(
            {
                "id": check_id,
                "profile": profile,
                "status": "passed",
                "exit_code": 0,
                "log": log.name,
            }
        )
    (bundle / "worker.json").write_text(
        json.dumps({"head": head, "run_id": run_id, "checks": checks}, indent=2) + "\n",
        encoding="utf-8",
    )
    views = [
        {"id": "Virtual-0", "width": 1920, "height": 1080, "dpr": 1.0, "x": 0, "y": 0},
        {"id": "Virtual-1", "width": 1920, "height": 1080, "dpr": 1.0, "x": 1920, "y": 0},
    ]
    topology = [
        {key: v[key] for key in ("id", "x", "y", "width", "height", "dpr")}
        for v in views
    ]
    (nested / "summary.txt").write_text(summary_text(), encoding="utf-8")
    (nested / "views.txt").write_text(
        "Virtual-0 1920 1080 1 0 0\nVirtual-1 1920 1080 1 1920 0\n", encoding="utf-8"
    )
    (nested / "topology.json").write_text(json.dumps(topology) + "\n", encoding="utf-8")
    seam_paints = [
        "galacticchaos.pacing.paint: 3000 Virtual-0 6502 0",
        "galacticchaos.pacing.paint: 3001 Virtual-1 6502 0",
    ]
    (nested / "real-seam.log").write_text(
        "id=sentinel-1, kind=central, x=1919.7, y=443.3, radius=12.0, "
        "elapsedUsec=54183333, render ticks=6502/6502\n",
        encoding="utf-8",
    )
    (nested / "real-seam-pixels.log").write_text(
        "\n".join(seam_paints)
        + "\nobject sentinel-1: world x=1919.70 y=443.30\n"
        + "\n".join(f"PASS  assertion {i}" for i in range(5))
        + "\npassed: 5  failed: 0\n",
        encoding="utf-8",
    )
    for view in views:
        (nested / f"real-seam-{view['id']}.png").write_bytes(png_stub())
    write_pace(nested / "pace")


def write_metadata(path: Path, head: str = HEAD, run_id: str = RUN_ID) -> None:
    path.write_text(
        json.dumps({"schema_version": 1, "head": head, "run_id": run_id}) + "\n",
        encoding="utf-8",
    )


class ValidatorTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.bundle = self.base / "bundle"
        self.bundle.mkdir()
        build_bundle(self.bundle)
        self.metadata = self.base / "metadata.json"
        write_metadata(self.metadata)

    def run_validator(self, bundle: Path | None = None) -> tuple[int, dict]:
        proc = subprocess.run(
            [
                sys.executable,
                str(VALIDATOR),
                "--bundle",
                str(bundle or self.bundle),
                "--metadata",
                str(self.metadata),
                "--json",
            ],
            capture_output=True,
            text=True,
        )
        self.assertNotIn("Traceback", proc.stdout + proc.stderr)
        try:
            result = json.loads(proc.stdout)
        except json.JSONDecodeError:
            self.fail(f"validator did not emit JSON: {proc.stdout}\n{proc.stderr}")
        return proc.returncode, result

    def assert_rejected(self, fragment: str | None = None) -> dict:
        code, result = self.run_validator()
        self.assertEqual(code, 1, result)
        self.assertFalse(result["ok"])
        self.assertTrue(result["errors"])
        if fragment is not None:
            self.assertIn(fragment, "\n".join(result["errors"]))
        return result

    def nested(self) -> Path:
        return self.bundle / "nested" / NESTED_RUN

    def test_canonical_config_requires_seed_roundtrip_required(self):
        config = json.loads((ROOT / "verification.json").read_text(encoding="utf-8"))
        checks = {c["id"]: c for p in config["profiles"].values() for c in p["checks"]}
        self.assertIn("viewer-seed-roundtrip", checks)
        self.assertNotIn("required", checks["viewer-seed-roundtrip"])

    def test_valid_bundle_passes_with_worker_inventory_and_binding(self):
        code, result = self.run_validator()
        self.assertEqual(code, 0, result)
        self.assertTrue(result["ok"])
        self.assertEqual(result["head"], HEAD)
        self.assertEqual(result["run_id"], RUN_ID)
        self.assertEqual(result["profiles"], ["desktop", "cli", "visual-design", "animation"])
        self.assertEqual([c["id"] for c in result["checks"]], [cid for cid, _ in CHECK_IDS])
        self.assertEqual(result["errors"], [])

    def test_missing_worker_receipt_is_rejected(self):
        (self.bundle / "worker.json").unlink()
        self.assert_rejected("worker.json")

    def test_omitted_check_is_rejected(self):
        worker_path = self.bundle / "worker.json"
        worker = json.loads(worker_path.read_text(encoding="utf-8"))
        worker["checks"] = [c for c in worker["checks"] if c["id"] != "viewer-seed-roundtrip"]
        worker_path.write_text(json.dumps(worker), encoding="utf-8")
        self.assert_rejected("inventory differs")

    def test_failed_or_skipped_check_is_rejected(self):
        worker_path = self.bundle / "worker.json"
        worker = json.loads(worker_path.read_text(encoding="utf-8"))
        worker["checks"][3]["status"] = "skipped"
        worker["checks"][3]["exit_code"] = None
        worker_path.write_text(json.dumps(worker), encoding="utf-8")
        self.assert_rejected("status is 'skipped'")

    def test_missing_or_empty_scenario_log_is_rejected(self):
        (self.bundle / "viewer-cli.log").unlink()
        self.assert_rejected("missing scenario log")
        (self.bundle / "viewer-cli.log").write_text("", encoding="utf-8")
        self.assert_rejected("scenario log is empty")

    def test_render_results_cannot_omit_registered_tests(self):
        log = self.bundle / "render-contracts.log"
        log.write_text("1/1 Test #1: render-worldview ..... Passed 0.1 sec\n100% tests passed out of 1\n")
        self.assert_rejected("missing passing tests".capitalize())

    def test_required_inventories_include_current_main_tests(self):
        self.assertIn("render-worldview-pixels", VISUAL_TESTS)
        self.assertIn("render-worldview-pixels", NATIVE_TESTS)
        self.assertIn("viewer-arrangement-ui", NATIVE_TESTS)
        self.assertIn("viewer-arrangement-drag-render", NATIVE_TESTS)

    def test_omitting_current_main_tests_is_rejected(self):
        cases = [
            ("render-contracts", "render-worldview-pixels"),
            ("native-suite", "viewer-arrangement-ui"),
            ("native-suite", "viewer-arrangement-drag-render"),
        ]
        for check_id, missing in cases:
            with self.subTest(check_id=check_id, missing=missing):
                original = scenario_log(check_id)
                expected = NATIVE_TESTS if check_id == "native-suite" else VISUAL_TESTS
                log = self.bundle / f"{check_id}.log"
                log.write_text(scenario_log(check_id, sorted(expected - {missing})), encoding="utf-8")
                self.assert_rejected(missing)
                log.write_text(original, encoding="utf-8")

    def test_preview_matches_required_capture_or_is_omitted(self):
        preview = self.bundle / "preview.png"
        first = (self.nested() / "real-seam-Virtual-0.png").read_bytes()
        second = (self.nested() / "real-seam-Virtual-1.png").read_bytes()
        code, result = self.run_validator()
        self.assertEqual(code, 0, result)  # Older archives without preview still pass.

        preview.write_bytes(first)
        code, result = self.run_validator()
        self.assertEqual(code, 0, result)
        preview.write_bytes(second)
        code, result = self.run_validator()
        self.assertEqual(code, 0, result)
        preview.write_bytes(first + b"changed")
        self.assert_rejected("preview.png must be byte-identical to a required nested seam capture")
        preview.write_bytes(first)

    def test_preview_with_bad_views_is_rejected(self):
        preview = self.bundle / "preview.png"
        preview.write_bytes((self.nested() / "real-seam-Virtual-0.png").read_bytes())
        (self.nested() / "views.txt").write_text("invalid\n", encoding="utf-8")
        result = self.assert_rejected("views.txt has an invalid line")
        self.assertIn("preview.png must be byte-identical to a required nested seam capture",
                      "\n".join(result["errors"]))

    def test_stage_archive_includes_matching_preview_at_root(self):
        raw = self.base / "raw"
        raw.mkdir()
        shutil.copyfile(self.bundle / "worker.json", raw / "worker.json")
        for log in self.bundle.glob("*.log"):
            shutil.copyfile(log, raw / log.name)
        source = self.nested()
        run = raw / "nested" / NESTED_RUN
        (run / "pace").mkdir(parents=True)
        for name in ("summary.txt", "views.txt", "topology.json", "real-seam.log",
                     "real-seam-pixels.log", "real-seam-Virtual-0.png",
                     "real-seam-Virtual-1.png"):
            shutil.copyfile(source / name, run / name)
        for name in ("meta.json", "windows.tsv", "monitor.jsonl"):
            shutil.copyfile(source / "pace" / name, run / "pace" / name)
        shutil.copyfile(source / "pace" / "service.log", run / "worldservice.log")
        shutil.copyfile(source / "pace" / "settings-probe.log", run / "settings-probe.log")

        archive = self.base / "staged.zip"
        proc = subprocess.run(
            [sys.executable, str(STAGE), "--private-output", str(raw), "--archive", str(archive)],
            capture_output=True, text=True, check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stderr)
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        self.assertEqual(proc.stdout.strip().splitlines()[-1], digest)
        with ZipFile(archive) as bundle:
            names = set(bundle.namelist())
            self.assertIn("preview.png", names)
            self.assertEqual(bundle.read("preview.png"),
                             (run / "real-seam-Virtual-0.png").read_bytes())
            self.assertIn("worker.json", names)
            self.assertNotIn("/", {name.split("/", 1)[0] for name in names} - {"nested"})
        staged = self.base / "staged"
        staged.mkdir()
        with ZipFile(archive) as bundle:
            bundle.extractall(staged)
        self.assertEqual((staged / "preview.png").read_bytes(),
                         (run / "real-seam-Virtual-0.png").read_bytes())

    def test_skipped_seed_log_overrides_passing_receipt(self):
        (self.bundle / "viewer-seed-roundtrip.log").write_text("SKIP seed\n")
        self.assert_rejected("lacks the exact saved and reopened seeds")

    def test_truncated_seam_image_is_rejected(self):
        (self.nested() / "real-seam-Virtual-0.png").write_bytes(png_stub()[:40])
        self.assert_rejected("not a complete 1920x1080 PNG")

    def test_unrelated_nested_log_is_rejected(self):
        (self.nested() / "unrelated.log").write_text("private log\n")
        self.assert_rejected("unexpected nested evidence files")

    def test_metadata_without_optional_schema_version_is_accepted(self):
        self.metadata.write_text(
            json.dumps({"head": HEAD, "run_id": RUN_ID}) + "\n", encoding="utf-8"
        )
        code, result = self.run_validator()
        self.assertEqual(code, 0, result)

    def test_stale_worker_head_is_rejected(self):
        worker_path = self.bundle / "worker.json"
        worker = json.loads(worker_path.read_text(encoding="utf-8"))
        worker["head"] = "f" * 40
        worker_path.write_text(json.dumps(worker), encoding="utf-8")
        self.assert_rejected("trusted metadata head")

    def test_metadata_run_id_mismatch_is_rejected(self):
        write_metadata(self.metadata, run_id="different-run")
        self.assert_rejected("trusted metadata run_id")

    def test_short_dense_windows_are_rejected_by_real_timestamps(self):
        path = self.nested() / "pace" / "windows.tsv"
        lines = path.read_text(encoding="utf-8").splitlines()
        header = lines[0]
        rows = [line.split("\t") for line in lines[1:]]
        with path.open("w", encoding="utf-8") as handle:
            handle.write(header + "\n")
            for fields in rows:
                start_ns = int(fields[2])
                start_wall = int(fields[4])
                fields[3] = str(start_ns + 2_000_000_000)
                fields[5] = str(start_wall + 2000)
                handle.write("\t".join(fields) + "\n")
        self.assert_rejected("expected official 12 s windows")

    def test_just_under_twelve_second_windows_are_rejected(self):
        path = self.nested() / "pace" / "windows.tsv"
        lines = path.read_text(encoding="utf-8").splitlines()
        header = lines[0]
        rows = [line.split("\t") for line in lines[1:]]
        with path.open("w", encoding="utf-8") as handle:
            handle.write(header + "\n")
            for fields in rows:
                start_ns = int(fields[2])
                start_wall = int(fields[4])
                fields[3] = str(start_ns + 11_999_000_000)
                fields[5] = str(start_wall + 11999)
                handle.write("\t".join(fields) + "\n")
        self.assert_rejected("expected official 12 s windows")

    def test_nested_pace_metadata_must_record_official_windows(self):
        path = self.nested() / "pace" / "meta.json"
        meta = json.loads(path.read_text(encoding="utf-8"))
        meta["window_seconds"] = 2
        path.write_text(json.dumps(meta) + "\n", encoding="utf-8")
        self.assert_rejected("window_seconds")

    def test_stale_nested_pace_commit_is_rejected(self):
        meta_path = self.nested() / "pace" / "meta.json"
        meta = json.loads(meta_path.read_text(encoding="utf-8"))
        meta["commit"] = "e" * 40
        meta_path.write_text(json.dumps(meta), encoding="utf-8")
        self.assert_rejected("commit must be")

    def test_nested_summary_skip_or_failure_is_rejected(self):
        summary = self.nested() / "summary.txt"
        text = summary.read_text(encoding="utf-8")
        summary.write_text(
            text.replace(
                "PASS  teardown: no processes remain in the private session",
                "SKIP  teardown: no processes remain in the private session",
            ),
            encoding="utf-8",
        )
        self.assert_rejected("failures or skips")

    def test_nested_summary_missing_required_outcome_is_rejected(self):
        summary = self.nested() / "summary.txt"
        checks = [
            "per-view slicing: each containment renders only its own half-open World slice",
            "real seam crossing: same-tick containments align at the body (see real-seam-pixels.log)",
            "simulation pace matches matrix classifier (dense 2 outputs)",
            "missing-module control: staged import rejected with QML errors and no wallpaper Snapshot()",
        ]
        summary.write_text(summary_text(checks), encoding="utf-8")
        self.assert_rejected("teardown")

    def test_nested_wrong_geometry_is_rejected(self):
        (self.nested() / "views.txt").write_text(
            "Virtual-0 1280 800 1 0 0\nVirtual-1 1280 800 1 1280 0\n", encoding="utf-8"
        )
        self.assert_rejected("dual 1920x1080")

    def test_nested_topology_mismatch_is_rejected(self):
        topology_path = self.nested() / "topology.json"
        topology = json.loads(topology_path.read_text(encoding="utf-8"))
        topology[1]["x"] = 2560
        topology_path.write_text(json.dumps(topology), encoding="utf-8")
        self.assert_rejected("topology.json does not match")

    def test_same_tick_seam_violation_is_rejected(self):
        seam = self.nested() / "real-seam.log"
        seam.write_text(
            seam.read_text(encoding="utf-8").replace("render ticks=6502/6502", "render ticks=6502/6503"),
            encoding="utf-8",
        )
        self.assert_rejected("same-tick painted body proof")

    def test_seam_paint_tick_mismatch_is_rejected(self):
        pixels = self.nested() / "real-seam-pixels.log"
        pixels.write_text(
            pixels.read_text(encoding="utf-8").replace("Virtual-1 6502 0", "Virtual-1 6503 0"),
            encoding="utf-8",
        )
        self.assert_rejected("same-tick painted body proof")

    def test_missing_seam_capture_is_rejected(self):
        (self.nested() / "real-seam-Virtual-1.png").unlink()
        self.assert_rejected("missing nested seam capture")

    def test_pace_failure_is_rejected_independently_of_raw_traces(self):
        (self.nested() / "pace" / "monitor.jsonl").write_text("", encoding="utf-8")
        self.assert_rejected("pace analyzer rejected raw evidence")

    def test_flat_nonsaturated_dense_pace_is_rejected(self):
        service = self.nested() / "pace" / "service.log"
        lines = []
        for line in service.read_text(encoding="utf-8").splitlines():
            if line.startswith("galacticchaos.pacing.advance:"):
                fields = line.split()
                fields[2] = str(int(fields[2]) // 10)
                lines.append(" ".join(fields))
            else:
                lines.append(line)
        service.write_text("\n".join(lines) + "\n", encoding="utf-8")
        self.assert_rejected("capacity-aware pace")

    def test_missing_nested_pace_file_is_rejected(self):
        (self.nested() / "pace" / "windows.tsv").unlink()
        self.assert_rejected("missing nested pace evidence")

    def test_symlink_is_rejected(self):
        target = self.nested() / "summary.txt"
        real = self.base / "real-summary.txt"
        real.write_text(target.read_text(encoding="utf-8"), encoding="utf-8")
        target.unlink()
        target.symlink_to(real)
        self.assert_rejected("symlink")

    def test_special_file_is_rejected(self):
        os.mkfifo(self.nested() / "pipe")
        self.assert_rejected("special file")

    def test_bundle_root_symlink_is_rejected(self):
        link = self.base / "bundle-link"
        link.symlink_to(self.bundle, target_is_directory=True)
        code, result = self.run_validator(link)
        self.assertEqual(code, 1)
        self.assertIn("link", "\n".join(result["errors"]))

    def test_unexpected_top_level_file_is_rejected(self):
        (self.bundle / "extra.json").write_text("{}\n", encoding="utf-8")
        self.assert_rejected("unexpected top-level")

    def test_nested_path_under_preview_name_without_preview_is_rejected(self):
        (self.bundle / "preview.png").mkdir()
        (self.bundle / "preview.png" / "extra.txt").write_text("extra\n", encoding="utf-8")
        self.assert_rejected("unexpected top-level evidence file: preview.png/extra.txt")

    def test_multiple_nested_runs_are_rejected(self):
        shutil.copytree(self.nested(), self.bundle / "nested" / "20261227T010001Z")
        self.assert_rejected("exactly one run directory")


class PublishOutcomeStdoutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cert_dir, cert, key = _certificate()
        cls.ssl_context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        cls.ssl_context.load_cert_chain(str(cert), str(key))
        cls.cert_path = Path(cls.cert_dir.name) / "cert.pem"

    @classmethod
    def tearDownClass(cls):
        cls.cert_dir.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.bundle = self.base / "bundle"
        self.bundle.mkdir()
        build_bundle(self.bundle)
        first = (self.bundle / "nested" / NESTED_RUN / "real-seam-Virtual-0.png").read_bytes()
        (self.bundle / "preview.png").write_bytes(first)
        self.archive = self.base / "evidence.zip"
        self.receipt = self.base / "receipt.json"
        self.rebuild_archive()

    def rebuild_archive(self):
        with ZipFile(self.archive, "w", ZIP_DEFLATED) as bundle:
            for path in sorted(self.bundle.rglob("*")):
                if path.is_file():
                    bundle.write(path, path.relative_to(self.bundle).as_posix())
        digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        self.receipt.write_text(json.dumps({
            "schema_version": 1, "head": HEAD, "run_id": RUN_ID,
            "repository": REPOSITORY, "pr": PR_NUMBER, "archive_sha256": digest,
        }) + "\n", encoding="utf-8")

    def run_publisher(self, *extra):
        return subprocess.run(
            [sys.executable, str(PUBLISHER), "--archive", str(self.archive),
             "--metadata", str(self.receipt), *extra],
            capture_output=True, text=True, check=False,
        )

    def test_validation_only_retains_validator_stdout_and_status(self):
        valid = self.run_publisher()
        self.assertEqual(valid.returncode, 0, valid.stderr)
        self.assertTrue(valid.stdout.startswith(f"VALID evidence for head {HEAD} run {RUN_ID}"), valid.stdout)
        self.assertIn("6 checks across 4 profiles", valid.stdout)
        self.assertEqual(valid.stderr, "")

        (self.bundle / "viewer-cli.log").unlink()
        self.rebuild_archive()
        invalid = self.run_publisher()
        self.assertEqual(invalid.returncode, 1)
        self.assertIn("INVALID evidence", invalid.stdout)
        self.assertIn("missing scenario log: viewer-cli.log", invalid.stdout)
        self.assertNotIn("Traceback", invalid.stdout + invalid.stderr)

    def test_publish_stdout_is_only_the_status_json(self):
        self.evidence_url = None
        self.posted = []

        def route(method, path, body):
            if method == "GET" and path == "/evidence.zip":
                return 200, {}, self.archive.read_bytes()
            if method == "GET" and path == f"/api/v1/repos/{REPOSITORY}/pulls/{PR_NUMBER}":
                return 200, {}, json.dumps({
                    "number": PR_NUMBER, "state": "open",
                    "base": {"ref": "main", "repo": {"full_name": REPOSITORY}},
                    "head": {"sha": HEAD, "repo": {"full_name": REPOSITORY}},
                }).encode()
            if method == "POST" and path == f"/api/v1/repos/{REPOSITORY}/statuses/{HEAD}":
                payload = json.loads(body)
                self.posted.append(payload)
                return 201, {}, json.dumps({"id": 77}).encode()
            if method == "GET" and path == f"/api/v1/repos/{REPOSITORY}/commits/{HEAD}/statuses":
                return 200, {}, json.dumps([{
                    "id": 77, "context": self.posted[-1]["context"],
                    "status": self.posted[-1]["state"],
                    "target_url": self.posted[-1]["target_url"],
                }]).encode()
            return 404, {}, b"{}"

        server = _Server("publisher", [], route, self.ssl_context)
        self.addCleanup(server.close)
        root = server.root
        self.evidence_url = root + "/evidence.zip"
        env = dict(os.environ, SSL_CERT_FILE=str(self.cert_path),
                   GALACTIC_CHAOS_STATUS_TOKEN=STATUS_TOKEN)
        result = subprocess.run(
            [sys.executable, str(PUBLISHER), "--archive", str(self.archive),
             "--metadata", str(self.receipt), "--api-root", root + "/api/v1",
             "--repository", REPOSITORY, "--pr", str(PR_NUMBER),
             "--evidence-url", self.evidence_url],
            capture_output=True, text=True, check=False, env=env, timeout=60,
        )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertNotIn("VALID evidence", result.stdout)
        self.assertIn("VALID evidence", result.stderr)
        self.assertEqual(json.loads(result.stdout), {
            "id": 77, "sha": HEAD, "context": "outcome-verification/full-audit",
            "status": "success", "target_url": self.evidence_url,
        })
        self.assertEqual(len(self.posted), 1)
        self.assertEqual(self.posted[0]["context"], "outcome-verification/full-audit")
        self.assertEqual(self.posted[0]["state"], "success")

    def test_publish_validation_failure_keeps_diagnostics_on_stderr(self):
        (self.bundle / "viewer-cli.log").unlink()
        self.rebuild_archive()
        result = self.run_publisher(
            "--api-root", "https://127.0.0.1:1/api/v1",
            "--repository", REPOSITORY, "--pr", str(PR_NUMBER),
            "--evidence-url", "https://127.0.0.1:1/evidence.zip",
        )
        self.assertEqual(result.returncode, 1)
        self.assertEqual(result.stdout, "")
        self.assertIn("INVALID evidence", result.stderr)
        self.assertIn("missing scenario log: viewer-cli.log", result.stderr)
        self.assertNotIn("Traceback", result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
