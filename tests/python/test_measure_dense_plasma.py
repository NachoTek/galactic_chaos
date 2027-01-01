"""Installed dense-plasma measurement CLI and summary contracts.

These tests stay at the two public boundaries: the measurement command line
and the evidence summary command. They build small synthetic evidence trees,
so they do not build the app, start Plasma, or use a GPU.
"""
from __future__ import annotations

import hashlib
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MEASURE = ROOT / "runtime" / "measure-dense-plasma.sh"
SUMMARY = ROOT / "runtime" / "summarize-dense-plasma.py"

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


def run_measure(*args: str) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["bash", str(MEASURE), *args],
        capture_output=True, text=True, timeout=20,
    )


def write_timing_run(
    root: Path,
    outputs: int = 4,
    seed: int = 8,
    ticks=(100, 200, 300, 400, 500),
) -> Path:
    timing = root / "timing"
    timing.mkdir(parents=True, exist_ok=True)
    (root / "host.txt").write_text(
        "Linux 7.4.0-2-cachyos\n"
        "Model name:                              AMD Ryzen 5 3600X 6-Core Processor\n"
        "kwin 6.8.4\n"
        "plasmashell 6.8.4\n",
        encoding="utf-8",
    )
    base_ms = 10_000
    publish_times = {}
    service = [STARTUP.format(seed=seed)]
    for index, tick in enumerate(ticks):
        time_ms = base_ms + index * 1000
        publish_times[tick] = time_ms
        service.append(
            f"galacticchaos.pacing.publish: {time_ms} {tick} {tick * 8333} "
            f"41472 5 0\n"
        )
    (timing / "service.log").write_text("".join(service), encoding="utf-8")

    shell = [
        RENDERER,
        "qml: TOPOLOGY startup speed=1 applied by screen='Virtual-0'\n",
    ]
    for view in range(outputs):
        shell.append(
            f"qml: TOPOLOGY root screen='Virtual-{view}' view=Virtual-{view} "
            f"rect={view * 1920},0 1920x1080 dpr=1 matched\n"
        )
    # Each View paints at distinct cadences and intervals, with a duplicate
    # trace line for Virtual-0 tick 400 that must not be counted twice.
    for index, tick in enumerate(ticks):
        publish_time = publish_times[tick]
        for view in range(outputs):
            if view == 0:
                entry = (publish_time + (100, 400, 100, 600)[index % 4],
                         tick, index % 2)
            elif view == 1:
                if index == 3:
                    continue
                entry = (publish_time + 200, tick, 2)
            elif view == 2:
                entry = (publish_time + 300, tick, 1)
            else:
                if index % 2:
                    continue
                entry = (publish_time + 300, tick, 0)
            shell.append(
                f"galacticchaos.pacing.paint: {entry[0]} Virtual-{view} "
                f"{entry[1]} {entry[2]}\n"
            )
            if view == 0 and index == 3:
                shell.append(
                    f"galacticchaos.pacing.paint: {publish_time + 900} Virtual-0 "
                    f"{tick} 1\n"
                )
    (timing / "plasmashell.log").write_text("".join(shell), encoding="utf-8")
    return root


def summarize(root: Path, *extra: str, scene="survey", outputs=4, run="timing",
              timeout=20) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(SUMMARY), str(root), scene, str(outputs), run, *extra],
        capture_output=True, text=True, timeout=timeout,
    )


def write_captures(root: Path, outputs: int = 4, images: bool = True,
                   image_bytes: bytes = b"non-empty-png") -> Path:
    captures = root / "captures"
    captures.mkdir()
    for name in ("service.log", "plasmashell.log"):
        (captures / name).write_text(
            (root / "timing" / name).read_text(encoding="utf-8"),
            encoding="utf-8",
        )
    calls = ["phase\tview\tstart_ms\tend_ms\timage\n"]
    for view in range(outputs):
        image = f"survey-Virtual-{view}.png"
        calls.append(
            f"survey\tVirtual-{view}\t10900\t10950\t{image}\n"
        )
        if images:
            (captures / image).write_bytes(image_bytes)
    (captures / "calls.tsv").write_text("".join(calls), encoding="utf-8")
    return captures


