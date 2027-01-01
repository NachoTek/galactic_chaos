#!/usr/bin/env python3
"""Shared analysis and classification for Galactic Chaos Plasma pace runs.

Both the staged matrix (runtime/measure-plasma-pace.sh) and the nested Plasma
lane (runtime/nested-plasma-check.sh) feed this same analyzer, so their
criteria cannot drift apart. Every metric is derived on the shared Linux
CLOCK_MONOTONIC timeline at the exact window endpoints:

- live World and published progress from galacticchaos.pacing.world,
- cumulative simulation steps, thread CPU and discarded backlog from
  galacticchaos.pacing.advance (inside SimulationHost::advanceTo),
- process CPU from the monitor's /proc sampler (reported, never used alone to
  claim simulation capacity),
- publication commits from galacticchaos.pacing.publication.

All windows must be finite, ordered, equal-duration, non-overlapping and
bracketed by the traces; missing proof is an error, not a pass.

Dense measurement uses two fixed 12 s windows per speed.  On a capacity-limited
runner dense publication commits arrive about every 2 s (measured 4x spacing
1.59-2.39 s), so a 2 s window could contain one commit and its >=75% tracking
ratio depended on phase.  A normal window now needs several commits, and every
intercommit gap (including commits bracketing the window boundaries) must stay
within DENSE_COMMIT_GAP_BOUND_S.  5.0 s is ~2.1x the worst measured
capacity-limited spacing: keep this bound under validation on the
capacity-limited runner while the stall-then-catch-up control stays rejected.
"""
from __future__ import annotations

import bisect
import json
import math
import re
import statistics
import time
from pathlib import Path

ADVANCE_PREFIX = "galacticchaos.pacing.advance: "
WORLD_PREFIX = "galacticchaos.pacing.world: "
PUBLICATION_PREFIX = "galacticchaos.pacing.publication: "
SETTINGS_TOTALS_RE = re.compile(r"^Totals: .*0 failed", re.MULTILINE)

# Fixed dense measurement defaults and publication-cadence evidence bounds.
DENSE_WINDOW_SECONDS = 12.0
DENSE_WINDOWS_PER_SPEED = 2
MIN_DENSE_WINDOW_COMMITS = 4
DENSE_COMMIT_GAP_BOUND_S = 5.0
PUBLICATION_SPEED_TOLERANCE = 0.05


class AnalysisError(ValueError):
    """Raised when evidence is missing, malformed or not finite."""


def _finite(value: float, label: str) -> float:
    if not math.isfinite(value):
        raise AnalysisError(f"{label} is not finite: {value!r}")
    return value


def _parse_int(text: str, label: str) -> int:
    try:
        return int(text)
    except ValueError as exc:
        raise AnalysisError(f"{label} is not an integer: {text!r}") from exc


def _load_traces(path: Path):
    world, pubs, advances = [], [], []
    if not path.exists():
        return world, pubs, advances
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw.strip()
        if line.startswith(WORLD_PREFIX):
            parts = line[len(WORLD_PREFIX):].split()
            if len(parts) != 6:
                continue
            try:
                row = (
                    _parse_int(parts[0], "world mono_ns"),
                    _parse_int(parts[1], "world tick"),
                    _parse_int(parts[2], "world elapsedUsec"),
                    _parse_int(parts[3], "published tick"),
                    _parse_int(parts[4], "published elapsedUsec"),
                    _finite(float(parts[5]), "world speed"),
                )
            except (ValueError, AnalysisError):
                continue
            world.append(row)
        elif line.startswith(PUBLICATION_PREFIX):
            parts = line[len(PUBLICATION_PREFIX):].split()
            if len(parts) != 6:
                continue
            try:
                row = (
                    _parse_int(parts[0], "publication mono_ns"),
                    _parse_int(parts[1], "publication tick"),
                    _parse_int(parts[2], "publication elapsedUsec"),
                    _parse_int(parts[3], "publication worldTick"),
                    _parse_int(parts[4], "publication worldElapsedUsec"),
                    _finite(float(parts[5]), "publication speed"),
                )
            except (ValueError, AnalysisError):
                continue
            pubs.append(row)
        elif line.startswith(ADVANCE_PREFIX):
            parts = line[len(ADVANCE_PREFIX):].split()
            if len(parts) != 11:
                continue
            try:
                row = (
                    _parse_int(parts[0], "advance mono_ns"),
                    _parse_int(parts[1], "advance cpu_total_ns"),
                    _parse_int(parts[2], "advance steps_total"),
                    _parse_int(parts[3], "advance discarded_total_us"),
                    _parse_int(parts[4], "advance world_tick"),
                    _parse_int(parts[5], "advance world_elapsed_us"),
                    _finite(float(parts[6]), "advance speed"),
                    _parse_int(parts[7], "advance call_cpu_ns"),
                    _parse_int(parts[8], "advance call_wall_ns"),
                    _parse_int(parts[9], "advance call_steps"),
                    _parse_int(parts[10], "advance call_discarded_us"),
                )
            except (ValueError, AnalysisError):
                continue
            advances.append(row)
    world.sort(key=lambda r: r[0])
    pubs.sort(key=lambda r: r[0])
    advances.sort(key=lambda r: r[0])
    return world, pubs, advances


def _require_non_decreasing(times, values, label):
    for index in range(1, len(times)):
        if times[index] <= times[index - 1]:
            raise AnalysisError(f"{label}: timestamps are not strictly increasing")
        if values[index] < values[index - 1]:
            raise AnalysisError(f"{label}: cumulative value decreased")


