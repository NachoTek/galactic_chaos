"""Focused dense pacing window and publication-cadence controls.

These tests stay at the public analyzer CLI boundary. Synthetic runs use the
shared CLOCK_MONOTONIC timeline and fixed two 12 s dense windows per speed.
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ANALYZER = ROOT / "runtime" / "analyze-plasma-pace.py"
MEASURE = ROOT / "runtime" / "measure-plasma-pace.sh"

TICKS_PER_SIM_S = 120.0
SWITCH_TIME = 28.0
END_TIME = 58.0
PACE_4 = 0.344
PACE_20 = 0.341
WINDOWS = (
    ("4x-w1", 4.0, 1.0, 13.0),
    ("4x-w2", 4.0, 13.5, 25.5),
    ("20x-w1", 20.0, 31.0, 43.0),
    ("20x-w2", 20.0, 43.5, 55.5),
)


def _speed(t: float) -> float:
    return 4.0 if t <= SWITCH_TIME else 20.0


def _sim_time(t: float, pace_4: float = PACE_4, pace_20: float = PACE_20) -> float:
    if t <= SWITCH_TIME:
        return pace_4 * t
    return pace_4 * SWITCH_TIME + pace_20 * (t - SWITCH_TIME)


def _tick_and_elapsed(t: float, pace_4: float = PACE_4, pace_20: float = PACE_20):
    tick = int(round(_sim_time(t, pace_4, pace_20) * TICKS_PER_SIM_S))
    elapsed_us = int(round(tick * 1_000_000.0 / TICKS_PER_SIM_S))
    return tick, elapsed_us


def _normal_commits(phase: float, cadence: float) -> list[float]:
    commits = []
    t = phase
    while t <= END_TIME + cadence:
        commits.append(round(t, 6))
        t += cadence
    return commits


def _normal_20x_commits(phase: float = 0.5, cadence: float = 2.06) -> list[float]:
    t = phase
    while t <= SWITCH_TIME + 0.1:
        t += cadence
    commits = []
    while t <= END_TIME + cadence:
        commits.append(round(t, 6))
        t += cadence
    return commits


def make_run(
    base: Path,
    name: str,
    commit_times: list[float],
    *,
    pub_ratio: float = 1.0,
    pace_4: float = PACE_4,
    pace_20: float = PACE_20,
    sim_cores: float = 0.98,
    process_cpu_cores: float = 1.6,
    workload: str = "dense",
    windows: tuple[tuple[str, float, float, float], ...] = WINDOWS,
    window_seconds: float = 12,
    speed_overrides: dict[float, float] | None = None,
) -> Path:
    run = base / name
    run.mkdir(parents=True, exist_ok=True)
    meta = {
        "case": name,
        "workload": workload,
        "outputs": 1,
        "density": 1200 if workload == "dense" else 0,
        "seed": 24301,
        "window_seconds": window_seconds,
        "windows": 2,
        "warmup": 2,
        "settle": 0,
        "monotonic_clock": "CLOCK_MONOTONIC",
        "commit": "0" * 40,
        "branch": "synthetic",
    }
    (run / "meta.json").write_text(json.dumps(meta) + "\n", encoding="utf-8")
    with (run / "windows.tsv").open("w", encoding="utf-8") as handle:
        handle.write(
            "label\tspeed\tstart_mono_ns\tend_mono_ns\tstart_wall_ms\tend_wall_ms\n"
        )
        for label, speed, start_s, end_s in windows:
            handle.write(
                f"{label}\t{speed:g}\t{int(start_s * 1e9)}\t{int(end_s * 1e9)}\t"
                f"{int(start_s * 1000)}\t{int(end_s * 1000)}\n"
            )
    (run / "settings-probe.log").write_text(
        "Totals: 2 passed, 0 failed, 0 skipped\n", encoding="utf-8"
    )

    commit_times = sorted(commit_times)
    commits = []
    for t in commit_times:
        world_tick, world_us = _tick_and_elapsed(t, pace_4, pace_20)
        pub_tick = min(int(round(world_tick * pub_ratio)), world_tick)
        pub_us = min(
            int(round(pub_tick * 1_000_000.0 / TICKS_PER_SIM_S)), world_us
        )
        row_speed = _speed(t)
        if speed_overrides and round(t, 6) in speed_overrides:
            row_speed = speed_overrides[round(t, 6)]
        commits.append(
            (
                t,
                int(round(t * 1e9)),
                pub_tick,
                pub_us,
                world_tick,
                world_us,
                row_speed,
            )
        )

    def published_at(t: float):
        latest = None
        for commit in commits:
            if commit[0] <= t:
                latest = commit
            else:
                break
        if latest is None:
            return 0, 0
        return latest[2], latest[3]

    trace = []
    prev_tick = 0
    prev_cpu = 0
    prev_discard = 0
    samples = int(round(END_TIME / 0.05)) + 1
    for index in range(samples):
        t = index * 0.05
        tick, elapsed_us = _tick_and_elapsed(t, pace_4, pace_20)
        tick = max(tick, prev_tick)
        cpu_total = int(round(sim_cores * t * 1e9))
        discard_total = int(round(0.4 * t * 1e6))
        call_steps = max(0, tick - prev_tick)
        call_cpu = max(0, cpu_total - prev_cpu)
        call_discard = max(0, discard_total - prev_discard)
        trace.append(
            f"galacticchaos.pacing.advance: {int(round(t * 1e9))} {cpu_total} "
            f"{tick} {discard_total} {tick} {elapsed_us} {_speed(t):g} "
            f"{call_cpu} {int(0.05e9)} {call_steps} {call_discard}"
        )
        prev_tick, prev_cpu, prev_discard = tick, cpu_total, discard_total

    world_steps = int(round(END_TIME / 0.1)) + 1
    for index in range(world_steps):
        t = index * 0.1
        tick, elapsed_us = _tick_and_elapsed(t, pace_4, pace_20)
        pub_tick, pub_us = published_at(t)
        trace.append(
            f"galacticchaos.pacing.world: {int(round(t * 1e9))} {tick} "
            f"{elapsed_us} {pub_tick} {pub_us} {_speed(t):g}"
        )
    for t, mono_ns, pub_tick, pub_us, world_tick, world_us, row_speed in commits:
        trace.append(
            f"galacticchaos.pacing.publication: {mono_ns} {pub_tick} {pub_us} "
            f"{world_tick} {world_us} {row_speed:g}"
        )
    (run / "service.log").write_text("\n".join(trace) + "\n", encoding="utf-8")

    monitor = [json.dumps({"kind": "clock", "mono_clock": "CLOCK_MONOTONIC"})]
    for index in range(int(round(END_TIME / 0.1)) + 1):
        t = index * 0.1
        monitor.append(
            json.dumps(
                {
                    "kind": "cpu",
                    "mono_ns": int(round(t * 1e9)),
                    "wall_ms": int(t * 1000),
                    "pid": 1234,
                    "cpu_usec": int(round(process_cpu_cores * t * 1e6)),
                },
                sort_keys=True,
            )
        )
    for index in range(int(round(END_TIME / 0.2)) + 1):
        t = index * 0.2
        world_tick, world_us = _tick_and_elapsed(t, pace_4, pace_20)
        pub_tick, pub_us = published_at(t)
        monitor.append(
            json.dumps(
                {
                    "kind": "props",
                    "mono_ns": int(round(t * 1e9)),
                    "wall_ms": int(t * 1000),
                    "speed": _speed(t),
                    "tick": pub_tick,
                    "elapsedUsec": pub_us,
                    "worldTick": world_tick,
                    "worldElapsedUsec": world_us,
                },
                sort_keys=True,
            )
        )
    (run / "monitor.jsonl").write_text("\n".join(monitor) + "\n", encoding="utf-8")
    return run


class AnalyzerCliTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory(prefix="gc-pace-analysis-")
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)

    def analyze(self, run: Path):
        json_out = run / "analysis.json"
        text_out = run / "analysis.txt"
        proc = subprocess.run(
            [
                sys.executable,
                str(ANALYZER),
                str(run),
                "--json-out",
                str(json_out),
                "--text-out",
                str(text_out),
            ],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        self.assertNotIn("Traceback", proc.stdout + proc.stderr)
        result = None
        if json_out.exists():
            result = json.loads(json_out.read_text(encoding="utf-8"))
        return proc, result, text_out.read_text(encoding="utf-8") if text_out.exists() else ""

    def test_phase_sweep_around_two_second_cadence_passes(self) -> None:
        # Production failed on 2 s windows with ~2.06 s commit spacing because
        # the aggregate ratio swung with phase. Fixed 12 s windows and bounded
        # commit gaps must pass at every phase around that cadence.
        for phase in (0.0, 0.3, 0.7, 1.0, 1.3, 1.7, 2.0):
            with self.subTest(phase=phase):
                commits = sorted(set([0.0] + _normal_commits(phase, 2.06)))
                run = make_run(self.base, f"phase-{phase}", commits)
                proc, result, report = self.analyze(run)
                self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
                self.assertTrue(result["passed"], result["criteria"])
                self.assertEqual(len(result["windows"]), len(WINDOWS))
                for window in result["windows"]:
                    self.assertGreaterEqual(window["publication_count"], 4)
                    self.assertIn("publication_timestamps_ns", window)
                    self.assertIn("publication_gaps_s", window)
                    self.assertIn("max_publication_gap_s", window)
                    self.assertIn("publication_start_endpoint_lag_s", window)
                    self.assertIn("publication_end_endpoint_lag_s", window)
                    self.assertLessEqual(window["max_publication_gap_s"], 5.0)
                for speed in ("4.0", "20.0"):
                    self.assertGreaterEqual(
                        result["summary_by_speed"][speed][
                            "published_actual_ratio_aggregate"
                        ],
                        0.75,
                    )
                lowered = report.lower()
                self.assertIn("timestamps", lowered)
                self.assertIn("gaps", lowered)
                self.assertIn("endpoint lag", lowered)

    def test_sustained_undertracking_is_rejected(self) -> None:
        run = make_run(
            self.base,
            "undertracking",
            _normal_commits(0.5, 2.0),
            pub_ratio=0.70,
        )
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertFalse(result["passed"])
        failed = [c["name"] for c in result["criteria"] if not c["ok"]]
        self.assertTrue(
            any("published progress tracks" in name for name in failed), failed
        )

    def test_stall_then_catch_up_inside_window_is_rejected(self) -> None:
        # A 7 s publication stall inside 4x-w1 followed by a catch-up burst
        # still reaches >=75% aggregate tracking but must fail the gap bound.
        normal = _normal_commits(0.5, 2.0)
        commits = (
            [t for t in normal if t <= 4.5]
            + [11.5, 11.7, 11.9, 12.1, 12.3]
            + [t for t in normal if t >= 12.5]
        )
        run = make_run(self.base, "stall-inside", commits)
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertFalse(result["passed"])
        criteria = {c["name"]: c for c in result["criteria"]}
        gap_names = [name for name in criteria if "gap" in name.lower()]
        self.assertTrue(gap_names, criteria)
        self.assertTrue(any(not criteria[name]["ok"] for name in gap_names), gap_names)
        ratio = result["summary_by_speed"]["4.0"][
            "published_actual_ratio_aggregate"
        ]
        self.assertGreaterEqual(ratio, 0.75)

    def test_gap_bound_covers_window_boundaries(self) -> None:
        # Boundary gaps: a stall from the previous commit into the window start,
        # and a stall from the last in-window commit past the window end.
        four_x_20 = _normal_20x_commits()
        cases = {
            "stall-across-start": (
                [0.0, 6.5, 6.7, 6.9, 7.1, 7.3, 7.5, 9.5, 11.5, 12.5,
                 14.5, 16.5, 18.5, 20.5, 22.5, 24.5, 26.5]
                + four_x_20
            ),
            "stall-across-end": (
                [0.5, 2.5, 4.5, 6.5, 8.5, 10.5, 11.5,
                 18.0, 20.0, 22.0, 24.0, 26.0]
                + four_x_20
            ),
        }
        for name, commits in cases.items():
            with self.subTest(case=name):
                run = make_run(self.base, name, sorted(commits))
                proc, result, _ = self.analyze(run)
                self.assertEqual(proc.returncode, 1, proc.stdout)
                self.assertFalse(result["passed"])
                criteria = {c["name"]: c for c in result["criteria"]}
                gap_names = [name for name in criteria if "gap" in name.lower()]
                bracket_names = [
                    name for name in criteria if "bracket" in name.lower()
                ]
                self.assertTrue(gap_names, criteria)
                self.assertTrue(
                    any(not criteria[name]["ok"] for name in gap_names), gap_names
                )
                self.assertTrue(bracket_names, criteria)
                self.assertTrue(all(criteria[name]["ok"] for name in bracket_names))

    def test_missing_publication_brackets_fail_dense_criterion(self) -> None:
        beyond_20x_commits = _normal_20x_commits()
        cases = {
            # No same-speed 4x commit before 4x-w1 starts at 1 s.
            "missing-before-bracket": (
                [1.5, 3.5, 5.5, 7.5, 9.5, 11.5, 12.5,
                 14.5, 16.5, 18.5, 20.5, 22.5, 24.5, 26.5]
                + beyond_20x_commits
            ),
            # No same-speed 20x commit after 20x-w2 ends at 55.5 s.
            "missing-after-bracket": [
                t for t in _normal_commits(0.5, 2.0) if t <= 54.5
            ],
        }
        for name, commits in cases.items():
            with self.subTest(case=name):
                run = make_run(self.base, name, sorted(commits))
                proc, result, _ = self.analyze(run)
                self.assertEqual(proc.returncode, 1, proc.stdout)
                self.assertFalse(result["passed"])
                criteria = {c["name"]: c for c in result["criteria"]}
                bracket_names = [
                    n for n in criteria if "bracket" in n.lower()
                ]
                gap_names = [n for n in criteria if "gap" in n.lower()]
                commit_names = [
                    n for n in criteria
                    if "commit" in n.lower() and "bracket" not in n.lower()
                ]
                self.assertTrue(bracket_names, criteria)
                self.assertTrue(
                    any(not criteria[n]["ok"] for n in bracket_names), bracket_names
                )
                self.assertTrue(gap_names, criteria)
                self.assertTrue(
                    all(criteria[n]["ok"] for n in gap_names), gap_names
                )
                self.assertTrue(commit_names, criteria)
                self.assertTrue(
                    all(criteria[n]["ok"] for n in commit_names), commit_names
                )
                windows = {w["label"]: w for w in result["windows"]}
                if name == "missing-before-bracket":
                    self.assertFalse(windows["4x-w1"]["publication_brackets_complete"])
                    self.assertFalse(
                        windows["4x-w1"]["publication_previous_bracket_present"]
                    )
                    self.assertTrue(
                        windows["4x-w1"]["publication_next_bracket_present"]
                    )
                    self.assertEqual(
                        windows["4x-w1"]["publication_gaps_s"],
                        [2.0, 2.0, 2.0, 2.0, 2.0, 1.0, 2.0],
                    )
                else:
                    self.assertFalse(windows["20x-w2"]["publication_brackets_complete"])
                    self.assertTrue(
                        windows["20x-w2"]["publication_previous_bracket_present"]
                    )
                    self.assertFalse(
                        windows["20x-w2"]["publication_next_bracket_present"]
                    )

    def test_dense_rejects_wrong_speed_in_window_publication_rows(self) -> None:
        commits = (
            [0.0, 2.5, 5.5, 9.5, 11.0, 14.2, 16.5, 18.5, 20.5, 22.5,
             24.5, 26.5]
            + _normal_20x_commits()
        )
        run = make_run(
            self.base,
            "wrong-speed-row",
            sorted(commits),
            speed_overrides={11.0: 20.0},
        )
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertFalse(result["passed"])
        criteria = {c["name"]: c for c in result["criteria"]}
        speed_names = [n for n in criteria if "speed" in n.lower()]
        self.assertTrue(speed_names, criteria)
        self.assertTrue(any(not criteria[n]["ok"] for n in speed_names))
        window = next(w for w in result["windows"] if w["label"] == "4x-w1")
        self.assertEqual(window["publication_mismatched_speed_count"], 1)
        self.assertEqual(
            window["publication_mismatched_speed_timestamps_ns"],
            [11_000_000_000],
        )

    def test_dense_rejects_duplicate_publication_timestamps(self) -> None:
        commits = (
            [0.0, 2.5, 2.5, 5.5, 5.5, 9.5, 9.5, 14.2, 16.5, 18.5,
             20.5, 22.5, 24.5, 26.5]
            + _normal_20x_commits()
        )
        run = make_run(self.base, "duplicate-timestamps", sorted(commits))
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertFalse(result["passed"])
        criteria = {c["name"]: c for c in result["criteria"]}
        unique_names = [n for n in criteria if "unique" in n.lower()]
        self.assertTrue(unique_names, criteria)
        self.assertTrue(any(not criteria[n]["ok"] for n in unique_names))
        window = next(w for w in result["windows"] if w["label"] == "4x-w1")
        self.assertFalse(window["publication_unique_timestamps"])
        self.assertEqual(window["publication_distinct_count"], 3)
        self.assertEqual(window["publication_count"], 6)

    def test_dense_rejects_stall_over_five_seconds_by_one_nanosecond(self) -> None:
        commits = (
            [0.0, 5.000000001, 7.0, 9.0, 11.0, 14.0, 16.0, 18.0,
             20.0, 22.0, 24.0, 26.0]
            + _normal_20x_commits()
        )
        run = make_run(self.base, "one-ns-over-gap", commits)
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertFalse(result["passed"])
        criteria = {c["name"]: c for c in result["criteria"]}
        gap_names = [n for n in criteria if "gap" in n.lower()]
        self.assertTrue(gap_names, criteria)
        self.assertTrue(any(not criteria[n]["ok"] for n in gap_names))
        window = next(w for w in result["windows"] if w["label"] == "4x-w1")
        self.assertEqual(window["max_publication_gap_ns"], 5_000_000_001)

    def test_dense_window_requires_several_commits(self) -> None:
        # 4x-w1 contains only three commits; ratios and gaps stay acceptable so
        # the commit-count requirement is the isolated rejection.
        commits = (
            [0.0, 2.5, 5.5, 9.5, 14.2, 16.5, 18.5, 20.5, 22.5, 24.5, 26.5]
            + _normal_20x_commits()
        )
        run = make_run(self.base, "too-few-commits", sorted(commits))
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertFalse(result["passed"])
        criteria = {c["name"]: c for c in result["criteria"]}
        commit_names = [name for name in criteria if "commit" in name.lower()]
        gap_names = [name for name in criteria if "gap" in name.lower()]
        self.assertTrue(commit_names, criteria)
        self.assertTrue(any(not criteria[name]["ok"] for name in commit_names))
        self.assertTrue(gap_names, criteria)
        self.assertTrue(all(criteria[name]["ok"] for name in gap_names), gap_names)


    def test_baseline_is_not_subject_to_dense_commit_and_gap_guards(self) -> None:
        # Baseline has its own 4x/20x speed-scaling checks; sparse baseline
        # publication commits still pass even though dense would reject them.
        run = make_run(
            self.base,
            "baseline-sparse",
            _normal_commits(0.5, 6.0),
            pace_4=4.0,
            pace_20=20.0,
            sim_cores=0.05,
            process_cpu_cores=0.1,
            workload="baseline",
        )
        proc, result, _ = self.analyze(run)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertTrue(result["passed"], result["criteria"])
        failed = [c["name"] for c in result["criteria"] if not c["ok"]]
        self.assertEqual(failed, [])
        self.assertFalse(
            any("several publication commits" in c["name"] for c in result["criteria"])
        )

    def test_short_dense_diagnostic_traces_remain_analysable(self) -> None:
        windows = (
            ("4x-w1", 4.0, 1.0, 3.0),
            ("4x-w2", 4.0, 3.5, 5.5),
            ("20x-w1", 20.0, 31.0, 33.0),
            ("20x-w2", 20.0, 33.5, 35.5),
        )
        run = make_run(
            self.base,
            "short-diagnostic",
            _normal_commits(0.0, 2.06),
            windows=windows,
            window_seconds=2,
        )
        proc, result, report = self.analyze(run)
        self.assertEqual(proc.returncode, 1, proc.stdout)
        self.assertNotIn("error", result)
        self.assertFalse(result["passed"])
        self.assertEqual(len(result["windows"]), 4)
        self.assertIn("publication timing", report)

class MatrixHarnessTests(unittest.TestCase):
    def test_matrix_preserves_explicit_diagnostic_window_options(self) -> None:
        help_proc = subprocess.run(
            ["bash", str(MEASURE), "--help"],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        self.assertEqual(help_proc.returncode, 0, help_proc.stderr)
        self.assertIn("--window-seconds", help_proc.stdout)
        self.assertIn("--windows", help_proc.stdout)
        self.assertIn("12", help_proc.stdout)

        proc = subprocess.run(
            [
                "bash",
                str(MEASURE),
                "--no-build",
                "--cases",
                "not-a-case",
                "--window-seconds",
                "2",
                "--windows",
                "3",
            ],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        self.assertEqual(proc.returncode, 2, proc.stdout + proc.stderr)
        self.assertIn("unrecognised case", proc.stderr)

    def test_matrix_still_rejects_fewer_than_two_windows(self) -> None:
        proc = subprocess.run(
            [
                "bash",
                str(MEASURE),
                "--no-build",
                "--window-seconds",
                "12",
                "--windows",
                "1",
            ],
            capture_output=True,
            text=True,
            timeout=20,
            check=False,
        )
        self.assertEqual(proc.returncode, 2, proc.stdout + proc.stderr)
        self.assertIn("at least two windows", proc.stderr)


if __name__ == "__main__":
    unittest.main()