def write_held_captures(
    root: Path,
    outputs: int = 4,
    tick: int = 300,
    stars: int = 41472,
    qualities=(1, 1, 1, 1),
    paint_ticks=None,
    images: bool = True,
) -> Path:
    captures = root / "captures"
    captures.mkdir(exist_ok=True)
    publish_time = 20_000
    (captures / "service.log").write_text(
        STARTUP.format(seed=8)
        + f"galacticchaos.pacing.publish: {publish_time} {tick} "
        f"{tick * 8333} {stars} 5 0\n",
        encoding="utf-8",
    )
    shell = [
        RENDERER,
        "qml: TOPOLOGY startup speed=1 applied by screen='Virtual-0'\n",
    ]
    for view in range(outputs):
        shell.append(
            f"qml: TOPOLOGY root screen='Virtual-{view}' view=Virtual-{view} "
            f"rect={view * 1920},0 1920x1080 dpr=1 matched\n"
        )
    ticks = list(paint_ticks) if paint_ticks is not None else [tick] * outputs
    for view in range(outputs):
        shell.append(
            f"galacticchaos.pacing.paint: {publish_time + 50 + view * 10} "
            f"Virtual-{view} {ticks[view]} {qualities[view]}\n"
        )
    (captures / "plasmashell.log").write_text("".join(shell), encoding="utf-8")
    calls = ["phase\tview\tstart_ms\tend_ms\timage\n"]
    for view in range(outputs):
        image = f"survey-Virtual-{view}.png"
        start = publish_time + 200 + view * 100
        calls.append(f"survey\tVirtual-{view}\t{start}\t{start + 50}\t{image}\n")
        if images:
            (captures / image).write_bytes(b"non-empty-png")
    (captures / "calls.tsv").write_text("".join(calls), encoding="utf-8")
    return captures