class CumulativeSeries:
    def __init__(self, times, columns, label):
        self.times = list(times)
        self.columns = {name: list(values) for name, values in columns.items()}
        self.label = label
        if not self.times:
            raise AnalysisError(f"{label}: no samples")
        for name, values in self.columns.items():
            if len(values) != len(self.times):
                raise AnalysisError(f"{label}: ragged column {name}")
            _require_non_decreasing(self.times, values, f"{label}.{name}")

    def value(self, name: str, at_ns: int) -> float:
        times = self.times
        if at_ns < times[0] or at_ns > times[-1]:
            raise AnalysisError(
                f"{self.label}.{name}: window endpoint {at_ns} not bracketed by "
                f"trace [{times[0]}, {times[-1]}]"
            )
        values = self.columns[name]
        index = bisect.bisect_left(times, at_ns)
        if index < len(times) and times[index] == at_ns:
            return float(values[index])
        if index == 0 or index >= len(times):
            raise AnalysisError(f"{self.label}.{name}: endpoint outside trace")
        t0, t1 = times[index - 1], times[index]
        if t1 <= t0:
            raise AnalysisError(f"{self.label}.{name}: non-increasing timestamps")
        v0, v1 = values[index - 1], values[index]
        fraction = (at_ns - t0) / (t1 - t0)
        return _finite(v0 + (v1 - v0) * fraction, f"{self.label}.{name}({at_ns})")


def load_monitor(path: Path):
    cpu_rows, prop_rows = [], []
    clock = None
    if not path.exists():
        return cpu_rows, prop_rows, clock
    for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not raw.strip():
            continue
        item = json.loads(raw)
        kind = item.get("kind")
        if kind == "clock":
            clock = item.get("mono_clock")
        elif kind == "cpu":
            if item.get("cpu_usec") is not None and item.get("mono_ns") is not None:
                cpu_rows.append(
                    {
                        "mono_ns": _parse_int(str(item["mono_ns"]), "monitor mono_ns"),
                        "cpu_usec": _parse_int(str(item["cpu_usec"]), "monitor cpu_usec"),
                    }
                )
        elif kind == "props":
            if "error" not in item and item.get("worldTick") is not None:
                for key in ("tick", "elapsedUsec", "worldTick", "worldElapsedUsec"):
                    if key not in item:
                        break
                else:
                    prop_rows.append(
                        {
                            "mono_ns": _parse_int(str(item["mono_ns"]), "props mono_ns"),
                            "speed": _finite(float(item.get("speed", 0.0)), "props speed"),
                            "tick": _parse_int(str(item["tick"]), "props tick"),
                            "elapsedUsec": _parse_int(str(item["elapsedUsec"]), "props elapsedUsec"),
                            "worldTick": _parse_int(str(item["worldTick"]), "props worldTick"),
                            "worldElapsedUsec": _parse_int(
                                str(item["worldElapsedUsec"]), "props worldElapsedUsec"
                            ),
                        }
                    )
    cpu_rows.sort(key=lambda row: row["mono_ns"])
    prop_rows.sort(key=lambda row: row["mono_ns"])
    return cpu_rows, prop_rows, clock


def load_windows(path: Path, expected_count: int):
    if not path.exists():
        raise AnalysisError(f"missing windows file: {path}")
    with path.open(encoding="utf-8") as handle:
        header = handle.readline().rstrip("\n").split("\t")
        required = {
            "label",
            "speed",
            "start_mono_ns",
            "end_mono_ns",
            "start_wall_ms",
            "end_wall_ms",
        }
        if not required.issubset(set(header)):
            raise AnalysisError(f"windows header missing columns: {sorted(required - set(header))}")
        windows = []
        seen_labels = set()
        for line_number, raw in enumerate(handle, start=2):
            if not raw.strip():
                continue
            fields = raw.rstrip("\n").split("\t")
            if len(fields) != len(header):
                raise AnalysisError(f"windows line {line_number}: wrong column count")
            row = dict(zip(header, fields))
            label = row["label"]
            if not label or label in seen_labels:
                raise AnalysisError(f"windows line {line_number}: missing or duplicate label {label!r}")
            seen_labels.add(label)
            speed = _finite(float(row["speed"]), f"{label} requested speed")
            if speed <= 0:
                raise AnalysisError(f"{label}: requested speed must be positive")
            start_ns = _parse_int(row["start_mono_ns"], f"{label} start_mono_ns")
            end_ns = _parse_int(row["end_mono_ns"], f"{label} end_mono_ns")
            start_wall = _parse_int(row["start_wall_ms"], f"{label} start_wall_ms")
            end_wall = _parse_int(row["end_wall_ms"], f"{label} end_wall_ms")
            if start_ns < 0 or end_ns <= start_ns:
                raise AnalysisError(f"{label}: invalid monotonic window [{start_ns}, {end_ns}]")
            if start_wall < 0 or end_wall < start_wall:
                raise AnalysisError(f"{label}: invalid wall window [{start_wall}, {end_wall}]")
            duration_s = (end_ns - start_ns) / 1e9
            if not math.isfinite(duration_s) or duration_s < 0.25 or duration_s > 300.0:
                raise AnalysisError(f"{label}: window duration {duration_s}s is not valid")
            windows.append(
                {
                    "label": label,
                    "speed": speed,
                    "start_mono_ns": start_ns,
                    "end_mono_ns": end_ns,
                    "start_wall_ms": start_wall,
                    "end_wall_ms": end_wall,
                    "duration_s": duration_s,
                }
            )
    if not windows:
        raise AnalysisError("no measurement windows")
    windows.sort(key=lambda row: row["start_mono_ns"])
    durations = [row["duration_s"] for row in windows]
    if len(windows) > 1:
        spread = max(durations) - min(durations)
        if spread > max(0.5, 0.25 * statistics.median(durations)):
            raise AnalysisError(
                f"measurement windows are not equal duration: {min(durations):.3f}-{max(durations):.3f}s"
            )
    for previous, current in zip(windows, windows[1:]):
        if current["start_mono_ns"] < previous["end_mono_ns"]:
            raise AnalysisError(f"windows overlap: {previous['label']} and {current['label']}")
    expected_speeds = [4.0] * expected_count + [20.0] * expected_count
    if [row["speed"] for row in windows] != expected_speeds:
        raise AnalysisError(f"expected {expected_count} windows at 4x followed by {expected_count} at 20x")
    return windows


