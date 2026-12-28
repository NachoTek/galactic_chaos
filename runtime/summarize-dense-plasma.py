#!/usr/bin/env python3
"""Summarize distinct completed Canvas paints and native publications."""
import csv
import math
import sys
from pathlib import Path


def read_trace(path, category):
    for line in path.open():
        if line.startswith(f"galacticchaos.pacing.{category}: "):
            yield line.split(": ", 1)[1].split()


def report(label, times, duration):
    intervals = sorted(b - a for a, b in zip(times, times[1:]))
    if not intervals or intervals[0] < 0:
        raise ValueError(f"missing or out-of-order timing samples for {label}")

    def percentile(p):
        return intervals[math.ceil(p * len(intervals)) - 1]

    print(f"{label}: {len(times)} updates, {len(times) / duration:.2f}/s, "
          f"interval ms p50/p95/p99/max "
          f"{percentile(.50)}/{percentile(.95)}/{percentile(.99)}/{intervals[-1]}")


def summarize_window(label, publications, paints_by_view, first, end, report_timing):
    window = [row for row in publications if first[1] <= row[1] < end[1]]
    duration = (end[0] - first[0]) / 1000
    stars = [row[3] for row in window]
    if report_timing:
        print(f"{label}: ticks [{first[1]}, {end[1]}), {duration:.3f}s wall time, "
              f"{min(stars)}–{max(stars)} native Stars")
        report("RenderFrameFd", [row[0] for row in window], duration)

    ticks = {row[1] for row in window}
    qualities = {}
    for name, paints in paints_by_view.items():
        distinct = {}
        for time, tick, quality in paints:
            if first[0] <= time < end[0] and tick in ticks:
                distinct.setdefault(tick, (time, quality))
        qualities[name] = {quality for _, quality in distinct.values()}
        if report_timing:
            report(name, [time for time, _ in distinct.values()], duration)
            print(f"{name} quality: {sorted(qualities[name])}")
    return qualities, (min(stars), max(stars))


def load_run(evidence, outputs):
    publications = [tuple(map(int, row)) for row in read_trace(evidence / "service.log", "publish")]
    shell_log = evidence / "plasmashell.log"
    shell_output = shell_log.read_text()
    if "startup speed=1 applied" not in shell_output:
        raise ValueError("the wallpaper did not report 1× playback")
    paints = {}
    for i in range(outputs):
        view = f"Virtual-{i}"
        geometry = f"TOPOLOGY root screen='{view}' view={view} rect={i * 1920},0 1920x1080 dpr=1 matched"
        if geometry not in shell_output:
            raise ValueError(f"missing the expected 1080p View geometry for {view}")
        paints[view] = []
    for time, view, tick, quality in read_trace(shell_log, "paint"):
        paints[view].append((int(time), int(tick), int(quality)))
    return publications, paints


def main(evidence, scene, outputs, run):
    # passage/merger remain only to summarize archived pre-v4 evidence;
    # those scripted presets are retired from the active service.
    first_tick, end_tick = {"survey": (240, 1200), "passage": (240, 1680),
                            "merger": (1800, 3840)}[scene]
    timing = evidence / "timing"
    publications, paints = load_run(timing, outputs)
    windows = [("Fixed window", first_tick, end_tick)]
    targets = {"survey": ("Fixed window", first_tick)}
    overlap = [row[1] for row in publications if row[1] < end_tick and row[5]]
    merger = next((row[1] for row in publications if row[4] == 1), 0)
    if scene == "passage":
        windows.append(("Swarm overlap", overlap[0], overlap[-1] + 1))
        targets = {"passage-overlap": ("Swarm overlap", overlap[0])}
    if scene == "merger":
        if not first_tick < merger < end_tick or not overlap:
            raise ValueError("the fixed window did not contain overlap and coalescence")
        if run == "timing":
            print(f"First single Galaxy tick: {merger}")
        windows.extend([("Swarm overlap", overlap[0], merger),
                        ("Four seconds around coalescence", merger - 240, merger + 240)])
        targets = {"merger-overlap": ("Swarm overlap", overlap[0]),
                   "merger-coalescence": ("Four seconds around coalescence", merger)}

    print(f"{scene}, {outputs} x 1920x1080")
    measured = {}
    for label, start, stop in windows:
        first = next(row for row in publications if row[1] >= start)
        end = next(row for row in publications if row[1] >= stop)
        qualities, stars = summarize_window(label, publications, paints, first, end, run == "timing")
        measured[label] = (first[1], end[1], qualities, stars)

    if run == "timing":
        with (timing / "capture-plan.tsv").open("w") as plan:
            for phase, (label, earliest) in targets.items():
                first, end, _, _ = measured[label]
                print(phase, (max(first, earliest) + end) // 2, sep="\t", file=plan)
    else:
        verify_captures(evidence / "captures", outputs, targets, measured)


def verify_captures(captures, outputs, targets, measured):
    def settings(run):
        with (run / "service.log").open() as log:
            return next(line for line in log if line.startswith("worldservice: topology="))

    if settings(captures) != settings(captures.parent / "timing"):
        raise ValueError("Capture service settings differ from the timed run")
    publications, paints = load_run(captures, outputs)
    by_tick = {row[1]: row for row in publications}
    expected = {(phase, view) for phase in targets for view in paints}
    with (captures / "calls.tsv").open() as calls:
        for call in csv.DictReader(calls, delimiter="\t"):
            phase, view = call["phase"], call["view"]
            expected.remove((phase, view))
            label, _ = targets[phase]
            first, end, qualities, (min_stars, max_stars) = measured[label]
            start_ms, end_ms = int(call["start_ms"]), int(call["end_ms"])
            view_paints = paints[view]
            before = next(paint for paint in reversed(view_paints) if paint[0] < start_ms)
            during = [paint for paint in view_paints if start_ms <= paint[0] <= end_ms]
            visible = [before, *during]
            native_before = next(row for row in reversed(publications) if row[0] < start_ms)
            native_during = [row for row in publications if start_ms <= row[0] <= end_ms]
            native_frames = [native_before, *native_during]
            capture_ticks = {paint[1] for paint in visible} | {row[1] for row in native_frames}
            for tick in sorted(capture_ticks):
                _, _, _, stars, galaxies, overlap = by_tick[tick]
                if (not first <= tick < end or not min_stars <= stars <= max_stars
                        or (phase.endswith("-overlap") and not overlap)
                        or (phase == "merger-coalescence" and galaxies != 1)):
                    raise ValueError(f"{call['image']} tick {tick} missed {label} or its Star count")
            capture_qualities = {paint[2] for paint in visible}
            if not capture_qualities <= qualities[view] or (phase != "survey" and capture_qualities != {1}):
                raise ValueError(f"{call['image']} quality {sorted(capture_qualities)} mismatched {label}")
            print(f"{call['image']}: {label} measured ticks [{first}, {end}), "
                  f"capture paint ticks {before[1]}–{visible[-1][1]}, "
                  f"native publication ticks {native_before[1]}–{native_frames[-1][1]}, "
                  f"quality {sorted(capture_qualities)}")
    if expected:
        raise ValueError(f"Missing captures: {sorted(expected)}")


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2], int(sys.argv[3]), sys.argv[4])
