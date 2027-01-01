#!/usr/bin/env python3
"""Summarize distinct completed Canvas paints and native publications."""
import argparse
import csv
import math
import re
import sys
from pathlib import Path

OUTPUT_COUNTS = (1, 2, 4)
SCENE_WINDOWS = {
    "survey": (240, 1200),
    # passage/merger remain only to summarize archived pre-v4 evidence;
    # those scripted presets are retired from the active service.
    "passage": (240, 1680),
    "merger": (1800, 3840),
}


def read_trace(path, category):
    if not path.is_file():
        raise ValueError(f"missing trace log {path}")
    prefix = f"galacticchaos.pacing.{category}: "
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if line.startswith(prefix):
                yield line.removeprefix(prefix).split()


def report(label, times, duration):
    intervals = sorted(b - a for a, b in zip(times, times[1:]))
    if not intervals or intervals[0] < 0:
        raise ValueError(f"missing or out-of-order timing samples for {label}")

    def percentile(p):
        return intervals[math.ceil(p * len(intervals)) - 1]

    print(f"{label}: {len(times)} updates, {len(times) / duration:.2f}/s, "
          f"interval ms p50/p95/p99/max "
          f"{percentile(.50)}/{percentile(.95)}/{percentile(.99)}/{intervals[-1]}")