def wait_for_bracket(run_dir: Path, seconds: float):
    """Wait for live traces to cover the recorded windows before analysis."""
    meta = json.loads((run_dir / "meta.json").read_text())
    windows = load_windows(run_dir / "windows.tsv", meta["windows"])
    start = min(window["start_mono_ns"] for window in windows)
    end = max(window["end_mono_ns"] for window in windows)
    deadline = time.monotonic() + seconds
    while True:
        world, _, advances = _load_traces(run_dir / "service.log")
        cpu, props, _ = load_monitor(run_dir / "monitor.jsonl")
        streams = {
            "World": [row[0] for row in world],
            "advance": [row[0] for row in advances],
            "CPU": [row["mono_ns"] for row in cpu],
            "properties": [row["mono_ns"] for row in props],
        }
        missing = [name for name, times in streams.items()
                   if not times or times[0] > start or times[-1] < end]
        if not missing:
            return
        if time.monotonic() >= deadline:
            raise AnalysisError("traces did not bracket the windows: " + ", ".join(missing))
        time.sleep(0.1)


def _analyze_window(window, world_series, advance_series, pubs, cpu_series, props):
    label = window["label"]
    start = window["start_mono_ns"]
    end = window["end_mono_ns"]
    wall_ns = end - start
    wall_s = wall_ns / 1e9

    world_rows = [row for row in world_series["rows"] if start <= row[0] <= end]
    if len(world_rows) < 2:
        raise AnalysisError(f"{label}: fewer than two World trace samples in window")
    speeds = [row[5] for row in world_rows]
    if any(not math.isfinite(speed) or speed <= 0 for speed in speeds):
        raise AnalysisError(f"{label}: invalid speed in World trace")

    world_elapsed_start = world_series["series"].value("worldElapsedUsec", start)
    world_elapsed_end = world_series["series"].value("worldElapsedUsec", end)
    published_elapsed_start = world_series["series"].value("publishedElapsedUsec", start)
    published_elapsed_end = world_series["series"].value("publishedElapsedUsec", end)
    world_tick_start = world_series["series"].value("worldTick", start)
    world_tick_end = world_series["series"].value("worldTick", end)
    published_tick_start = world_series["series"].value("publishedTick", start)
    published_tick_end = world_series["series"].value("publishedTick", end)

    actual_elapsed_s = (world_elapsed_end - world_elapsed_start) / 1e6
    published_elapsed_s = (published_elapsed_end - published_elapsed_start) / 1e6
    if actual_elapsed_s < -1e-6 or published_elapsed_s < -1e-6:
        raise AnalysisError(f"{label}: negative progress delta")
    actual_elapsed_s = max(actual_elapsed_s, 0.0)
    published_elapsed_s = max(published_elapsed_s, 0.0)
    actual_pace = actual_elapsed_s / wall_s
    published_pace = published_elapsed_s / wall_s
    actual_tick_hz = (world_tick_end - world_tick_start) / wall_s
    published_tick_hz = (published_tick_end - published_tick_start) / wall_s

    steps_start = advance_series.value("stepsTotal", start)
    steps_end = advance_series.value("stepsTotal", end)
    steps_delta = steps_end - steps_start
    if steps_delta < -1e-6:
        raise AnalysisError(f"{label}: negative step delta")
    steps_delta = max(steps_delta, 0.0)
    cpu_start = advance_series.value("cpuTotalNs", start)
    cpu_end = advance_series.value("cpuTotalNs", end)
    cpu_ns_delta = cpu_end - cpu_start
    if cpu_ns_delta < -1e-6:
        raise AnalysisError(f"{label}: negative thread CPU delta")
    cpu_ns_delta = max(cpu_ns_delta, 0.0)
    discard_start = advance_series.value("discardedTotalUs", start)
    discard_end = advance_series.value("discardedTotalUs", end)
    discarded_us_delta = discard_end - discard_start
    if discarded_us_delta < -1e-6:
        raise AnalysisError(f"{label}: negative discarded backlog delta")
    discarded_us_delta = max(discarded_us_delta, 0.0)

    step_pace = steps_delta / wall_s / 120.0
    sim_thread_cores = (cpu_ns_delta / 1e9) / wall_s
    cpu_us_per_step = (cpu_ns_delta / 1000.0) / steps_delta if steps_delta > 0 else None
    capacity_pace = (
        (1.0e6 / (cpu_us_per_step * 120.0)) if cpu_us_per_step and cpu_us_per_step > 0 else None
    )
    step_pace_agrees = (
        steps_delta > 0
        and cpu_ns_delta > 0
        and capacity_pace is not None
        and abs(step_pace - actual_pace)
        <= max(0.05, 0.03 * max(abs(step_pace), abs(actual_pace)))
    )

    same_speed_pubs = [
        row for row in pubs
        if abs(row[5] - window["speed"]) <= PUBLICATION_SPEED_TOLERANCE
    ]
    all_window_pub_rows = [row for row in pubs if start <= row[0] <= end]
    mismatched_speed_rows = [
        row for row in all_window_pub_rows
        if abs(row[5] - window["speed"]) > PUBLICATION_SPEED_TOLERANCE
    ]
    pub_rows = [
        row for row in all_window_pub_rows
        if abs(row[5] - window["speed"]) <= PUBLICATION_SPEED_TOLERANCE
    ]
    distinct_pub_timestamps = sorted({row[0] for row in pub_rows})
    unique_publication_timestamps = (
        len({row[0] for row in all_window_pub_rows}) == len(all_window_pub_rows)
    )
    pub_spacing = [(b[0] - a[0]) / 1e9 for a, b in zip(pub_rows, pub_rows[1:])]
    max_pub_lag_s = max(((row[4] - row[2]) / 1e6 for row in pub_rows), default=0.0)
    max_pub_lag_ticks = max((row[3] - row[1] for row in pub_rows), default=0)
    publication_commit_pace = None
    if len(pub_rows) >= 2:
        commit_wall = (pub_rows[-1][0] - pub_rows[0][0]) / 1e9
        if commit_wall > 0:
            publication_commit_pace = (pub_rows[-1][2] - pub_rows[0][2]) / 1e6 / commit_wall
    max_sample_lag_s = max(((row[2] - row[4]) / 1e6 for row in world_rows), default=0.0)
    publication_hz = len(pub_rows) / wall_s

    # Publication cadence evidence: keep the in-window commit timestamps, every
    # intercommit gap including the commits bracketing the window boundaries,
    # and wall/simulation endpoint lag.  Boundary commits carry the same
    # requested speed so a speed-setting transition is not mistaken for a stall.
    previous_pub = next(
        (row for row in reversed(same_speed_pubs) if row[0] < start), None
    )
    next_pub = next(
        (row for row in same_speed_pubs if row[0] > end), None
    )
    spanning_pubs = []
    if previous_pub is not None:
        spanning_pubs.append(previous_pub)
    spanning_pubs.extend(pub_rows)
    if next_pub is not None:
        spanning_pubs.append(next_pub)
    publication_gaps_ns = [
        int(later[0]) - int(earlier[0])
        for earlier, later in zip(spanning_pubs, spanning_pubs[1:])
    ]
    publication_gaps_s = [gap_ns / 1e9 for gap_ns in publication_gaps_ns]
    publication_brackets_complete = (
        previous_pub is not None and next_pub is not None
    )
    max_publication_gap_ns = (
        max(publication_gaps_ns) if publication_gaps_ns else None
    )
    max_publication_gap_s = (
        max_publication_gap_ns / 1e9 if max_publication_gap_ns is not None else None
    )
    at_or_before_start = [row for row in same_speed_pubs if row[0] <= start]
    at_or_before_end = [row for row in same_speed_pubs if row[0] <= end]
    start_endpoint_lag_s = (
        (start - at_or_before_start[-1][0]) / 1e9 if at_or_before_start else None
    )
    end_endpoint_lag_s = (
        (end - at_or_before_end[-1][0]) / 1e9 if at_or_before_end else None
    )
    publication_timestamps_ns = [int(row[0]) for row in pub_rows]
    publication_timestamps_s = [
        round((row[0] - start) / 1e9, 6) for row in pub_rows
    ]

    cpu_usec_start = cpu_series.value("cpuUsec", start)
    cpu_usec_end = cpu_series.value("cpuUsec", end)
    process_cpu_delta_us = cpu_usec_end - cpu_usec_start
    if process_cpu_delta_us < -1e-6:
        raise AnalysisError(f"{label}: negative process CPU delta")
    process_cpu_cores = max(process_cpu_delta_us, 0.0) / 1e6 / wall_s

    props_in = [p for p in props if start <= p["mono_ns"] <= end]
    props_actual_pace = None
    if len(props_in) >= 2:
        p_first, p_last = props_in[0], props_in[-1]
        p_wall = (p_last["mono_ns"] - p_first["mono_ns"]) / 1e9
        if p_wall > 0:
            props_actual_pace = (
                (p_last["worldElapsedUsec"] - p_first["worldElapsedUsec"]) / 1e6 / p_wall
            )

    values = {
        "actual_pace": actual_pace,
        "published_pace": published_pace,
        "step_pace": step_pace,
        "sim_thread_cores": sim_thread_cores,
        "process_cpu_cores": process_cpu_cores,
        "publication_hz": publication_hz,
        "max_publication_lag_sim_s": max_pub_lag_s,
        "max_sample_lag_sim_s": max_sample_lag_s,
    }
    for name, value in values.items():
        _finite(value, f"{label}.{name}")
    for name, value in (
        ("cpu_us_per_step", cpu_us_per_step),
        ("capacity_pace", capacity_pace),
        ("publication_commit_pace", publication_commit_pace),
        ("max_publication_gap_s", max_publication_gap_s),
        ("publication_start_endpoint_lag_s", start_endpoint_lag_s),
        ("publication_end_endpoint_lag_s", end_endpoint_lag_s),
    ):
        if value is not None:
            _finite(value, f"{label}.{name}")
    for gap in publication_gaps_s:
        _finite(gap, f"{label}.publication_gaps_s")

    return {
        "label": label,
        "requested_speed": window["speed"],
        "progress_source": "world-trace+advance-trace",
        "wall_s": round(wall_s, 6),
        "wall_ns": int(wall_ns),
        "window_start_mono_ns": int(start),
        "window_end_mono_ns": int(end),
        "sample_count": len(world_rows),
        "props_sample_count": len(props_in),
        "world_tick_start": round(world_tick_start, 3),
        "world_tick_end": round(world_tick_end, 3),
        "world_elapsed_start_s": round(world_elapsed_start / 1e6, 6),
        "world_elapsed_end_s": round(world_elapsed_end / 1e6, 6),
        "actual_elapsed_s": round(actual_elapsed_s, 6),
        "published_elapsed_s": round(published_elapsed_s, 6),
        "actual_pace": round(actual_pace, 5),
        "published_pace": round(published_pace, 5),
        "published_actual_ratio": round(published_pace / actual_pace, 5) if actual_pace > 0 else 0.0,
        "props_actual_pace": None if props_actual_pace is None else round(props_actual_pace, 5),
        "actual_tick_hz": round(actual_tick_hz, 3),
        "published_tick_hz": round(published_tick_hz, 3),
        "speed_mean": round(statistics.mean(speeds), 4),
        "speed_min": round(min(speeds), 4),
        "speed_max": round(max(speeds), 4),
        "steps_taken": int(round(steps_delta)),
        "step_pace": round(step_pace, 5),
        "step_pace_agrees": bool(step_pace_agrees),
        "advance_cpu_ns_delta": round(cpu_ns_delta, 3),
        "advance_discarded_us_delta": round(discarded_us_delta, 3),
        "sim_thread_cores": round(sim_thread_cores, 4),
        "cpu_us_per_step": None if cpu_us_per_step is None else round(cpu_us_per_step, 3),
        "capacity_pace": None if capacity_pace is None else round(capacity_pace, 5),
        "discarded_sim_s": round(discarded_us_delta / 1e6, 5),
        "process_cpu_cores": round(process_cpu_cores, 4),
        "cpu_cores": round(process_cpu_cores, 4),
        "publication_count": len(pub_rows),
        "publication_hz": round(publication_hz, 3),
        "publication_commit_pace": None
        if publication_commit_pace is None
        else round(publication_commit_pace, 5),
        "publication_interval_ms": round(statistics.median(pub_spacing) * 1000.0, 3)
        if pub_spacing
        else None,
        "publication_timestamps_ns": publication_timestamps_ns,
        "publication_timestamps_s": publication_timestamps_s,
        "publication_distinct_count": len(distinct_pub_timestamps),
        "publication_unique_timestamps": unique_publication_timestamps,
        "publication_mismatched_speed_count": len(mismatched_speed_rows),
        "publication_mismatched_speed_timestamps_ns": [
            int(row[0]) for row in mismatched_speed_rows
        ],
        "publication_gaps_ns": publication_gaps_ns,
        "publication_gaps_s": [round(gap, 6) for gap in publication_gaps_s],
        "max_publication_gap_ns": max_publication_gap_ns,
        "max_publication_gap_s": None
        if max_publication_gap_s is None
        else round(max_publication_gap_s, 6),
        "publication_start_endpoint_lag_s": None
        if start_endpoint_lag_s is None
        else round(start_endpoint_lag_s, 6),
        "publication_end_endpoint_lag_s": None
        if end_endpoint_lag_s is None
        else round(end_endpoint_lag_s, 6),
        "publication_start_endpoint_sim_lag_s": round(
            world_elapsed_start - published_elapsed_start, 6
        ),
        "publication_end_endpoint_sim_lag_s": round(
            world_elapsed_end - published_elapsed_end, 6
        ),
        "publication_brackets_complete": publication_brackets_complete,
        "publication_previous_bracket_present": previous_pub is not None,
        "publication_next_bracket_present": next_pub is not None,
        "publication_previous_commit_ns": None
        if previous_pub is None
        else int(previous_pub[0]),
        "publication_next_commit_ns": None if next_pub is None else int(next_pub[0]),
        "max_publication_lag_sim_s": round(max_pub_lag_s, 5),
        "max_publication_lag_ticks": max_pub_lag_ticks,
        "max_sample_lag_sim_s": round(max_sample_lag_s, 5),
    }