class MeasureCliTests(unittest.TestCase):
    def test_bad_output_count_exits_2_before_touching_paths(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            for count in ("0", "3", "5"):
                result = run_measure(
                    "/no/such/build", str(evidence), "survey", count,
                )
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertFalse(evidence.exists())

    def test_supported_counts_reach_later_validation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            for count in ("1", "2", "4"):
                result = run_measure(
                    "/no/such/build", str(evidence), "survey", count,
                    "--window", "900:100",
                )
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertNotIn("output count", result.stderr.lower())
                self.assertFalse(evidence.exists())

    def test_retired_scripted_scenes_stay_retired(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            for scene in ("passage", "merger", "starburst"):
                result = run_measure(
                    "/no/such/build", str(evidence), scene, "1",
                )
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertFalse(evidence.exists())

    def test_bad_seed_window_and_option_exit_2(self) -> None:
        cases = [
            (["--seed", "abc"], "seed"),
            (["--window", "100"], "window"),
            (["--window", "100:100"], "window"),
            (["--window", "200-100"], "window"),
            (["--publish-hz", "0"], "publish"),
            (["--seed", "8", "--window", "300-600", "--bogus"], "bogus"),
            (["--bogus"], "bogus"),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            for options, label in cases:
                result = run_measure(
                    "/no/such/build", str(evidence), "survey", "4", *options,
                )
                self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
                self.assertIn(label, (result.stdout + result.stderr).lower())
                self.assertFalse(evidence.exists())

    def test_out_of_range_window_ticks_exit_2_before_installation(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            for window in (
                "240:18446744073709552816",
                "000240:00018446744073709552816",
                "18446744073709552816:18446744073709552820",
                "9223372036854775687:9223372036854775688",
            ):
                result = run_measure(
                    "/no/such/build", str(evidence), "survey", "4",
                    "--window", window,
                )
                self.assertEqual(result.returncode, 2,
                                 result.stdout + result.stderr)
                self.assertIn("window", result.stderr.lower())
                self.assertFalse(evidence.exists())

    def test_window_ticks_accept_leading_zeros_after_range_check(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            result = run_measure(
                "/no/such/build", str(evidence), "survey", "4",
                "--window", "000240:0001200",
            )
            self.assertNotEqual(result.returncode, 2,
                                result.stdout + result.stderr)
            self.assertNotIn("window", result.stderr.lower())
            self.assertFalse(evidence.exists())

    def test_special_modes_reject_four_views_and_keep_one_or_two(self) -> None:
        special = [
            ["--visual-parity"],
            ["--supernova-parity", "120"],
            ["--supernova-live", "120"],
        ]
        with tempfile.TemporaryDirectory() as tmp:
            evidence = Path(tmp) / "evidence"
            for mode in special:
                rejected = run_measure(
                    "/no/such/build", str(evidence), "survey", "4", *mode,
                )
                self.assertEqual(rejected.returncode, 2,
                                 rejected.stdout + rejected.stderr)
                self.assertIn("1 or 2", rejected.stderr)
                self.assertFalse(evidence.exists())
                for count in ("1", "2"):
                    result = run_measure(
                        "/no/such/build", str(evidence), "survey", count,
                        *mode, "--window", "900:100",
                    )
                    self.assertEqual(result.returncode, 2,
                                     result.stdout + result.stderr)
                    self.assertIn("window", result.stderr.lower())
                    self.assertNotIn("1 or 2", result.stderr)
                    self.assertFalse(evidence.exists())

    def test_host_records_checkout_physics_and_staged_service_metadata(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            bin_dir = tmp_path / "bin"
            bin_dir.mkdir()
            build = tmp_path / "build"
            build.mkdir()
            evidence = tmp_path / "evidence"
            staged = tmp_path / "staged-service"
            staged_content = b"staged service bytes for sha256\n"
            staged.write_bytes(staged_content)
            stubs = {
                "cmake": (
                    "#!/bin/sh\n"
                    "prefix=\n"
                    "while [ \"$#\" -gt 0 ]; do\n"
                    "  case \"$1\" in\n"
                    "    --prefix) prefix=$2; shift 2 ;;\n"
                    "    *) shift ;;\n"
                    "  esac\n"
                    "done\n"
                    "mkdir -p \"$prefix/bin\"\n"
                    "cp \"$FAKE_STAGED_SERVICE\" "
                    "\"$prefix/bin/galactic-chaos-worldservice\"\n"
                ),
                "dbus-run-session": "#!/bin/sh\nexit 0\n",
                "kwin_wayland": "#!/bin/sh\necho 'kwin 6.8.4'\n",
                "plasmashell": "#!/bin/sh\necho 'plasmashell 6.8.4'\n",
                "lscpu": "#!/bin/sh\necho 'Model name: Fake CPU'\n",
            }
            for name, script in stubs.items():
                path = bin_dir / name
                path.write_text(script, encoding="utf-8")
                path.chmod(0o755)
            env = dict(os.environ)
            env["PATH"] = f"{bin_dir}:{env['PATH']}"
            env["FAKE_STAGED_SERVICE"] = str(staged)
            result = subprocess.run(
                ["bash", str(MEASURE), str(build), str(evidence), "survey", "1"],
                capture_output=True, text=True, timeout=20, env=env,
            )
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            host = (evidence / "host.txt").read_text(encoding="utf-8")
            checkout = subprocess.check_output(
                ["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True,
            ).strip()
            world_h = (ROOT / "src" / "core" / "world.h").read_text(encoding="utf-8")
            physics = re.search(r"kPhysicsVersion\s*=\s*(\d+)\s*;", world_h)
            self.assertIsNotNone(physics)
            staged_sha = hashlib.sha256(staged_content).hexdigest()
            self.assertIn(f"Checkout source git SHA: {checkout}", host)
            self.assertIn(
                "Checkout physics version (src/core/world.h kPhysicsVersion): "
                f"{physics.group(1)}",
                host,
            )
            self.assertIn(f"Staged service SHA-256: {staged_sha}", host)


class DenseSummaryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def test_four_views_are_separate_from_publication_and_record_environment(self) -> None:
        write_timing_run(self.root, outputs=4)
        result = summarize(self.root, "--seed", "8", "--window", "100:500")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        out = result.stdout
        self.assertIn("survey, 4 x 1920x1080", out)
        for expected in (
            "Seed: 8",
            "Density: 1200",
            "Speed: 1.00x",
            "Compositor: kwin 6.8.4; plasmashell 6.8.4",
            "GPU/renderer: OpenGL VENDOR: NVIDIA Corporation "
            "RENDERER: NVIDIA GeForce RTX 3070/PCIe/SSE2 "
            "VERSION: OpenGL ES 3.2 NVIDIA 620.85.02",
        ):
            self.assertIn(expected, out)
        self.assertIn(
            "RenderFrameFd: 4 updates, 1.00/s, "
            "interval ms p50/p95/p99/max 1000/1000/1000/1000",
            out,
        )
        self.assertIn(
            "Virtual-0: 4 updates, 1.00/s, "
            "interval ms p50/p95/p99/max 1300/1500/1500/1500",
            out,
        )
        self.assertIn("Virtual-0 quality: [0, 1]", out)
        self.assertIn(
            "Virtual-1: 3 updates, 0.75/s, "
            "interval ms p50/p95/p99/max 1000/1000/1000/1000",
            out,
        )
        self.assertIn("Virtual-1 quality: [2]", out)
        self.assertIn(
            "Virtual-2: 4 updates, 1.00/s, "
            "interval ms p50/p95/p99/max 1000/1000/1000/1000",
            out,
        )
        self.assertIn("Virtual-2 quality: [1]", out)
        self.assertIn(
            "Virtual-3: 2 updates, 0.50/s, "
            "interval ms p50/p95/p99/max 2000/2000/2000/2000",
            out,
        )
        self.assertIn("Virtual-3 quality: [0]", out)

    def test_resummarize_arbitrary_window_without_captures_or_replanning(self) -> None:
        write_timing_run(
            self.root, outputs=4,
            ticks=(100, 200, 300, 400, 500, 600, 700, 800),
        )
        first = summarize(self.root, "--window", "300:600")
        second = summarize(self.root, "--window", "500-800")
        self.assertEqual(first.returncode, 0, first.stdout + first.stderr)
        self.assertEqual(second.returncode, 0, second.stdout + second.stderr)
        self.assertIn(
            "Fixed window: requested ticks [300, 600), observed ticks [300, 600)",
            first.stdout,
        )
        self.assertIn(
            "Fixed window: requested ticks [500, 800), observed ticks [500, 800)",
            second.stdout,
        )
        self.assertFalse((self.root / "timing" / "capture-plan.tsv").exists())

    def test_summary_shows_requested_and_observed_window_bounds(self) -> None:
        write_timing_run(self.root, outputs=1)
        result = summarize(self.root, "--window", "150:450", outputs=1)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(
            "Fixed window: requested ticks [150, 450), observed ticks [200, 500)",
            result.stdout,
        )

    def test_truncated_publication_start_and_end_are_rejected(self) -> None:
        write_timing_run(
            self.root, outputs=4,
            ticks=(800, 900, 1000, 1100, 1200, 1300),
        )
        truncated_start = summarize(self.root, "--window", "240:1200")
        self.assertNotEqual(truncated_start.returncode, 0)
        message = truncated_start.stdout + truncated_start.stderr
        self.assertIn("requested", message.lower())
        self.assertIn("observed", message.lower())
        self.assertIn("240", message)
        self.assertIn("800", message)

        write_timing_run(
            self.root, outputs=4,
            ticks=(100, 200, 300, 400, 500),
        )
        truncated_end = summarize(self.root, "--window", "100:900")
        self.assertNotEqual(truncated_end.returncode, 0)
        message = truncated_end.stdout + truncated_end.stderr
        self.assertIn("requested", message.lower())
        self.assertIn("observed", message.lower())
        self.assertIn("900", message)
        self.assertIn("500", message)

    def test_missing_view_geometry_is_rejected(self) -> None:
        write_timing_run(self.root, outputs=4)
        log = self.root / "timing" / "plasmashell.log"
        text = log.read_text(encoding="utf-8").replace(
            "qml: TOPOLOGY root screen='Virtual-2' view=Virtual-2 "
            "rect=3840,0 1920x1080 dpr=1 matched\n",
            "",
        )
        log.write_text(text, encoding="utf-8")
        result = summarize(self.root, "--window", "100:500")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Virtual-2", result.stdout + result.stderr)
        self.assertIn("geometry", result.stdout + result.stderr)

    def test_missing_view_paints_are_rejected(self) -> None:
        write_timing_run(self.root, outputs=4)
        log = self.root / "timing" / "plasmashell.log"
        lines = [
            line for line in log.read_text(encoding="utf-8").splitlines(True)
            if " Virtual-3 " not in line
            or not line.startswith("galacticchaos.pacing.paint:")
        ]
        log.write_text("".join(lines), encoding="utf-8")
        result = summarize(self.root, "--window", "100:500")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Virtual-3", result.stdout + result.stderr)

    def test_survey_plan_chooses_actual_timed_publication_nearest_midpoint(self) -> None:
        write_timing_run(
            self.root, outputs=4, ticks=(100, 220, 340, 420, 500),
        )
        result = summarize(
            self.root, "--seed", "8", "--window", "100:500", "--write-plan",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        plan = (self.root / "timing" / "capture-plan.tsv").read_text(
            encoding="utf-8",
        )
        self.assertEqual(plan, "survey\t340\n")

    def test_survey_plan_prefers_tick_painted_by_every_view(self) -> None:
        write_timing_run(self.root, outputs=4)
        log = self.root / "timing" / "plasmashell.log"
        lines = [
            line for line in log.read_text(encoding="utf-8").splitlines(True)
            if not (line.startswith("galacticchaos.pacing.paint:")
                    and " Virtual-3 300 " in line)
        ]
        lines.append(
            "galacticchaos.pacing.paint: 13400 Virtual-3 400 0\n",
        )
        log.write_text("".join(lines), encoding="utf-8")
        result = summarize(
            self.root, "--seed", "8", "--window", "100:500", "--write-plan",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        plan = (self.root / "timing" / "capture-plan.tsv").read_text(
            encoding="utf-8",
        )
        self.assertEqual(plan, "survey\t100\n")

    def test_held_capture_validates_exact_stars_for_planned_tick(self) -> None:
        write_timing_run(self.root, outputs=4)
        service = self.root / "timing" / "service.log"
        star_by_tick = {100: 41472, 200: 41470, 300: 41468, 400: 41470, 500: 41472}
        updated = []
        for line in service.read_text(encoding="utf-8").splitlines(True):
            if line.startswith("galacticchaos.pacing.publish:"):
                fields = line.split()
                fields[4] = str(star_by_tick[int(fields[2])])
                line = " ".join(fields) + "\n"
            updated.append(line)
        service.write_text("".join(updated), encoding="utf-8")
        planned = summarize(
            self.root, "--seed", "8", "--window", "100:500", "--write-plan",
        )
        self.assertEqual(planned.returncode, 0, planned.stdout + planned.stderr)
        self.assertEqual(
            (self.root / "timing" / "capture-plan.tsv").read_text(encoding="utf-8"),
            "survey\t300\n",
        )

        write_held_captures(
            self.root, tick=300, stars=41470, qualities=(0, 2, 1, 0),
        )
        mismatch = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertNotEqual(mismatch.returncode, 0)
        message = mismatch.stdout + mismatch.stderr
        self.assertIn("300", message)
        self.assertIn("41470", message)
        self.assertIn("41468", message)

        (self.root / "captures" / "service.log").write_text(
            STARTUP.format(seed=8)
            + "galacticchaos.pacing.publish: 20000 300 2499000 41468 5 0\n",
            encoding="utf-8",
        )
        exact = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertEqual(exact.returncode, 0, exact.stdout + exact.stderr)

    def test_held_capture_requires_every_view_at_planned_tick_and_quality(self) -> None:
        write_timing_run(self.root, outputs=4)
        planned = summarize(
            self.root, "--seed", "8", "--window", "100:500", "--write-plan",
        )
        self.assertEqual(planned.returncode, 0, planned.stdout + planned.stderr)
        self.assertEqual(
            (self.root / "timing" / "capture-plan.tsv").read_text(encoding="utf-8"),
            "survey\t300\n",
        )

        write_held_captures(
            self.root, tick=300, qualities=(0, 2, 1, 0),
            paint_ticks=(300, 300, 301, 300),
        )
        unheld = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertNotEqual(unheld.returncode, 0)
        self.assertIn("300", unheld.stdout + unheld.stderr)

        write_held_captures(
            self.root, tick=300, qualities=(1, 2, 1, 0),
        )
        bad_quality = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertNotEqual(bad_quality.returncode, 0)
        self.assertIn("quality", bad_quality.stdout + bad_quality.stderr)

    def test_held_plan_marker_requires_complete_valid_plan(self) -> None:
        write_timing_run(self.root, outputs=4)
        planned = summarize(
            self.root, "--seed", "8", "--window", "100:500", "--write-plan",
        )
        self.assertEqual(planned.returncode, 0, planned.stdout + planned.stderr)
        write_held_captures(
            self.root, tick=300, qualities=(0, 2, 1, 0),
        )
        plan = self.root / "timing" / "capture-plan.tsv"
        plan.unlink()
        missing = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertNotEqual(missing.returncode, 0)
        self.assertIn("capture-plan.tsv", missing.stdout + missing.stderr)

        plan.write_text("survey\tnot-a-tick\n", encoding="utf-8")
        malformed = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertNotEqual(malformed.returncode, 0)
        self.assertIn("plan", malformed.stdout + malformed.stderr)

        plan.write_text("", encoding="utf-8")
        incomplete = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertNotEqual(incomplete.returncode, 0)
        self.assertIn("survey", incomplete.stdout + incomplete.stderr)

    def test_archived_capture_summary_without_held_tick_is_preserved(self) -> None:
        write_timing_run(self.root, outputs=4)
        (self.root / "timing" / "capture-plan.tsv").write_text(
            "survey\t250\n", encoding="utf-8",
        )
        write_captures(self.root, outputs=4)
        result = summarize(
            self.root, "--seed", "8", "--window", "100:500", run="captures",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("survey-Virtual-0.png", result.stdout)

    def test_captures_are_summarized_separately_from_timing(self) -> None:
        write_timing_run(self.root, outputs=4)
        timing_result = summarize(self.root, "--window", "100:500")
        self.assertEqual(timing_result.returncode, 0,
                         timing_result.stdout + timing_result.stderr)

        write_captures(self.root, outputs=4)
        result = summarize(self.root, "--window", "100:500", run="captures")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for view in range(4):
            self.assertIn(f"survey-Virtual-{view}.png", result.stdout)

    def test_capture_summary_requires_nonempty_pngs_with_archive_opt_out(self) -> None:
        write_timing_run(self.root, outputs=4)
        captures = write_captures(self.root, outputs=4, images=False)
        missing = summarize(self.root, "--window", "100:500", run="captures")
        self.assertNotEqual(missing.returncode, 0)
        message = missing.stdout + missing.stderr
        self.assertIn("survey-Virtual-0.png", message)
        self.assertIn("missing", message.lower())

        empty_image = captures / "survey-Virtual-0.png"
        empty_image.write_bytes(b"")
        empty = summarize(self.root, "--window", "100:500", run="captures")
        self.assertNotEqual(empty.returncode, 0)
        message = empty.stdout + empty.stderr
        self.assertIn("survey-Virtual-0.png", message)
        self.assertIn("empty", message.lower())

        archived = summarize(
            self.root, "--window", "100:500", "--allow-missing-images",
            run="captures",
        )
        self.assertEqual(archived.returncode, 0,
                         archived.stdout + archived.stderr)
        self.assertIn("survey-Virtual-0.png", archived.stdout)

    def test_summary_shows_checkout_physics_and_staged_metadata(self) -> None:
        write_timing_run(self.root, outputs=4)
        host = self.root / "host.txt"
        host.write_text(
            "Linux test\n"
            "Checkout source git SHA: 0123456789abcdef\n"
            "Checkout physics version (src/core/world.h kPhysicsVersion): 8\n"
            "Staged service SHA-256: " + "a" * 64 + "\n"
            "kwin 6.8.4\n"
            "plasmashell 6.8.4\n",
            encoding="utf-8",
        )
        result = summarize(self.root, "--window", "100:500")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Checkout source git SHA: 0123456789abcdef", result.stdout)
        self.assertIn(
            "Checkout physics version (src/core/world.h kPhysicsVersion): 8",
            result.stdout,
        )
        self.assertIn("Staged service SHA-256: " + "a" * 64, result.stdout)

    def test_bad_output_count_and_missing_window_arguments(self) -> None:
        write_timing_run(self.root, outputs=4)
        bad = summarize(self.root, "--window", "100:500", outputs=3)
        self.assertEqual(bad.returncode, 2, bad.stdout + bad.stderr)
        malformed = summarize(self.root, "--window", "500:100")
        self.assertEqual(malformed.returncode, 2, malformed.stdout + malformed.stderr)

    def test_missing_service_renderer_metadata_are_recorded_as_unknown(self) -> None:
        write_timing_run(self.root, outputs=4)
        shell = self.root / "timing" / "plasmashell.log"
        shell.write_text(
            shell.read_text(encoding="utf-8").replace(RENDERER, ""),
            encoding="utf-8",
        )
        result = summarize(self.root, "--window", "100:500")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("GPU/renderer: unknown", result.stdout)


if __name__ == "__main__":
    unittest.main()