def summarize_window(label, publications, paints_by_view, first, end, report_timing,
                     requested):
    window = [row for row in publications if first[1] <= row[1] < end[1]]
    duration = (end[0] - first[0]) / 1000
    if duration <= 0:
        raise ValueError(f"non-positive wall duration for {label}")
    if not window:
        raise ValueError(f"no publications in {label} ticks [{first[1]}, {end[1]})")
    stars = [row[3] for row in window]
    if report_timing:
        print(f"{label}: requested ticks [{requested[0]}, {requested[1]}), "
              f"observed ticks [{first[1]}, {end[1]}), {duration:.3f}s wall time, "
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
            ordered = sorted(distinct.values())
            report(name, [time for time, _ in ordered], duration)
            print(f"{name} quality: {sorted(qualities[name])}")
    return qualities, (min(stars), max(stars))


def parse_service_settings(run_dir):
    service_log = run_dir / "service.log"
    if not service_log.is_file():
        raise ValueError(f"missing service log {service_log}")
    line = None
    with service_log.open(encoding="utf-8", errors="replace") as log:
        for candidate in log:
            if candidate.startswith("worldservice: topology="):
                line = candidate.strip()
                break
    if line is None:
        raise ValueError(f"missing WorldService startup settings in {service_log}")

    def field(pattern, label):
        match = re.search(pattern, line)
        if not match:
            raise ValueError(f"WorldService startup line is missing {label}")
        return match.group(1)

    speed_text = field(r"\bspeed=([0-9.]+)x\b", "speed")
    return {
        "line": line,
        "seed": int(field(r"\bseed=(\d+)\b", "seed")),
        "density": int(field(r"\bdensity=(\d+)\b", "density")),
        "speed": float(speed_text),
        "speed_text": speed_text,
        "publish_hz": float(field(r"\bpublish_hz=([0-9.]+)\b", "publish_hz")),
        "render_hz": float(field(r"\brender_hz=([0-9.]+)\b", "render_hz")),
        "log_ticks": int(field(r"\blog_ticks=(\d+)\b", "log_ticks")),
        "scene": field(r"\bscene=(\S+)\b", "scene"),
    }


def load_run(evidence, outputs, scene, requested_seed=None):
    settings = parse_service_settings(evidence)
    if settings["scene"] != scene:
        raise ValueError(f"service trace scene {settings['scene']!r} does not match {scene!r}")
    if requested_seed is not None and settings["seed"] != requested_seed:
        raise ValueError(
            f"service trace seed {settings['seed']} does not match requested seed {requested_seed}"
        )
    publications = []
    for fields in read_trace(evidence / "service.log", "publish"):
        if len(fields) != 6:
            raise ValueError(f"malformed publication trace line: {' '.join(fields)}")
        publications.append(tuple(int(value) for value in fields))
    if not publications:
        raise ValueError("service trace has no native publications")

    shell_log = evidence / "plasmashell.log"
    if not shell_log.is_file():
        raise ValueError(f"missing Plasma shell log {shell_log}")
    shell_output = shell_log.read_text(encoding="utf-8", errors="replace")
    applied_speeds = re.findall(r"TOPOLOGY startup speed=([0-9.]+) applied", shell_output)
    if not applied_speeds:
        raise ValueError("the wallpaper did not report applied startup playback speed")
    if any(abs(float(value) - settings["speed"]) > 1e-6 for value in applied_speeds):
        raise ValueError(
            f"wallpaper applied startup speed {applied_speeds} does not match service "
            f"speed {settings['speed_text']}x"
        )
    if "TOPOLOGY MISMATCH" in shell_output:
        raise ValueError("the wallpaper reported a TOPOLOGY MISMATCH")

    paints = {}
    for i in range(outputs):
        view = f"Virtual-{i}"
        geometry = (
            f"TOPOLOGY root screen='{view}' view={view} "
            f"rect={i * 1920},0 1920x1080 dpr=1 matched"
        )
        if geometry not in shell_output:
            raise ValueError(f"missing the expected 1080p View geometry for {view}")
        paints[view] = []

    for fields in read_trace(shell_log, "paint"):
        if len(fields) != 4:
            raise ValueError(f"malformed paint trace line: {' '.join(fields)}")
        time, view, tick, quality = fields
        if view not in paints:
            raise ValueError(f"paint trace for unexpected View {view}")
        paints[view].append((int(time), int(tick), int(quality)))
    for view, view_paints in paints.items():
        if not view_paints:
            raise ValueError(f"missing paints for View {view}")
    return publications, paints, settings


def parse_host(evidence):
    path = evidence / "host.txt"
    if not path.is_file():
        return "unknown", "unknown"
    lines = [line.strip() for line in path.read_text(encoding="utf-8", errors="replace").splitlines()
             if line.strip()]
    compositor = [line for line in lines if line.startswith(("kwin", "plasmashell"))]
    host = [re.sub(r"\s+", " ", line) for line in lines if line not in compositor]
    return ("; ".join(host) if host else "unknown",
            "; ".join(compositor) if compositor else "unknown")


def renderer_info(shell_log):
    if not shell_log.is_file():
        return "unknown"
    values = []
    for line in shell_log.read_text(encoding="utf-8", errors="replace").splitlines():
        if "OpenGL VENDOR:" in line:
            value = "OpenGL VENDOR: " + line.split("OpenGL VENDOR:", 1)[1].strip()
        elif "RENDERER:" in line:
            value = line.split(": ", 1)[-1].strip()
        else:
            continue
        if value not in values:
            values.append(value)
    return " | ".join(values) if values else "unknown"


def load_capture_plan(timing, required):
    plan_path = timing / "capture-plan.tsv"
    if not plan_path.is_file():
        if required:
            raise ValueError(
                "capture plan version is held but timing/capture-plan.tsv is missing")
        return {}
    plan = {}
    with plan_path.open(encoding="utf-8") as lines:
        for line_number, line in enumerate(lines, 1):
            text = line.rstrip("\n")
            if not text:
                continue
            fields = text.split("\t")
            if len(fields) != 2 or not fields[0] or not fields[1].isdigit():
                if required:
                    raise ValueError(
                        f"invalid capture plan line {line_number}: {text}")
                continue
            plan[fields[0]] = int(fields[1])
    return plan


def plan_uses_held_ticks(timing):
    marker = timing / "capture-plan.version"
    if not marker.is_file():
        return False
    return marker.read_text(encoding="utf-8").strip() == "2"


def choose_plan_tick(publications, paints, first, end, midpoint):
    candidates = [row[1] for row in publications if first <= row[1] < end]
    if not candidates:
        raise ValueError(f"no publications in ticks [{first}, {end}) for capture plan")
    painted = [
        tick for tick in candidates
        if all(any(paint[1] == tick for paint in view_paints)
               for view_paints in paints.values())
    ]
    pool = painted or candidates
    return min(pool, key=lambda tick: (abs(tick - midpoint), tick))


def parse_window(text, scene, parser):
    if text is None:
        return SCENE_WINDOWS[scene]
    match = re.fullmatch(r"([0-9]+)[:-]([0-9]+)", text)
    if not match:
        parser.error("--window must be START:END")
    start, end = int(match.group(1)), int(match.group(2))
    if end <= start:
        parser.error("--window end must be greater than start")
    return start, end


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("scene", choices=tuple(SCENE_WINDOWS))
    parser.add_argument("outputs", type=int)
    parser.add_argument("run", choices=("timing", "captures"))
    parser.add_argument("--seed", type=int)
    parser.add_argument("--window", metavar="START:END",
                        help="tick window to summarize (for example 3100:3700)")
    parser.add_argument("--write-plan", action="store_true",
                        help="write timing/capture-plan.tsv for a capture replay")
    parser.add_argument("--allow-missing-images", action="store_true",
                        help="skip PNG validation for historical archives without retained PNGs")
    args = parser.parse_args(argv)
    if args.outputs not in OUTPUT_COUNTS:
        parser.error("outputs must be one of 1, 2 or 4")
    if args.seed is not None and args.seed < 0:
        parser.error("--seed must be non-negative")
    first_tick, end_tick = parse_window(args.window, args.scene, parser)

    timing = args.evidence / "timing"
    publications, paints, settings = load_run(timing, args.outputs, args.scene, args.seed)
    windows = [("Fixed window", first_tick, end_tick)]
    targets = {"survey": ("Fixed window", first_tick)}
    # The service records overlap only while exactly two Galaxies exist.
    overlap = [row[1] for row in publications
               if row[1] < end_tick and row[4] == 2 and row[5]]
    merger = next((row[1] for row in publications if row[4] == 1), 0)
    if args.scene == "passage":
        if not overlap:
            raise ValueError("the timing trace did not contain two-Galaxy overlap")
        windows.append(("Swarm overlap", overlap[0], overlap[-1] + 1))
        targets = {"passage-overlap": ("Swarm overlap", overlap[0])}
    if args.scene == "merger":
        if not first_tick < merger < end_tick or not overlap:
            raise ValueError("the fixed window did not contain overlap and coalescence")
        if args.run == "timing":
            print(f"First single Galaxy tick: {merger}")
        windows.extend([("Swarm overlap", overlap[0], merger),
                        ("Four seconds around coalescence", merger - 240, merger + 240)])
        targets = {"merger-overlap": ("Swarm overlap", overlap[0]),
                   "merger-coalescence": ("Four seconds around coalescence", merger)}

    host, compositor = parse_host(args.evidence)
    print(f"{args.scene}, {args.outputs} x 1920x1080")
    print(f"Seed: {settings['seed']}")
    print(f"Density: {settings['density']}")
    print(f"Speed: {settings['speed_text']}x")
    print(f"Settings: seed={settings['seed']} density={settings['density']} "
          f"speed={settings['speed_text']}x publish_hz={settings['publish_hz']:.2f} "
          f"render_hz={settings['render_hz']:.2f} log_ticks={settings['log_ticks']} "
          f"scene={settings['scene']}")
    print(f"Host: {host}")
    print(f"Compositor: {compositor}")
    print(f"GPU/renderer: {renderer_info(timing / 'plasmashell.log')}")

    observed_min = min(row[1] for row in publications)
    observed_max = max(row[1] for row in publications)
    measured = {}
    for label, start, stop in windows:
        if observed_min > start:
            raise ValueError(
                f"{label}: requested ticks [{start}, {stop}) are not bracketed by "
                f"observed publications [{observed_min}, {observed_max}]: first "
                f"publication tick {observed_min} is after requested start {start}"
            )
        if observed_max < stop:
            raise ValueError(
                f"{label}: requested ticks [{start}, {stop}) are not bracketed by "
                f"observed publications [{observed_min}, {observed_max}]: last "
                f"publication tick {observed_max} is before requested end {stop}"
            )
        first = next((row for row in publications if row[1] >= start), None)
        if first is None:
            raise ValueError(f"no publication at or after tick {start} for {label}")
        end = next((row for row in publications if row[1] >= stop), None)
        if end is None:
            raise ValueError(f"timing trace ends before tick {stop} for {label}")
        qualities, stars = summarize_window(
            label, publications, paints, first, end, args.run == "timing",
            (start, stop))
        measured[label] = (first[1], end[1], qualities, stars, (start, stop))

    if args.run == "timing":
        if args.write_plan:
            planned = {}
            for phase, (label, earliest) in targets.items():
                first, end, _, _, _ = measured[label]
                midpoint = (max(first, earliest) + end) // 2
                planned[phase] = choose_plan_tick(
                    publications, paints, first, end, midpoint)
            with (timing / "capture-plan.tsv").open("w", encoding="utf-8") as plan:
                for phase, target in planned.items():
                    print(phase, target, sep="\t", file=plan)
            (timing / "capture-plan.version").write_text("2\n", encoding="utf-8")
    else:
        verify_captures(args.evidence / "captures", args.outputs, targets, measured,
                        args.scene, args.seed, args.allow_missing_images)


def verify_captures(captures, outputs, targets, measured, scene, requested_seed,
                    allow_missing_images):
    if not captures.is_dir():
        raise ValueError(f"missing captures directory {captures}")
    timing = captures.parent / "timing"
    timed_publications, timed_paints, timed_settings = load_run(
        timing, outputs, scene, requested_seed)
    publications, paints, capture_settings = load_run(
        captures, outputs, scene, requested_seed)
    comparable = ("seed", "density", "speed", "publish_hz", "render_hz", "log_ticks", "scene")
    if any(capture_settings[key] != timed_settings[key] for key in comparable):
        raise ValueError("Capture service settings differ from the timed run")
    by_tick = {row[1]: row for row in publications}
    timed_by_tick = {row[1]: row for row in timed_publications}
    timed_tick_qualities = {view: {} for view in timed_paints}
    for view, view_paints in timed_paints.items():
        for _, tick, quality in view_paints:
            timed_tick_qualities[view].setdefault(tick, set()).add(quality)
    held_plan = plan_uses_held_ticks(timing)
    plan = load_capture_plan(timing, held_plan)
    held_phases = {}
    if held_plan:
        unexpected = sorted(set(plan) - set(targets))
        if unexpected:
            raise ValueError(f"capture plan has unexpected phases: {unexpected}")
        for phase in targets:
            if phase not in plan:
                raise ValueError(f"capture plan is missing phase {phase}")
            planned = plan[phase]
            if planned not in timed_by_tick:
                raise ValueError(
                    f"{phase} capture plan tick {planned} has no timed publication")
            held_phases[phase] = planned
    expected = {(phase, view) for phase in targets for view in paints}
    with (captures / "calls.tsv").open(encoding="utf-8") as calls:
        for call in csv.DictReader(calls, delimiter="\t"):
            phase, view = call["phase"], call["view"]
            if (phase, view) not in expected:
                raise ValueError(f"Unexpected capture call: {phase} {view}")
            expected.remove((phase, view))
            image = captures / call["image"]
            if not allow_missing_images:
                if not image.is_file():
                    raise ValueError(f"missing capture image {call['image']}")
                if image.stat().st_size == 0:
                    raise ValueError(f"empty capture image {call['image']}")
            label, _ = targets[phase]
            first, end, qualities, (min_stars, max_stars), requested = measured[label]
            planned = held_phases.get(phase)
            start_ms, end_ms = int(call["start_ms"]), int(call["end_ms"])
            view_paints = paints[view]
            before = next((paint for paint in reversed(view_paints)
                           if paint[0] < start_ms), None)
            if before is None:
                raise ValueError(f"{call['image']} has no completed paint before the capture")
            during = [paint for paint in view_paints if start_ms <= paint[0] <= end_ms]
            visible = [before, *during]
            native_before = next((row for row in reversed(publications)
                                  if row[0] < start_ms), None)
            if native_before is None:
                raise ValueError(f"{call['image']} has no native publication before the capture")
            native_during = [row for row in publications if start_ms <= row[0] <= end_ms]
            native_frames = [native_before, *native_during]
            capture_ticks = {paint[1] for paint in visible} | {row[1] for row in native_frames}
            if planned is not None and capture_ticks != {planned}:
                raise ValueError(
                    f"{call['image']} did not hold planned tick {planned}: "
                    f"capture ticks {sorted(capture_ticks)}")
            for tick in sorted(capture_ticks):
                row = by_tick.get(tick)
                if row is None:
                    raise ValueError(f"{call['image']} tick {tick} has no capture publication")
                _, _, _, stars, galaxies, overlap = row
                timed_row = timed_by_tick.get(tick)
                if timed_row is not None:
                    if stars != timed_row[3]:
                        raise ValueError(
                            f"{call['image']} tick {tick} native Stars {stars} "
                            f"differ from timed publication {timed_row[3]}")
                elif not min_stars <= stars <= max_stars:
                    raise ValueError(f"{call['image']} tick {tick} missed {label} or its Star count")
                if (not first <= tick < end
                        or (phase.endswith("-overlap") and not (galaxies == 2 and overlap))
                        or (phase == "merger-coalescence" and galaxies != 1)):
                    raise ValueError(f"{call['image']} tick {tick} missed {label} or its Star count")
            capture_qualities = {paint[2] for paint in visible}
            if any(
                paint[1] in timed_tick_qualities[view]
                and paint[2] not in timed_tick_qualities[view][paint[1]]
                for paint in visible
            ) or not capture_qualities <= qualities[view] or (
                phase != "survey" and capture_qualities != {1}
            ):
                raise ValueError(f"{call['image']} quality {sorted(capture_qualities)} mismatched {label}")
            held_note = f", held tick {planned}" if planned is not None else ""
            print(f"{call['image']}: {label} requested ticks "
                  f"[{requested[0]}, {requested[1]}), observed ticks [{first}, {end}), "
                  f"capture paint ticks {before[1]}–{visible[-1][1]}, "
                  f"native publication ticks {native_before[1]}–{native_frames[-1][1]}, "
                  f"quality {sorted(capture_qualities)}{held_note}")
    if expected:
        raise ValueError(f"Missing captures: {sorted(expected)}")


if __name__ == "__main__":
    try:
        main()
    except ValueError as error:
        print(f"summarize-dense-plasma.py: {error}", file=sys.stderr)
        sys.exit(1)