def summarize_speed(rows):
    total_actual = sum(r["actual_elapsed_s"] for r in rows)
    total_published = sum(r["published_elapsed_s"] for r in rows)
    total_wall_ns = sum(r["wall_ns"] for r in rows)
    total_steps = sum(r["steps_taken"] for r in rows)
    total_cpu_ns = sum(r["advance_cpu_ns_delta"] for r in rows)
    total_discarded_us = sum(r["advance_discarded_us_delta"] for r in rows)
    aggregate_ratio = total_published / total_actual if total_actual > 0 else 0.0
    step_values = [r["cpu_us_per_step"] for r in rows if r["cpu_us_per_step"] is not None]
    capacity_values = [r["capacity_pace"] for r in rows if r["capacity_pace"] is not None]
    step_aggregate = (total_cpu_ns / 1000.0) / total_steps if total_steps > 0 else None
    capacity_aggregate = (
        (1.0e6 / (step_aggregate * 120.0))
        if step_aggregate is not None and step_aggregate > 0
        else None
    )
    sim_thread_aggregate = (
        (total_cpu_ns / 1e9) / (total_wall_ns / 1e9) if total_wall_ns > 0 else 0.0
    )
    gap_values = [
        r["max_publication_gap_s"]
        for r in rows
        if r["max_publication_gap_s"] is not None
    ]
    gap_ns_values = [
        r["max_publication_gap_ns"]
        for r in rows
        if r["max_publication_gap_ns"] is not None
    ]
    return {
        "windows": len(rows),
        "actual_pace_mean": round(statistics.mean(r["actual_pace"] for r in rows), 5),
        "actual_pace_min": round(min(r["actual_pace"] for r in rows), 5),
        "actual_pace_max": round(max(r["actual_pace"] for r in rows), 5),
        "published_pace_mean": round(statistics.mean(r["published_pace"] for r in rows), 5),
        "published_actual_ratio_mean": round(
            statistics.mean(r["published_actual_ratio"] for r in rows), 5
        ),
        "published_actual_ratio_aggregate": round(aggregate_ratio, 5),
        "process_cpu_cores_mean": round(
            statistics.mean(r["process_cpu_cores"] for r in rows), 4
        ),
        "cpu_cores_mean": round(statistics.mean(r["process_cpu_cores"] for r in rows), 4),
        "sim_thread_cores_mean": round(
            statistics.mean(r["sim_thread_cores"] for r in rows), 4
        ),
        "sim_thread_cores_min": round(min(r["sim_thread_cores"] for r in rows), 4),
        "sim_thread_cores_aggregate": round(sim_thread_aggregate, 4),
        "cpu_us_per_step_mean": round(statistics.mean(step_values), 3) if step_values else None,
        "cpu_us_per_step_aggregate": None if step_aggregate is None else round(step_aggregate, 3),
        "capacity_pace_mean": round(statistics.mean(capacity_values), 5)
        if capacity_values
        else None,
        "capacity_pace_aggregate": None
        if capacity_aggregate is None
        else round(capacity_aggregate, 5),
        "discarded_sim_s_total": round(total_discarded_us / 1e6, 5),
        "steps_total": int(total_steps),
        "publication_hz_mean": round(
            statistics.mean(r["publication_hz"] for r in rows), 3
        ),
        "publication_count_total": sum(r["publication_count"] for r in rows),
        "min_publication_count": min(r["publication_count"] for r in rows),
        "max_publication_gap_ns": max(gap_ns_values) if gap_ns_values else None,
        "max_publication_gap_s": round(max(gap_values), 6) if gap_values else None,
        "max_publication_lag_sim_s": round(
            max(r["max_publication_lag_sim_s"] for r in rows), 5
        ),
        "max_sample_lag_sim_s": round(
            max(r["max_sample_lag_sim_s"] for r in rows), 5
        ),
    }


