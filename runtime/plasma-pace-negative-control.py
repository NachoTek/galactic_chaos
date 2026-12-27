#!/usr/bin/env python3
"""Repeatable negative controls for the shared #66 Plasma pace classifier.

Generates synthetic run directories on the shared CLOCK_MONOTONIC timeline and
asserts the classifier rejects:
  1. a flat/slow dense run whose process CPU is high (encoder threads busy)
     but whose simulation thread is not saturated;
  2. the former nested false pass 0.01x -> 0.01x;
  3. a baseline whose live World scales 4x -> 20x but publication is stalled.

A synthetic saturated dense positive control must still pass, proving the
checks reject the failure modes rather than everything.
"""
from __future__ import annotations

import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from plasma_pace_analysis import AnalysisError, analyze_run  # noqa: E402

TICKS_PER_SIM_S = 120.0
WINDOWS = [
    ("4x-w1", 4.0, 1.0, 3.0),
    ("4x-w2", 4.0, 3.4, 5.4),
    ("20x-w1", 20.0, 6.2, 8.2),
    ("20x-w2", 20.0, 8.6, 10.6),
]
SETTINGS_TIME = 5.8
END_TIME = 11.5


def _sim_time(t: float, pace_4: float, pace_20: float) -> float:
    if t <= SETTINGS_TIME:
        return pace_4 * t
    return pace_4 * SETTINGS_TIME + pace_20 * (t - SETTINGS_TIME)


def _speed(t: float) -> float:
    return 4.0 if t <= SETTINGS_TIME else 20.0


def _ticks_and_us(t: float, pace_4: float, pace_20: float, pub_ratio: float):
    sim = _sim_time(t, pace_4, pace_20)
    tick = int(round(sim * TICKS_PER_SIM_S))
    elapsed_us = int(round(tick * 1_000_000.0 / TICKS_PER_SIM_S))
    pub_tick = int(round(tick * pub_ratio))
    pub_tick = min(pub_tick, tick)
    pub_us = int(round(pub_tick * 1_000_000.0 / TICKS_PER_SIM_S))
    pub_us = min(pub_us, elapsed_us)
    return tick, elapsed_us, pub_tick, pub_us


