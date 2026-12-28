#!/usr/bin/env python3
"""Associate installed containment captures with completed View paints."""
import csv
import sys
from collections import defaultdict
from pathlib import Path

from PIL import Image

def trace(path, category):
    prefix = f"galacticchaos.{category}: "
    with path.open() as log:
        for line in log:
            if line.startswith(prefix):
                yield line.removeprefix(prefix).split()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def summarize(path, scene, outputs):
    # passage/merger remain only to summarize archived pre-v4 evidence;
    # those scripted presets are retired from the active service.
    publications = {}
    cycles = {}
    paints = defaultdict(list)
    for _, tick, _, stars, galaxies, overlap in trace(path / "service.log", "pacing.publish"):
        publications[int(tick)] = (int(stars), int(galaxies), int(overlap))
    for tick, cycle, age in trace(path / "service.log", "visual.cycle"):
        cycles[int(tick)] = (int(cycle), float(age))
    for time, view, tick, quality in trace(path / "plasmashell.log", "pacing.paint"):
        paints[view].append((int(time), int(tick), int(quality)))

    with (path / "calls.tsv").open() as calls:
        captures = list(csv.DictReader(calls, delimiter="\t"))

    if scene == "merger":
        ticks = range(2438, 2447)
        for output in range(outputs):
            view = f"Virtual-{output}"
            sequence = [int(call["phase"]) for call in captures
                        if call["view"] == view and call["phase"].isdigit()
                        and int(call["phase"]) in ticks]
            require(sequence == list(ticks), f"{view} missing consecutive merger captures: {sequence}")
        stars = {publications[tick][0] for tick in ticks}
        cores = [publications[tick][1] for tick in ticks]
        require(stars == {42000}, f"Star count changed through coalescence: {stars}")
        require(cores == sorted(cores, reverse=True) and cores[0] == 2 and cores[-1] == 1,
                f"expected one two-to-one transition in consecutive merger Frames: {cores}")

    print("image,paint_tick_min,paint_tick_max,quality_max,cycle,cycle_age_seconds,stars,galaxies,overlap")
    for call in captures:
        phase = call["phase"]
        view = call["view"]
        start, end = (int(call[key]) for key in ("start_ms", "end_ms"))
        before = [paint for paint in paints[view] if paint[0] <= start]
        require(before, f"{view} has no completed paint before {phase}")
        candidates = [before[-1]] + [paint for paint in paints[view] if start < paint[0] <= end]
        ticks = [tick for _, tick, _ in candidates]
        require(all(tick in cycles for tick in ticks), f"missing Cycle data at {ticks}")
        age_min, age_max = min(cycles[tick][1] for tick in ticks), max(cycles[tick][1] for tick in ticks)
        cycle_set = {cycles[tick][0] for tick in ticks}
        stars, galaxies, overlap = zip(*(publications[tick] for tick in ticks))
        if phase.isdigit():
            require(set(ticks) == {int(phase)}, f"{phase} capture used ticks {ticks}")
        elif phase == "late-join":
            require(cycle_set == {0} and age_min >= 2.8, f"{view} captured an opening at late join")
        else:
            require(cycle_set == {1}, f"{phase} did not capture the restarted Cycle")
            if phase == "restart-24":
                require(age_max < 1.0, f"{view} missed the restart opening")
            elif phase == "restart-360":
                require(age_min >= 2.8, f"{view} did not capture the developed restart")
        with Image.open(path / call["image"]) as image:
            require(image.size == (1920, 1080), f"unexpected image size for {call['image']}")
        quality = sorted({quality for _, _, quality in candidates})
        print(f"{call['image']},{min(ticks)},{max(ticks)},{quality[-1]},"
              f"{min(cycle_set)},{age_min:.3f}–{age_max:.3f},"
              f"{min(stars)}–{max(stars)},{min(galaxies)}–{max(galaxies)},{min(overlap)}–{max(overlap)}")

    if any(call["phase"] == "late-join" for call in captures):
        _, first_tick, _ = paints["Virtual-1"][0]
        first_cycle, first_age = cycles[first_tick]
        require(first_cycle == 0 and first_age >= 2.8,
                f"joining View painted an opening at tick {first_tick}")
        require(paints["Virtual-0"][0][1] < first_tick, "both Views joined together")
        print(f"Joining View first painted authority tick {first_tick} (Cycle 0).", file=sys.stderr)


if __name__ == "__main__":
    summarize(Path(sys.argv[1]), sys.argv[2], int(sys.argv[3]))