def _evaluate(meta, rows, by_speed, props, settings_ok, clock_name):
    low_key = min(by_speed, key=lambda k: float(k))
    high_key = max(by_speed, key=lambda k: float(k))
    low = by_speed[low_key]
    high = by_speed[high_key]
    ratio = (
        high["actual_pace_mean"] / low["actual_pace_mean"]
        if low["actual_pace_mean"] > 0
        else 0.0
    )

    speed_readback_ok = all(
        abs(r["speed_mean"] - r["requested_speed"]) <= 0.05
        and r["speed_min"] >= r["requested_speed"] - 0.05
        and r["speed_max"] <= r["requested_speed"] + 0.05
        for r in rows
    )
    observed_speeds = sorted({r["requested_speed"] for r in rows})
    settings_probe_ok = bool(settings_ok)
    settings_ok = settings_probe_ok and speed_readback_ok
    criteria = []
    criteria.append(
        (
            "real settings page readback: 4x then 20x in every window",
            settings_ok,
            f"settings_probe_ok={settings_probe_ok} window_speed_readback_ok={speed_readback_ok} "
            f"requested={','.join(f'{s:g}' for s in observed_speeds)}",
        )
    )

    prop_samples = props
    prop_coherent = [
        abs(p["worldElapsedUsec"] - p["worldTick"] * 1_000_000.0 / 120.0) <= 1000.0
        and abs(p["elapsedUsec"] - p["tick"] * 1_000_000.0 / 120.0) <= 1000.0
        and p["worldTick"] >= p["tick"]
        and p["worldElapsedUsec"] >= p["elapsedUsec"]
        for p in prop_samples
    ]
    props_consistent = bool(prop_samples) and all(prop_coherent)
    criteria.append(
        (
            "public World1 diagnostics coherent with published/live progress",
            props_consistent,
            f"props_samples={len(prop_samples)} coherent={sum(prop_coherent)} "
            f"mono_clock={clock_name or 'missing'}",
        )
    )

    advance_ok = all(
        r["steps_taken"] > 0
        and r["sim_thread_cores"] > 0
        and r["cpu_us_per_step"] is not None
        and r["capacity_pace"] is not None
        and r["step_pace_agrees"]
        for r in rows
    )
    criteria.append(
        (
            "simulation advance trace finite and fixed-step coherent",
            advance_ok,
            "steps/cpu/capacity per window: "
            + ", ".join(
                f"{r['label']}:steps={r['steps_taken']} "
                f"step_us={r['cpu_us_per_step']} cap={r['capacity_pace']} "
                f"agree={r['step_pace_agrees']}"
                for r in rows
            ),
        )
    )

    pub_tracks = (
        low["published_actual_ratio_aggregate"] >= 0.75
        and high["published_actual_ratio_aggregate"] >= 0.75
        and all(r["publication_count"] > 0 for r in rows)
    )
    criteria.append(
        (
            "published progress tracks actual World progress (>=75% aggregate)",
            pub_tracks,
            f"4x={low['published_actual_ratio_aggregate']:.3f} "
            f"20x={high['published_actual_ratio_aggregate']:.3f} "
            f"publication_counts={[r['publication_count'] for r in rows]}",
        )
    )

    if meta["workload"] == "dense":
        mismatch_counts = [
            r["publication_mismatched_speed_count"] for r in rows
        ]
        speeds_match = all(count == 0 for count in mismatch_counts)
        criteria.append(
            (
                "dense publication rows match the requested window speed",
                speeds_match,
                f"mismatched_speed_counts={mismatch_counts} "
                f"mismatched_timestamps_ns="
                f"{[r['publication_mismatched_speed_timestamps_ns'] for r in rows]}",
            )
        )

        unique_flags = [r["publication_unique_timestamps"] for r in rows]
        unique_ok = all(unique_flags)
        criteria.append(
            (
                "dense publication timestamps are unique",
                unique_ok,
                f"unique={unique_flags} "
                f"publication_counts={[r['publication_count'] for r in rows]} "
                f"distinct_counts={[r['publication_distinct_count'] for r in rows]}",
            )
        )

        publication_counts = [r["publication_count"] for r in rows]
        distinct_counts = [r["publication_distinct_count"] for r in rows]
        many_commits = all(
            count >= MIN_DENSE_WINDOW_COMMITS for count in distinct_counts
        )
        criteria.append(
            (
                f"dense windows contain several publication commits "
                f"(>= {MIN_DENSE_WINDOW_COMMITS})",
                many_commits,
                f"publication_counts={publication_counts} "
                f"distinct_counts={distinct_counts} "
                f"required_per_window={MIN_DENSE_WINDOW_COMMITS}",
            )
        )

        brackets = [r["publication_brackets_complete"] for r in rows]
        bracketed = all(brackets)
        criteria.append(
            (
                "dense publication windows have same-speed commits bracketing "
                "both boundaries",
                bracketed,
                f"previous_present={[r['publication_previous_bracket_present'] for r in rows]} "
                f"next_present={[r['publication_next_bracket_present'] for r in rows]}",
            )
        )

        publication_gaps_ns = [r["max_publication_gap_ns"] for r in rows]
        gap_bound_ns = int(round(DENSE_COMMIT_GAP_BOUND_S * 1_000_000_000))
        bounded_gaps = all(
            gap is not None and gap <= gap_bound_ns
            for gap in publication_gaps_ns
        )
        criteria.append(
            (
                "dense publication intercommit gaps bounded "
                f"(<= {DENSE_COMMIT_GAP_BOUND_S:.1f}s including window boundaries)",
                bounded_gaps,
                f"max_gaps_ns={publication_gaps_ns} "
                f"max_gaps_s={[r['max_publication_gap_s'] for r in rows]} "
                f"bound_ns={gap_bound_ns} bound_s={DENSE_COMMIT_GAP_BOUND_S:.3f} "
                f"endpoint_lags_s="
                f"{[(r['publication_start_endpoint_lag_s'], r['publication_end_endpoint_lag_s']) for r in rows]}",
            )
        )

    if meta["workload"] == "baseline":
        criteria.append(
            (
                "baseline pace scales >2x from 4x to 20x",
                ratio >= 2.0,
                f"ratio={ratio:.3f}",
            )
        )
        tol = 0.20
        for speed_key, speed_val in (
            (low_key, float(low_key)),
            (high_key, float(high_key)),
        ):
            mean_pace = by_speed[speed_key]["actual_pace_mean"]
            within = abs(mean_pace - speed_val) <= speed_val * tol
            criteria.append(
                (
                    f"baseline actual pace matches requested {speed_val:g}x within {int(tol*100)}%",
                    within,
                    f"actual={mean_pace:.3f} requested={speed_val:.3f}",
                )
            )
    else:
        target = float(high_key)
        high_near_target = high["actual_pace_mean"] >= target * 0.85
        if high_near_target:
            criteria.append(
                (
                    "dense pace scales >2x from 4x to 20x (capacity not saturated)",
                    ratio >= 2.0,
                    f"ratio={ratio:.3f} high={high['actual_pace_mean']:.3f} target={target:.3f}",
                )
            )
        else:
            # Capacity must be demonstrated by the simulation thread itself.
            # Aggregate process CPU can be high because encoder/D-Bus threads
            # are busy even when the simulation is not saturating.
            saturated = high["sim_thread_cores_mean"] >= 0.75
            capacity_below_target = (
                high["capacity_pace_aggregate"] is not None
                and high["capacity_pace_aggregate"] < target
            )
            no_collapse = (
                low["actual_pace_mean"] >= 0.20
                and high["actual_pace_mean"] >= 0.20
                and ratio >= 0.50
            )
            criteria.append(
                (
                    "dense capacity-limited: simulation thread saturated, live progress bounded, publication tracks World",
                    saturated and capacity_below_target and no_collapse and pub_tracks and advance_ok,
                    (
                        f"ratio={ratio:.3f} "
                        f"sim_thread_cores_20x={high['sim_thread_cores_mean']:.3f} "
                        f"sim_thread_cores_min={high['sim_thread_cores_min']:.3f} "
                        f"step_cpu_us={high['cpu_us_per_step_aggregate']} "
                        f"capacity_20x={high['capacity_pace_aggregate']} "
                        f"discarded_sim_s_20x={high['discarded_sim_s_total']:.3f} "
                        f"live_4x={low['actual_pace_mean']:.3f} "
                        f"live_20x={high['actual_pace_mean']:.3f} "
                        f"process_cpu_20x={high['process_cpu_cores_mean']:.3f} "
                        f"pub_ratio_4x={low['published_actual_ratio_aggregate']:.3f} "
                        f"pub_ratio_20x={high['published_actual_ratio_aggregate']:.3f}"
                    ),
                )
            )

    return {
        "meta": meta,
        "summary_by_speed": by_speed,
        "windows": rows,
        "pace_ratio_20x_over_4x": round(ratio, 4),
        "criteria": [
            {"name": name, "ok": bool(ok), "detail": detail}
            for name, ok, detail in criteria
        ],
        "passed": all(ok for _, ok, _ in criteria),
    }