def make_run(
    base: Path,
    name: str,
    *,
    workload: str,
    pace_4: float,
    pace_20: float,
    sim_cores: float,
    process_cpu_cores: float,
    pub_ratio: float,
    discarded_rate: float = 0.0,
) -> Path:
    run = base / name
    run.mkdir(parents=True, exist_ok=True)
    meta = {
        "case": name,
        "workload": workload,
        "outputs": 1 if workload == "dense" else 2,
        "density": 1200 if workload == "dense" else 0,
        "seed": 24301,
        "window_seconds": 2.0,
        "windows": 2,
        "warmup": 1.0,
        "settle": 0.0,
        "commit": "synthetic-negative-control",
        "branch": "synthetic",
    }
    (run / "meta.json").write_text(json.dumps(meta) + "\n", encoding="utf-8")
    with (run / "windows.tsv").open("w", encoding="utf-8") as handle:
        handle.write("label\tspeed\tstart_mono_ns\tend_mono_ns\tstart_wall_ms\tend_wall_ms\n")
        for label, speed, start_s, end_s in WINDOWS:
            handle.write(
                f"{label}\t{speed:g}\t{int(start_s * 1e9)}\t{int(end_s * 1e9)}\t"
                f"{int(start_s * 1000)}\t{int(end_s * 1000)}\n"
            )
    (run / "settings-probe.log").write_text(
        "Totals: 2 passed, 0 failed, 0 skipped\n", encoding="utf-8"
    )

    trace_lines = []
    # Advance trace every 50 ms; cumulative in-call thread CPU excludes logging.
    prev_tick = 0
    prev_cpu = 0
    prev_discard = 0
    samples = int(END_TIME / 0.05) + 1
    for index in range(samples):
        t = index * 0.05
        tick, elapsed_us, _, _ = _ticks_and_us(t, pace_4, pace_20, pub_ratio)
        tick = max(tick, prev_tick)
        cpu_total = int(round(sim_cores * t * 1e9))
        discard_total = int(round(discarded_rate * t * 1e6))
        call_steps = max(0, tick - prev_tick)
        call_cpu = max(0, cpu_total - prev_cpu)
        call_discard = max(0, discard_total - prev_discard)
        trace_lines.append(
            f"galacticchaos.pacing.advance: {int(t * 1e9)} {cpu_total} {tick} "
            f"{discard_total} {tick} {elapsed_us} {_speed(t):g} {call_cpu} "
            f"{int(0.05e9)} {call_steps} {call_discard}"
        )
        prev_tick, prev_cpu, prev_discard = tick, cpu_total, discard_total

    # World trace every 100 ms and publication commits every 250 ms.
    stage = {index * 0.1: "world" for index in range(int(END_TIME / 0.1) + 1)}
    for index in range(int(END_TIME / 0.25) + 1):
        stage[index * 0.25] = "pub"
    for t in sorted(stage):
        tick, elapsed_us, pub_tick, pub_us = _ticks_and_us(t, pace_4, pace_20, pub_ratio)
        if stage[t] in ("world", "pub"):
            trace_lines.append(
                f"galacticchaos.pacing.world: {int(round(t * 1e9))} {tick} "
                f"{elapsed_us} {pub_tick} {pub_us} {_speed(t):g}"
            )
        if stage[t] == "pub":
            trace_lines.append(
                f"galacticchaos.pacing.publication: {int(round(t * 1e9))} "
                f"{pub_tick} {pub_us} {tick} {elapsed_us} {_speed(t):g}"
            )
    (run / "service.log").write_text("\n".join(trace_lines) + "\n", encoding="utf-8")

    monitor_lines = [json.dumps({"kind": "clock", "mono_clock": "CLOCK_MONOTONIC"})]
    for index in range(int(END_TIME / 0.1) + 1):
        t = index * 0.1
        monitor_lines.append(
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
    for index in range(int(END_TIME / 0.2) + 1):
        t = index * 0.2
        tick, elapsed_us, pub_tick, pub_us = _ticks_and_us(t, pace_4, pace_20, pub_ratio)
        monitor_lines.append(
            json.dumps(
                {
                    "kind": "props",
                    "mono_ns": int(round(t * 1e9)),
                    "wall_ms": int(t * 1000),
                    "speed": _speed(t),
                    "tick": pub_tick,
                    "elapsedUsec": pub_us,
                    "worldTick": tick,
                    "worldElapsedUsec": elapsed_us,
                },
                sort_keys=True,
            )
        )
    (run / "monitor.jsonl").write_text("\n".join(monitor_lines) + "\n", encoding="utf-8")
    return run


def failed_criteria(result) -> list[str]:
    return [c["name"] for c in result.get("criteria", []) if not c["ok"]]


def main() -> int:
    failures = 0
    with tempfile.TemporaryDirectory(prefix="gc-pace-negative-") as tmp:
        base = Path(tmp)
        controls = [
            (
                "flat-slow-nonsaturated-high-process-cpu",
                dict(
                    workload="dense",
                    pace_4=1.5,
                    pace_20=1.4,
                    sim_cores=0.10,
                    process_cpu_cores=2.0,
                    pub_ratio=0.98,
                ),
                "dense capacity-limited",
            ),
            (
                "former-nested-0.01-to-0.01",
                dict(
                    workload="dense",
                    pace_4=0.01,
                    pace_20=0.01,
                    sim_cores=0.10,
                    process_cpu_cores=2.0,
                    pub_ratio=0.98,
                ),
                "dense capacity-limited",
            ),
            (
                "publication-stalled-baseline",
                dict(
                    workload="baseline",
                    pace_4=4.0,
                    pace_20=20.0,
                    sim_cores=0.20,
                    process_cpu_cores=0.25,
                    pub_ratio=0.05,
                ),
                "published progress tracks",
            ),
        ]
        for name, params, expected_failed in controls:
            run = make_run(base, name, **params)
            result = analyze_run(run)
            failed = failed_criteria(result)
            rejected = (not result["passed"]) and any(
                expected_failed in criterion for criterion in failed
            )
            status = "PASS" if rejected else "FAIL"
            print(
                f"{status}  negative control {name}: rejected={not result['passed']} "
                f"failed={failed}"
            )
            if not rejected:
                failures += 1

        positive = make_run(
            base,
            "positive-saturated-dense",
            workload="dense",
            pace_4=3.7,
            pace_20=2.5,
            sim_cores=0.98,
            process_cpu_cores=1.6,
            pub_ratio=0.98,
            discarded_rate=0.4,
        )
        result = analyze_run(positive)
        ok = result["passed"]
        print(
            f"{'PASS' if ok else 'FAIL'}  positive control saturated dense: "
            f"passed={ok} failed={failed_criteria(result)}"
        )
        if not ok:
            failures += 1

        windows_path = positive / "windows.tsv"
        header, first_4x, _, first_20x, _ = windows_path.read_text(encoding="utf-8").splitlines()
        windows_path.write_text(f"{header}\n{first_4x}\n{first_20x}\n", encoding="utf-8")
        incomplete_rejected = False
        try:
            analyze_run(positive)
        except AnalysisError as error:
            incomplete_rejected = "expected 2 windows" in str(error)
        print(f"{'PASS' if incomplete_rejected else 'FAIL'}  missing repetitions control: "
              f"rejected={incomplete_rejected}")
        if not incomplete_rejected:
            failures += 1

        missing = make_run(
            base,
            "missing-advance-proof",
            workload="baseline",
            pace_4=4.0,
            pace_20=20.0,
            sim_cores=0.15,
            process_cpu_cores=0.2,
            pub_ratio=0.98,
        )
        (missing / "service.log").write_text(
            "\n".join(
                line
                for line in (missing / "service.log").read_text(encoding="utf-8").splitlines()
                if not line.startswith("galacticchaos.pacing.advance:")
            )
            + "\n",
            encoding="utf-8",
        )
        missing_rejected = False
        try:
            analyze_run(missing)
        except AnalysisError:
            missing_rejected = True
        print(
            f"{'PASS' if missing_rejected else 'FAIL'}  missing-proof control: "
            f"rejected={missing_rejected}"
        )
        if not missing_rejected:
            failures += 1

    if failures:
        print(f"RESULT: FAIL {failures} negative-control assertion(s) failed")
        return 1
    print("RESULT: PASS negative controls rejected and positive control passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