def analyze_run(run_dir: Path):
    run_dir = Path(run_dir)
    meta_path = run_dir / "meta.json"
    if not meta_path.exists():
        raise AnalysisError(f"missing meta.json in {run_dir}")
    meta = json.loads(meta_path.read_text(encoding="utf-8"))
    if meta.get("workload") not in ("baseline", "dense"):
        raise AnalysisError(f"unrecognised workload in meta.json: {meta.get('workload')!r}")
    if not isinstance(meta.get("outputs"), int) or meta["outputs"] < 1:
        raise AnalysisError("meta.json outputs must be a positive integer")
    if not isinstance(meta.get("density"), int) or meta["density"] < 0:
        raise AnalysisError("meta.json density must be a non-negative integer")

    expected_count = meta.get("windows")
    if not isinstance(expected_count, int) or expected_count < 2:
        raise AnalysisError("meta.json must specify at least two windows per speed")
    windows = load_windows(run_dir / "windows.tsv", expected_count)
    world, pubs, advances = _load_traces(run_dir / "service.log")
    if not world:
        raise AnalysisError("missing galacticchaos.pacing.world trace in service.log")
    if not advances:
        raise AnalysisError("missing galacticchaos.pacing.advance trace in service.log")
    cpu_rows, prop_rows, clock_name = load_monitor(run_dir / "monitor.jsonl")
    if not cpu_rows:
        raise AnalysisError("monitor.jsonl has no process CPU samples")
    if not prop_rows:
        raise AnalysisError("monitor.jsonl has no public World1 property samples")
    if clock_name not in (None, "CLOCK_MONOTONIC"):
        raise AnalysisError(f"monitor clock is not CLOCK_MONOTONIC: {clock_name!r}")

    world_times = [row[0] for row in world]
    world_series = {
        "rows": world,
        "series": CumulativeSeries(
            world_times,
            {
                "worldTick": [row[1] for row in world],
                "worldElapsedUsec": [row[2] for row in world],
                "publishedTick": [row[3] for row in world],
                "publishedElapsedUsec": [row[4] for row in world],
            },
            "world-trace",
        ),
    }
    advance_series = CumulativeSeries(
        [row[0] for row in advances],
        {
            "cpuTotalNs": [row[1] for row in advances],
            "stepsTotal": [row[2] for row in advances],
            "discardedTotalUs": [row[3] for row in advances],
        },
        "advance-trace",
    )
    cpu_series = CumulativeSeries(
        [row["mono_ns"] for row in cpu_rows],
        {"cpuUsec": [row["cpu_usec"] for row in cpu_rows]},
        "process-cpu",
    )

    rows = [
        _analyze_window(window, world_series, advance_series, pubs, cpu_series, prop_rows)
        for window in windows
    ]
    by_speed = {}
    for speed in sorted({r["requested_speed"] for r in rows}):
        by_speed[str(speed)] = summarize_speed(
            [r for r in rows if r["requested_speed"] == speed]
        )

    settings_log = run_dir / "settings-probe.log"
    settings_ok = settings_log.exists() and bool(
        SETTINGS_TOTALS_RE.search(
            settings_log.read_text(encoding="utf-8", errors="replace")
        )
    )
    return _evaluate(meta, rows, by_speed, prop_rows, settings_ok, clock_name)


def format_report(meta, rows, by_speed, ratio, criteria, passed):
    text = []
    text.append(
        f"{meta['workload']} {meta['outputs']}x1920x1080 density={meta['density']} "
        f"seed={meta.get('seed', '?')} commit={meta.get('commit', '?')}"
    )
    text.append(
        "label\trequested\tspeed_mean\twall_s\tactual_pace\tpublished_pace\tpub/actual\t"
        "actual_tick_hz\tsteps\tstep_pace\tstep_cpu_us\tsim_cores\tcapacity_pace\t"
        "discarded_sim_s\tproc_cpu_cores\tpub_hz\tpub_count\tcommit_pace\t"
        "max_pub_lag_s\tmax_sample_lag_s\tprops_pace\tprogress_source\t"
        "pub_timestamps_s\tpub_gaps_s\tmax_pub_gap_s\t"
        "pub_start_endpoint_lag_s\tpub_end_endpoint_lag_s"
    )
    for row in rows:
        interval = "" if row["publication_interval_ms"] is None else f"{row['publication_interval_ms']:.2f}"
        props_pace = "" if row["props_actual_pace"] is None else f"{row['props_actual_pace']:.3f}"
        commit_pace = (
            "" if row["publication_commit_pace"] is None else f"{row['publication_commit_pace']:.3f}"
        )
        step_us = "" if row["cpu_us_per_step"] is None else f"{row['cpu_us_per_step']:.3f}"
        capacity = "" if row["capacity_pace"] is None else f"{row['capacity_pace']:.3f}"
        timestamps = "[" + ",".join(
            f"{value:.3f}" for value in row["publication_timestamps_s"]
        ) + "]"
        gaps = "[" + ",".join(
            f"{value:.3f}" for value in row["publication_gaps_s"]
        ) + "]"
        max_gap = (
            "" if row["max_publication_gap_s"] is None
            else f"{row['max_publication_gap_s']:.3f}"
        )
        start_lag = (
            "" if row["publication_start_endpoint_lag_s"] is None
            else f"{row['publication_start_endpoint_lag_s']:.3f}"
        )
        end_lag = (
            "" if row["publication_end_endpoint_lag_s"] is None
            else f"{row['publication_end_endpoint_lag_s']:.3f}"
        )
        text.append(
            f"{row['label']}\t{row['requested_speed']:g}\t{row['speed_mean']:.3f}\t"
            f"{row['wall_s']:.3f}\t{row['actual_pace']:.3f}\t{row['published_pace']:.3f}\t"
            f"{row['published_actual_ratio']:.3f}\t{row['actual_tick_hz']:.1f}\t"
            f"{row['steps_taken']}\t{row['step_pace']:.3f}\t{step_us}\t"
            f"{row['sim_thread_cores']:.3f}\t{capacity}\t{row['discarded_sim_s']:.3f}\t"
            f"{row['process_cpu_cores']:.3f}\t{row['publication_hz']:.2f}\t"
            f"{row['publication_count']}\t{commit_pace}\t"
            f"{row['max_publication_lag_sim_s']:.3f}\t{row['max_sample_lag_sim_s']:.3f}\t"
            f"{props_pace}\t{row['progress_source']}\t{timestamps}\t{gaps}\t"
            f"{max_gap}\t{start_lag}\t{end_lag}"
        )
    text.append("")
    for row in rows:
        text.append(
            f"publication timing {row['label']}: commit timestamps_ns="
            f"{row['publication_timestamps_ns']} offsets_s="
            f"{row['publication_timestamps_s']} gaps_s={row['publication_gaps_s']} "
            f"max_gap_s={row['max_publication_gap_s']} "
            f"max_gap_ns={row['max_publication_gap_ns']} endpoint lag "
            f"wall_s=[start={row['publication_start_endpoint_lag_s']}, "
            f"end={row['publication_end_endpoint_lag_s']}] sim_s=[start="
            f"{row['publication_start_endpoint_sim_lag_s']}, "
            f"end={row['publication_end_endpoint_sim_lag_s']}] "
            f"brackets_complete={row['publication_brackets_complete']} "
            f"bracketing_commits_ns=[previous={row['publication_previous_commit_ns']}, "
            f"next={row['publication_next_commit_ns']}]"
        )
    text.append("")
    for key, summary in by_speed.items():
        text.append(
            f"speed {key}x: actual_pace_mean={summary['actual_pace_mean']:.3f} "
            f"(range {summary['actual_pace_min']:.3f}-{summary['actual_pace_max']:.3f}) "
            f"published_pace_mean={summary['published_pace_mean']:.3f} "
            f"ratio_agg={summary['published_actual_ratio_aggregate']:.3f} "
            f"proc_cpu_cores={summary['process_cpu_cores_mean']:.3f} "
            f"sim_thread_cores={summary['sim_thread_cores_mean']:.3f} "
            f"step_cpu_us={summary['cpu_us_per_step_aggregate']} "
            f"capacity_pace={summary['capacity_pace_aggregate']} "
            f"discarded_sim_s={summary['discarded_sim_s_total']:.3f} "
            f"pub_hz={summary['publication_hz_mean']:.2f} "
            f"min_pub_count={summary['min_publication_count']} "
            f"max_pub_gap_s={summary['max_publication_gap_s']}"
        )
    text.append(f"pace ratio 20x/4x = {ratio:.3f}")
    for criterion in criteria:
        text.append(
            f"{'PASS' if criterion['ok'] else 'FAIL'}  {criterion['name']} "
            f"({criterion['detail']})"
        )
    text.append(f"RESULT: {'PASS' if passed else 'FAIL'}")
    return "\n".join(text) + "\n"
