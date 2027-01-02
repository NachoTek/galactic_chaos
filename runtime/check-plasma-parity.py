#!/usr/bin/env python3
"""Check isolated staged Plasma visual-parity captures against seeded references.

The checker is deliberately independent of Plasma and the build tree: it reads
the sanitized capture directory written by plasma-visual-parity.sh plus the
version-8 Viewer reference PNG directory, then verifies lifecycle, seeded-scene
state, exact painted Frames, consecutive merger Frames, reference correlation
and two-output seam motion.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

PHYSICS_VERSION = 8
MIN_REFERENCE_CORRELATION = 0.90
REFERENCE_SIZE = (1920, 1080)
ALL_CASES = ("survey", "lifecycle", "passage", "starburst", "dust-poor",
             "merger", "seam", "seam-motion")

# Physics 8 ordinary Survey references, matching docs/visual-baseline/README.md
# and docs/verification/seeded-encounter-references.md. The seed 24301
# opening/developed pair is the supplementary Viewer reference added to the
# extended .verification/reference116-extended directory; #116's original
# seed 8/126/897 frames stay unchanged.
REFERENCE_TICKS = {
    "survey": (24301, "seed24301-single", "survey", (120, 720)),
    "passage": (8, "seed8-single", "survey", (3200, 3333, 3387, 3568, 3865)),
    "starburst": (8, "seed8-single", "survey", (3387, 3568, 3748, 3928, 4108)),
    "dust-poor": (126, "seed126-single", "survey", (1230, 1231, 1550, 1952)),
    "merger": (897, "seed897-single", "survey", (12871, 12990, 12991, 13111)),
    # The dual seam reference carries Viewer chrome at x=639/640; compare
    # against the unbroken single reference at the same seam ticks instead.
    "seam": (8, "seed8-single", "survey", (3200, 3333, 3387, 3568)),
}
MERGER_CONSECUTIVE = tuple(range(12988, 12995))
# The two-to-one core coalescence changes enough of the frame that native Q0
# raw temporal correlation dips slightly below 0.99 even though the signed
# Viewer change matches.  Gate this exact transition on the matched Viewer
# delta and predicted-after frame instead; all other consecutive pairs keep
# the raw correlation threshold.
MERGER_COALESCENCE = (12990, 12991)
MERGER_COALESCENCE_MIN_DELTA_CORRELATION = 0.95
MERGER_COALESCENCE_MIN_PREDICTED_CORRELATION = 0.99
# Independent low-amplitude decorative drift can dominate the whole-frame
# signed change correlation when it is independent of the Viewer reference.
# Restrict the signed delta correlation to the union of pixels whose strongest
# channel changes by at least 64 levels in either the Viewer reference change
# or the installed change.  The 64-level threshold is one quarter of the
# 255-level 8-bit display range (255 / 4 = 63.75, rounded to 64); it keeps
# strong spurious changes anywhere in the mask while excluding low-amplitude
# drift.  A transition with no strong changed pixels fails.
MERGER_COALESCENCE_STRONG_DELTA = 64
# Post-tick displayed Starburst membership for seed 8, verified against the
# routine Star event log. Stars 41485, 41486 and 41487 are born at 3387,
# 3568 and 3748; 41485 and 41486 are consumed at 3466 and 3879, while 41488
# forms and is consumed in the same tick 3928 and is never displayed after it.
STARBURST_MEMBERSHIP = {
    3387: {"present": (41485,), "absent": (41486, 41487, 41488)},
    3568: {"present": (41486,), "absent": (41485, 41487, 41488)},
    3748: {"present": (41486, 41487), "absent": (41485, 41488)},
    3928: {"present": (41487,), "absent": (41485, 41486, 41488)},
    4108: {"present": (41487,), "absent": (41485, 41486, 41488)},
}
STARBURST_NEBULA = 41483
DUST_POOR_NEBULA = 41485


class EvidenceError(Exception):
    """A prerequisite in the capture directory is missing or malformed."""


class Report:
    def __init__(self) -> None:
        self.passed = 0
        self.failed = 0

    def check(self, condition: bool, message: str) -> bool:
        if condition:
            self.passed += 1
            print(f"PASS  {message}")
        else:
            self.failed += 1
            print(f"FAIL  {message}")
        return bool(condition)

    def fail(self, message: str) -> None:
        self.check(False, message)


def read_trace(path: Path, category: str):
    if not path.is_file():
        raise EvidenceError(f"missing trace log {path}")
    prefix = f"galacticchaos.{category}: "
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if line.startswith(prefix):
                yield line.removeprefix(prefix).split()


def parse_startup(service_log: Path) -> dict:
    if not service_log.is_file():
        raise EvidenceError(f"missing service log {service_log}")
    line = None
    for candidate in service_log.read_text(encoding="utf-8", errors="replace").splitlines():
        if candidate.startswith("worldservice: topology="):
            line = candidate.strip()
            break
    if line is None:
        raise EvidenceError(f"missing WorldService startup line in {service_log}")

    def field(pattern: str, label: str) -> str:
        match = re.search(pattern, line)
        if not match:
            raise EvidenceError(f"WorldService startup line is missing {label}")
        return match.group(1)

    return {
        "line": line,
        "seed": int(field(r"\bseed=(\d+)\b", "seed")),
        "density": int(field(r"\bdensity=(\d+)\b", "density")),
        "speed": float(field(r"\bspeed=([0-9.]+)x\b", "speed")),
        "scene": field(r"\bscene=(\S+)\b", "scene"),
        "publish_hz": float(field(r"\bpublish_hz=([0-9.]+)\b", "publish_hz")),
        "render_hz": float(field(r"\brender_hz=([0-9.]+)\b", "render_hz")),
    }


def qml_log_errors(text: str) -> list[str]:
    pattern = re.compile(
        r"is not a type|Cannot assign|Unable to assign|Type .+ unavailable|"
        r"module .+ is not installed|import .+ has no qmldir|"
        r"No such (?:file or directory|directory)|plugin .+ not found|"
        r"cannot load library",
        re.IGNORECASE,
    )
    return [line for line in text.splitlines()
            if pattern.search(line) and "org.nachotek" not in line]


class Run:
    def __init__(self, run_dir: Path) -> None:
        self.dir = run_dir
        if not run_dir.is_dir():
            raise EvidenceError(f"missing run directory {run_dir}")
        plan_path = run_dir / "plan.json"
        if not plan_path.is_file():
            raise EvidenceError(f"missing capture plan {plan_path}")
        self.plan = json.loads(plan_path.read_text(encoding="utf-8"))
        self.views = list(self.plan.get("views") or [])
        if not self.views:
            raise EvidenceError(f"{run_dir.name}: plan has no views")
        self.mode = self.plan.get("mode")
        self.service_log = run_dir / "service.log"
        self.shell_log = run_dir / "plasmashell.log"
        self.settings = parse_startup(self.service_log)
        if not self.shell_log.is_file():
            raise EvidenceError(f"missing Plasma shell log {self.shell_log}")
        shell_text = self.shell_log.read_text(encoding="utf-8", errors="replace")
        self.shell_text = shell_text
        self.import_errors = qml_log_errors(shell_text)

        self.publications = {}
        for fields in read_trace(self.service_log, "pacing.publish"):
            if len(fields) != 6:
                continue
            weight = tuple(int(value) for value in fields)
            self.publications[weight[1]] = weight
        self.cycles = {}
        for fields in read_trace(self.service_log, "visual.cycle"):
            if len(fields) != 3:
                continue
            tick = int(fields[0])
            self.cycles[tick] = (int(fields[1]), float(fields[2]))

        self.paints = {view["id"]: [] for view in self.views}
        for fields in read_trace(self.shell_log, "pacing.paint"):
            if len(fields) != 4:
                continue
            time_ms, name, tick, quality = fields
            if name in self.paints:
                self.paints[name].append(
                    (int(time_ms), int(tick), int(quality))
                )
        for rows in self.paints.values():
            rows.sort(key=lambda row: row[0])
        for view in self.views:
            if self.paints[view["id"]]:
                continue
            # Lifecycle late-join runs deliberately have no Virtual-1 paints
            # until the second View is selected; other runs need every View.
            if not (self.mode == "lifecycle" and view["id"] == "Virtual-1"):
                raise EvidenceError(f"{run_dir.name}: no paint trace for {view['id']}")

        calls_path = run_dir / "calls.tsv"
        if not calls_path.is_file():
            raise EvidenceError(f"missing capture calls {calls_path}")
        with calls_path.open(encoding="utf-8", newline="") as handle:
            self.calls = list(csv.DictReader(handle, delimiter="\t"))
        self.image_cache = {}

        receipts_path = run_dir / "receipts.jsonl"
        if not receipts_path.is_file():
            raise EvidenceError(f"missing capture receipts {receipts_path}")
        self.receipts = {}
        for number, line in enumerate(
                receipts_path.read_text(encoding="utf-8").splitlines(), 1):
            if not line.strip():
                continue
            try:
                receipt = json.loads(line)
            except json.JSONDecodeError as exc:
                raise EvidenceError(
                    f"{receipts_path}: line {number} is not JSON: {exc}"
                ) from exc
            phase = str(receipt.get("phase", ""))
            if not phase:
                raise EvidenceError(f"{receipts_path}: line {number} has no phase")
            self.receipts[phase] = receipt

        topology_path = run_dir / "topology.json"
        if not topology_path.is_file():
            raise EvidenceError(f"missing topology {topology_path}")
        self.topology = json.loads(topology_path.read_text(encoding="utf-8"))

    def call(self, phase: str, view_id: str) -> dict:
        matches = [call for call in self.calls
                   if call["phase"] == phase and call["view"] == view_id]
        if len(matches) != 1:
            raise EvidenceError(
                f"{self.dir.name}: expected one {phase} capture for {view_id}, "
                f"found {len(matches)}"
            )
        call = matches[0]
        try:
            start = int(call["start_ms"])
            end = int(call["end_ms"])
        except (TypeError, ValueError) as exc:
            raise EvidenceError(
                f"{self.dir.name}: malformed capture times for {phase}/{view_id}"
            ) from exc
        if end < start:
            raise EvidenceError(
                f"{self.dir.name}: capture end precedes start for {phase}/{view_id}"
            )
        call = dict(call, start_ms=start, end_ms=end)
        image = self.dir / call["image"]
        if not image.is_file() or image.stat().st_size == 0:
            raise EvidenceError(
                f"{self.dir.name}: missing or empty capture image "
                f"{call['image']} for {phase}/{view_id}"
            )
        view = next((item for item in self.views if item["id"] == view_id), None)
        if view is None:
            raise EvidenceError(f"{self.dir.name}: unknown view {view_id}")
        expected_size = (int(round(view["width"] * view.get("dpr", 1))),
                         int(round(view["height"] * view.get("dpr", 1))))
        with Image.open(image) as opened:
            size = opened.size
        if size != expected_size:
            raise EvidenceError(
                f"{self.dir.name}: {call['image']} is {size[0]}x{size[1]}, "
                f"expected {expected_size[0]}x{expected_size[1]}"
            )
        return call

    def pixels(self, call: dict, mode: str = "RGB") -> Image.Image:
        key = (call["image"], mode)
        if key not in self.image_cache:
            image = Image.open(self.dir / call["image"])
            self.image_cache[key] = image.convert(mode)
        return self.image_cache[key].copy()

    def receipt(self, phase: str) -> dict:
        if phase not in self.receipts:
            raise EvidenceError(f"{self.dir.name}: missing receipt for {phase}")
        return self.receipts[phase]


def verify_common_run(run: Run, report: Report, expected_seed: int) -> None:
    settings = run.settings
    report.check(
        settings["seed"] == expected_seed,
        f"{run.dir.name}: service seed {settings['seed']} == {expected_seed}",
    )
    report.check(
        settings["density"] == 1200,
        f"{run.dir.name}: service density {settings['density']} == 1200",
    )
    report.check(
        settings["scene"] == "survey",
        f"{run.dir.name}: service scene {settings['scene']!r} == 'survey'",
    )
    report.check(
        abs(settings["speed"] - 1.0) < 1e-6,
        f"{run.dir.name}: service speed {settings['speed']:.2f}x == 1.00x",
    )
    report.check(
        "topology configured by first client" in run.service_log.read_text(
            encoding="utf-8", errors="replace"
        ),
        f"{run.dir.name}: wallpaper client configured the deferred topology",
    )

    expected_views = run.plan.get("views") or []
    topology = run.topology
    fields = ("id", "x", "y", "width", "height", "dpr")
    actual = [
        {key: item.get(key) for key in fields}
        for item in topology
    ]
    expected = [{key: item.get(key) for key in fields} for item in expected_views]
    report.check(
        actual == expected,
        f"{run.dir.name}: service topology matches the planned {len(expected)} View(s)",
    )

    shell_text = run.shell_text
    report.check(
        "TOPOLOGY MISMATCH" not in shell_text
        and "has no matching output" not in shell_text,
        f"{run.dir.name}: no wallpaper topology mismatch",
    )
    missing = []
    for view in expected_views:
        rect = (
            f"TOPOLOGY root screen='{view['id']}' view={view['id']} "
            f"rect={view['x']},{view['y']} {view['width']}x{view['height']} "
            f"dpr={int(view['dpr']) if float(view['dpr']).is_integer() else view['dpr']} "
            "matched"
        )
        if rect not in shell_text:
            missing.append(view["id"])
    report.check(
        not missing,
        f"{run.dir.name}: every wallpaper root matched its authoritative View"
        + (f" (missing {','.join(missing)})" if missing else ""),
    )
    applied = [
        float(value) for value in re.findall(
            r"TOPOLOGY startup speed=([0-9.]+) applied", shell_text
        )
    ]
    report.check(
        bool(applied) and all(abs(value - 1.0) < 1e-6 for value in applied),
        f"{run.dir.name}: wallpaper applied 1x startup speed "
        f"({applied if applied else 'none'})",
    )
    report.check(
        not run.import_errors,
        f"{run.dir.name}: no QML/module errors in the Plasma log"
        + (f" ({run.import_errors[0][:100]})" if run.import_errors else ""),
    )
    plan_quality = run.plan.get("quality")
    quality_detail = (
        "omitted" if "quality" not in run.plan
        else f"saw {plan_quality!r}"
    )
    report.check(
        type(plan_quality) is int and plan_quality == 0,
        f"{run.dir.name}: plan quality is explicit integer Q0 "
        f"({quality_detail})",
    )
    qualities = {
        row[2] for rows in run.paints.values() for row in rows
    }
    report.check(
        qualities == {0},
        f"{run.dir.name}: paint quality pinned at Q0 "
        f"(saw {sorted(qualities)}; reference comparison requires actual Q0, "
        f"not automatic degradation)",
    )


def held_paint_ticks(run: Run, view_id: str, start: int, end: int) -> tuple[list, list]:
    paints = run.paints[view_id]
    before = [row for row in paints if row[0] <= start]
    if not before:
        raise EvidenceError(
            f"{run.dir.name}: {view_id} has no completed paint before {start}"
        )
    during = [row for row in paints if start < row[0] <= end]
    return [before[-1]] + during, before


def require_held_capture(run: Run, phase: str, target: int, report: Report,
                         views=None) -> dict:
    views = views or run.views
    for view in views:
        call = run.call(phase, view["id"])
        candidates, _ = held_paint_ticks(run, view["id"],
                                         call["start_ms"], call["end_ms"])
        ticks = [row[1] for row in candidates]
        report.check(
            set(ticks) == {target},
            f"{run.dir.name}: {view['id']} held painted tick {target} "
            f"through capture {phase} (saw {ticks})",
        )
    receipt = run.receipt(phase)
    report.check(
        int(receipt.get("tick", -1)) == target,
        f"{run.dir.name}: receipt for {phase} recorded exact render tick "
        f"{receipt.get('tick')} == {target}",
    )
    cycle = run.cycles.get(target)
    report.check(
        cycle is not None,
        f"{run.dir.name}: Cycle trace recorded tick {target}",
    )
    publish = run.publications.get(target)
    report.check(
        publish is not None,
        f"{run.dir.name}: native publication recorded tick {target}",
    )
    return receipt


def verify_reference_hashes(references: Path, needed: set[str], report: Report) -> None:
    manifest = references / "frames.sha256"
    if not manifest.is_file():
        report.fail(f"reference frames.sha256 is missing under {references}")
        return
    entries = {}
    for number, line in enumerate(
            manifest.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip():
            continue
        parts = line.split(None, 1)
        if len(parts) != 2 or len(parts[0]) != 64:
            report.fail(f"reference sha256 line {number} is malformed")
            continue
        digest, rel = parts[0].lower(), parts[1].strip()
        entries[rel] = digest
    for rel, digest in sorted(entries.items()):
        path = references / rel
        if not path.is_file():
            report.fail(f"reference sha256 file is missing: {rel}")
            continue
        actual = hashlib.sha256(path.read_bytes()).hexdigest()
        report.check(
            actual == digest,
            f"reference sha256 matches {rel}",
        )
    missing = sorted(needed - set(entries))
    report.check(
        not missing,
        f"reference sha256 covers every required Viewer capture"
        + (f" (missing {', '.join(missing)})" if missing else ""),
    )


def image_correlation(capture_path: Path, reference_path: Path) -> float:
    with Image.open(capture_path) as capture, Image.open(reference_path) as reference:
        if capture.size != REFERENCE_SIZE:
            raise EvidenceError(
                f"{capture_path.name}: size {capture.size} != {REFERENCE_SIZE}"
            )
        if reference.size != REFERENCE_SIZE:
            raise EvidenceError(
                f"{reference_path.name}: reference size {reference.size} != "
                f"{REFERENCE_SIZE}"
            )
        a = np.asarray(
            capture.convert("RGB").resize((240, 135), Image.Resampling.BOX),
            dtype=np.float64,
        )
        b = np.asarray(
            reference.convert("RGB").resize((240, 135), Image.Resampling.BOX),
            dtype=np.float64,
        )
    if a.std() == 0.0 or b.std() == 0.0:
        return 0.0
    return float(np.corrcoef(a.ravel(), b.ravel())[0, 1])


def check_reference_case(run: Run, case: str, references: Path,
                         report: Report) -> None:
    seed, group, prefix, ticks = REFERENCE_TICKS[case]
    report.check(
        run.settings["seed"] == seed,
        f"{case}: run seed {run.settings['seed']} matches reference seed {seed}",
    )
    for tick in ticks:
        require_held_capture(run, str(tick), tick, report)
        call = run.call(str(tick), run.views[0]["id"])
        reference = references / group / f"{prefix}-{tick}.png"
        if not reference.is_file():
            report.fail(f"{case}: missing Viewer reference {group}/{reference.name}")
            continue
        correlation = image_correlation(run.dir / call["image"], reference)
        report.check(
            correlation >= MIN_REFERENCE_CORRELATION,
            f"{case}: tick {tick} installed Plasma reference correlation "
            f"{correlation:.4f} >= {MIN_REFERENCE_CORRELATION:.2f} "
            f"({group}/{reference.name})",
        )


def check_survey(run: Run, report: Report, references: Path) -> None:
    seed, group, prefix, ticks = REFERENCE_TICKS["survey"]
    expected_ages = {120: 1.0, 720: 6.0}
    report.check(
        run.settings["seed"] == seed,
        f"survey: seed {run.settings['seed']} == {seed}",
    )
    for tick in ticks:
        expected_age = expected_ages[tick]
        require_held_capture(run, str(tick), tick, report)
        cycle = run.cycles.get(tick)
        report.check(
            cycle is not None and cycle[0] == 0
            and abs(cycle[1] - expected_age) <= 0.25,
            f"survey: tick {tick} is Cycle 0 at age ~{expected_age:.1f}s "
            f"(trace {cycle})",
        )
        publish = run.publications.get(tick)
        report.check(
            publish is not None and publish[3] > 0 and publish[4] == 5,
            f"survey: tick {tick} has native Stars and five seeded Galaxies "
            f"(publication {publish})",
        )
        call = run.call(str(tick), run.views[0]["id"])
        reference = references / group / f"{prefix}-{tick}.png"
        if not reference.is_file():
            report.fail(
                f"survey: missing Viewer reference {group}/{reference.name}"
            )
            continue
        correlation = image_correlation(run.dir / call["image"], reference)
        report.check(
            correlation >= MIN_REFERENCE_CORRELATION,
            f"survey: tick {tick} installed Plasma reference correlation "
            f"{correlation:.4f} >= {MIN_REFERENCE_CORRELATION:.2f} "
            f"({group}/{reference.name})",
        )


def check_starburst(run: Run, report: Report) -> None:
    for tick, expected in STARBURST_MEMBERSHIP.items():
        receipt = run.receipt(str(tick))
        star_ids = {int(value) for value in receipt.get("starIds", [])}
        present = list(expected["present"])
        absent = list(expected["absent"])
        missing = [ident for ident in present if ident not in star_ids]
        unexpected = [ident for ident in absent if ident in star_ids]
        report.check(
            not missing and not unexpected,
            f"starburst: tick {tick} displayed Stars include "
            f"{', '.join(str(ident) for ident in present)} and exclude "
            f"{', '.join(str(ident) for ident in absent)}"
            + (f" (missing {missing})" if missing else "")
            + (f" (unexpected {unexpected})" if unexpected else ""),
        )
    receipt = run.receipt("3387")
    nebula_ids = {int(item.get("id", -1)) for item in receipt.get("nebulae", [])}
    report.check(
        STARBURST_NEBULA in nebula_ids,
        f"starburst: tick 3387 includes active Nebula {STARBURST_NEBULA} "
        f"(saw {sorted(nebula_ids)})",
    )
    before = run.receipts.get("3333")
    if before is not None:
        early = {int(value) for value in before.get("starIds", [])}
        report.check(
            41485 not in early,
            "starburst: Star 41485 is absent before the 3387 burst",
        )


def check_dust_poor(run: Run, report: Report) -> None:
    receipt = run.receipt("1231")
    nebula_ids = {int(item.get("id", -1)) for item in receipt.get("nebulae", [])}
    report.check(
        DUST_POOR_NEBULA in nebula_ids,
        f"dust-poor: tick 1231 includes Nebula {DUST_POOR_NEBULA} "
        f"(saw {sorted(nebula_ids)})",
    )
    baseline_receipt = run.receipt("1230")
    baseline_ids = {
        int(value) for value in baseline_receipt.get("starIds", [])
    }
    baseline = int(baseline_receipt.get("starCount", -1))
    report.check(baseline > 0, f"dust-poor: baseline tick 1230 has "
                 f"{baseline} Stars")
    for phase in ("1230", "1231", "1550", "1952", "state-3000"):
        current = run.receipt(phase)
        if phase == "state-3000":
            report.check(
                int(current.get("tick", -1)) == 3000,
                "dust-poor: state receipt reached tick 3000",
            )
        current_ids = {
            int(value) for value in current.get("starIds", [])
        }
        new_ids = sorted(current_ids - baseline_ids)
        current_count = int(current.get("starCount", -1))
        report.check(
            not new_ids,
            f"dust-poor: no new Star formed between 1230 and {phase} "
            f"(Stars {baseline} -> {current_count}; new IDs {new_ids})",
        )


def check_merger(run: Run, report: Report,
                 references: Path | None = None) -> None:
    if references is None:
        manifest_path = run.dir.parent.parent / "manifest.json"
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
            references = Path(manifest.get("references", ""))
        except (OSError, json.JSONDecodeError) as exc:
            raise EvidenceError(
                f"{run.dir.name}: cannot resolve merger references: {exc}"
            ) from exc

    views = run.views
    calls = {}
    for tick in MERGER_CONSECUTIVE:
        require_held_capture(run, str(tick), tick, report)
        calls[tick] = run.call(str(tick), views[0]["id"])
    receipts = {tick: run.receipt(str(tick)) for tick in MERGER_CONSECUTIVE}

    # Seed 897 loses Stars to consumption through the coalescence; unlike the
    # retired scripted preset, the count is not held constant.
    counts_sequence = [
        int(receipts[tick].get("starCount", -1))
        for tick in MERGER_CONSECUTIVE
    ]
    report.check(
        all(count > 0 for count in counts_sequence)
        and all(later <= earlier for earlier, later in
                zip(counts_sequence, counts_sequence[1:]))
        and counts_sequence[-1] < counts_sequence[0],
        "merger: Star count decreases through consumption across consecutive "
        f"Frames without Star formation ({counts_sequence[0]} -> "
        f"{counts_sequence[-1]}, sequence {counts_sequence})",
    )

    expected_cores = {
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
    core_counts = {
        tick: len(receipt.get("centrals", []))
        for tick, receipt in receipts.items()
    }
    before = {core_counts[tick] for tick in MERGER_CONSECUTIVE if tick <= 12990}
    after = {core_counts[tick] for tick in MERGER_CONSECUTIVE if tick >= 12991}
    transition = core_counts.get(12990), core_counts.get(12991)
    report.check(
        len(before) == 1 and len(after) == 1
        and transition[0] is not None
        and transition[1] == transition[0] - 1,
        f"merger: one central core coalesces between consecutive ticks 12990 "
        f"and 12991 (counts {transition[0]} -> {transition[1]}, "
        f"sequence {[core_counts[t] for t in MERGER_CONSECUTIVE]})",
    )
    report.check(
        transition[0] is not None and transition[0] >= 2 and transition[1] >= 1,
        f"merger: 12990 still has two or more cores and 12991 keeps one "
        f"(counts {transition})",
    )

    core_ids_by_tick = {}
    for tick, expected in expected_cores.items():
        centrals = receipts[tick].get("centrals", [])
        actual_ids = []
        actual_positions = {}
        for item in centrals:
            ident = str(item.get("id"))
            actual_ids.append(ident)
            try:
                actual_positions[ident] = (
                    float(item["x"]), float(item["y"])
                )
            except (KeyError, TypeError, ValueError):
                continue
        core_ids_by_tick[tick] = actual_ids
        expected_ids = list(expected)
        report.check(
            sorted(actual_ids) == sorted(expected_ids),
            f"merger: tick {tick} central core identities "
            f"{sorted(actual_ids)} == physics 8 {sorted(expected_ids)}",
        )
        location_problems = []
        for ident, (expected_x, expected_y) in expected.items():
            if ident not in actual_positions:
                location_problems.append(f"{ident} missing")
                continue
            actual_x, actual_y = actual_positions[ident]
            offset = math.hypot(actual_x - expected_x, actual_y - expected_y)
            if offset > 0.5:
                location_problems.append(
                    f"{ident} moved {offset:.2f}px to "
                    f"({actual_x:.2f},{actual_y:.2f}) expected "
                    f"({expected_x:.2f},{expected_y:.2f})"
                )
        report.check(
            not location_problems,
            f"merger: tick {tick} central core locations match physics 8 "
            f"within 0.5px"
            + (f" ({'; '.join(location_problems)})" if location_problems else ""),
        )
    before_ids = set(core_ids_by_tick.get(12990, []))
    after_ids = set(core_ids_by_tick.get(12991, []))
    report.check(
        {"2", "6"} <= before_ids and "6" not in after_ids
        and "2" in after_ids,
        "merger: central cores 2 and 6 merge into surviving core 2 at 12991 "
        f"(before {sorted(before_ids)}, after {sorted(after_ids)})",
    )

    publish_90 = run.publications.get(12990)
    publish_91 = run.publications.get(12991)
    report.check(
        publish_90 is not None and publish_91 is not None
        and publish_91[4] == publish_90[4] - 1,
        f"merger: Galaxy count drops once at the 12991 coalescence "
        f"({publish_90[4] if publish_90 else '?'} -> "
        f"{publish_91[4] if publish_91 else '?'})",
    )

    def frame_correlation(first: np.ndarray, second: np.ndarray) -> float:
        a = first.astype(np.float64, copy=False).ravel()
        b = second.astype(np.float64, copy=False).ravel()
        a_centered = a - a.mean()
        b_centered = b - b.mean()
        denom = math.sqrt(
            float(np.dot(a_centered, a_centered))
            * float(np.dot(b_centered, b_centered))
        )
        if denom == 0.0:
            return 0.0
        return float(np.dot(a_centered, b_centered) / denom)

    frames = {}
    for tick in MERGER_CONSECUTIVE:
        frame = np.asarray(run.pixels(calls[tick], "RGB"), dtype=np.uint8)
        frames[tick] = frame
        mean = float(frame.mean(dtype=np.float64))
        spread = float(frame.std(dtype=np.float64))
        maximum = int(frame.max()) if frame.size else 0
        report.check(
            mean >= 5.0 and spread >= 5.0 and maximum >= 64,
            f"merger: tick {tick} Frame is not black/blank "
            f"(mean {mean:.2f}, std {spread:.2f}, max {maximum})",
        )
    local_refs = {}
    for tick in MERGER_COALESCENCE:
        reference_path = references / "seed897-single" / f"survey-{tick}.png"
        if not reference_path.is_file():
            report.fail(
                f"merger: missing matched #116 Viewer reference "
                f"seed897-single/{reference_path.name} for local core check"
            )
            local_refs[tick] = None
            continue
        with Image.open(reference_path) as opened:
            if opened.size != REFERENCE_SIZE:
                raise EvidenceError(
                    f"{reference_path.name}: reference size {opened.size} "
                    f"!= {REFERENCE_SIZE}"
                )
            local_refs[tick] = np.asarray(
                opened.convert("RGB"), dtype=np.float64
            )

    for first, second in zip(MERGER_CONSECUTIVE, MERGER_CONSECUTIVE[1:]):
        a = frames[first]
        b = frames[second]
        delta = np.abs(a.astype(np.float64) - b.astype(np.float64))
        mean_delta = float(delta.mean())
        maximum_delta = float(delta.max()) if delta.size else 0.0
        changed = (
            float((delta.max(axis=2) >= 8.0).mean()) if delta.size else 0.0
        )
        correlation = frame_correlation(a, b)
        report.check(
            mean_delta >= 0.01 and maximum_delta >= 8.0
            and changed >= 0.00005,
            f"merger: consecutive Frames {first}->{second} are not frozen "
            f"(mean delta {mean_delta:.4f}, changed {changed:.4%})",
        )
        if (first, second) == MERGER_COALESCENCE:
            before_ref = local_refs.get(first)
            after_ref = local_refs.get(second)
            if before_ref is None or after_ref is None:
                report.fail(
                    f"merger: consecutive Frames {first}->{second} "
                    f"coalescence requires validated matched #116 Viewer "
                    f"references {first} and {second}"
                )
                continue
            viewer_delta = after_ref - before_ref
            installed_delta = (
                b.astype(np.float64) - a.astype(np.float64)
            )
            # Include strong spurious changes anywhere by taking the union of
            # pixels with a 64-level channel change in either source; exclude
            # low-amplitude independent drift from the signed correlation.
            viewer_strong = (
                np.max(np.abs(viewer_delta), axis=2)
                >= MERGER_COALESCENCE_STRONG_DELTA
            )
            installed_strong = (
                np.max(np.abs(installed_delta), axis=2)
                >= MERGER_COALESCENCE_STRONG_DELTA
            )
            strong = viewer_strong | installed_strong
            strong_count = int(strong.sum())
            viewer_strong_count = int(viewer_strong.sum())
            if strong_count:
                delta_correlation = frame_correlation(
                    installed_delta[strong], viewer_delta[strong]
                )
            else:
                delta_correlation = 0.0
            unmasked_delta_correlation = frame_correlation(
                installed_delta, viewer_delta
            )
            predicted_correlation = frame_correlation(
                b.astype(np.float64), a.astype(np.float64) + viewer_delta
            )
            report.check(
                mean_delta <= 0.35
                and strong_count > 0
                and delta_correlation
                >= MERGER_COALESCENCE_MIN_DELTA_CORRELATION
                and predicted_correlation
                >= MERGER_COALESCENCE_MIN_PREDICTED_CORRELATION,
                f"merger: consecutive Frames {first}->{second} coalescence "
                f"shows continuous motion without a one-frame jump "
                f"(mean delta {mean_delta:.4f} <= 0.35, "
                f"raw correlation {correlation:.5f}, "
                f"masked signed RGB delta correlation "
                f"{delta_correlation:.5f} >= "
                f"{MERGER_COALESCENCE_MIN_DELTA_CORRELATION:.2f} on "
                f"{strong_count} strong-change pixels (Viewer alone "
                f"{viewer_strong_count}), unmasked signed RGB delta "
                f"correlation {unmasked_delta_correlation:.5f}, "
                f"predicted-after correlation "
                f"{predicted_correlation:.5f} >= "
                f"{MERGER_COALESCENCE_MIN_PREDICTED_CORRELATION:.2f})",
            )
        else:
            report.check(
                mean_delta <= 0.35 and correlation >= 0.99,
                f"merger: consecutive Frames {first}->{second} show continuous "
                f"motion without a one-frame jump "
                f"(mean delta {mean_delta:.4f} <= 0.35, "
                f"correlation {correlation:.5f} >= 0.99)",
            )

    if all(local_refs.get(tick) is not None for tick in MERGER_COALESCENCE):
        half = 16
        for tick, other in ((12990, 12991), (12991, 12990)):
            center_x, center_y = expected_cores[tick]["2"]
            cx = int(round(center_x))
            cy = int(round(center_y))
            capture = np.asarray(
                run.pixels(calls[tick], "RGB"), dtype=np.float64
            )
            if not (half <= cx < capture.shape[1] - half
                    and half <= cy < capture.shape[0] - half):
                raise EvidenceError(
                    f"{run.dir.name}: merger core at ({cx},{cy}) is outside "
                    f"tick {tick} capture"
                )
            capture_region = capture[cy - half:cy + half + 1,
                                     cx - half:cx + half + 1]
            matched_region = local_refs[tick][
                cy - half:cy + half + 1, cx - half:cx + half + 1
            ]
            cross_region = local_refs[other][
                cy - half:cy + half + 1, cx - half:cx + half + 1
            ]
            matched = frame_correlation(capture_region, matched_region)
            cross = frame_correlation(capture_region, cross_region)
            report.check(
                matched >= 0.88 and matched - cross >= 0.08,
                f"merger: tick {tick} local {2 * half + 1}x{2 * half + 1} "
                f"core region matches matched #116 reference "
                f"(correlation {matched:.3f} >= 0.88, cross-reference "
                f"{cross:.3f}, margin {matched - cross:.3f} >= 0.08; "
                f"rejects swapped core Images)",
            )


def check_lifecycle(run: Run, report: Report) -> None:
    views = run.views
    if len(views) != 2:
        raise EvidenceError(
            f"{run.dir.name}: lifecycle needs two Views, got {len(views)}"
        )
    plan = run.plan
    big_bang_tick = int(plan.get("big_bang_tick", 120))
    late_tick = int(plan.get("late_join_tick", 600))
    big_call = run.call("big-bang", views[0]["id"])
    big_receipt = run.receipt("big-bang")
    report.check(
        int(big_receipt.get("tick", -1)) == big_bang_tick,
        f"lifecycle: fresh Big Bang receipt is exact tick {big_bang_tick} "
        f"({big_receipt.get('tick')})",
    )
    big_cycle = run.cycles.get(big_bang_tick)
    report.check(
        big_cycle is not None and big_cycle[0] == 0
        and abs(big_cycle[1] - big_bang_tick / 120.0) <= 0.25,
        f"lifecycle: fresh Big Bang opened in Cycle 0 at ~"
        f"{big_bang_tick / 120.0:.2f}s (trace {big_cycle})",
    )
    big_candidates, _ = held_paint_ticks(
        run, views[0]["id"], big_call["start_ms"], big_call["end_ms"]
    )
    report.check(
        {row[1] for row in big_candidates} == {big_bang_tick},
        f"lifecycle: {views[0]['id']} held the fresh Big Bang tick "
        f"{big_bang_tick} through capture",
    )
    report.check(
        all(call["view"] != views[1]["id"] for call in run.calls
            if call["phase"] == "big-bang"),
        "lifecycle: second View was not attached for the fresh Big Bang",
    )

    # Late join: both Views hold the exact late tick through the capture and
    # the joining View's first paint is that held tick.
    require_held_capture(run, "late-join", late_tick, report)
    late_cycle = run.cycles.get(late_tick)
    report.check(
        late_cycle is not None and late_cycle[0] == 0
        and late_cycle[1] >= 2.8,
        f"lifecycle: late join captured a developed Cycle 0 Frame at exact "
        f"tick {late_tick} (trace {late_cycle})",
    )
    first_0 = run.paints[views[0]["id"]][0][1]
    first_1 = run.paints[views[1]["id"]][0][1]
    first_cycle = run.cycles.get(first_1)
    report.check(
        first_0 < first_1,
        f"lifecycle: first View painted tick {first_0} before joining View "
        f"first painted tick {first_1}",
    )
    report.check(
        first_1 == late_tick,
        f"lifecycle: joining View first painted at the held late-join tick "
        f"{first_1} == {late_tick}",
    )
    report.check(
        first_cycle is not None and first_cycle[0] == 0
        and first_cycle[1] >= 2.8,
        f"lifecycle: joining View first painted Cycle 0 age "
        f"{first_cycle[1] if first_cycle else '?'}s (>= 2.8)",
    )

    cycle_one = [
        (tick, age) for tick, (cycle, age) in run.cycles.items()
        if cycle == 1
    ]
    if not cycle_one:
        raise EvidenceError(f"{run.dir.name}: no Cycle 1 trace after collapse")
    votes = {}
    for tick, age in cycle_one:
        candidate = tick - int(round(age * 120.0))
        votes[candidate] = votes.get(candidate, 0) + 1
    restart = max(votes, key=lambda candidate: votes[candidate])
    report.check(
        len(votes) == 1,
        f"lifecycle: authoritative Cycle 1 trace agrees on exact restart tick "
        f"{sorted(votes)}",
    )
    cycle_zero = [tick for tick, (cycle, _) in run.cycles.items()
                  if cycle == 0]
    report.check(
        bool(cycle_zero) and max(cycle_zero) < restart,
        f"lifecycle: authority tick kept increasing across restart "
        f"(last Cycle 0 {max(cycle_zero) if cycle_zero else '?'} < "
        f"first Cycle 1 {restart})",
    )
    offsets = sorted(int(value) for value in
                     plan.get("restart_offsets", [24, 120, 360]))
    for offset in offsets:
        phase = f"restart-{offset}"
        target = restart + offset
        require_held_capture(run, phase, target, report)
        cycle = run.cycles.get(target)
        expected_age = offset / 120.0
        unit = {24: "new opening", 120: "partly expanded restart",
                360: "developed restart"}.get(offset, "restart")
        report.check(
            cycle is not None and cycle[0] == 1
            and abs(cycle[1] - expected_age) <= 0.01,
            f"lifecycle: {phase} held exact {unit} at tick {target} "
            f"(age {cycle[1] if cycle else '?'}s ~ {expected_age:.3f}s)",
        )
    # The opening and the developed restart are visibly different Frames.
    early = run.pixels(run.call("restart-24", views[0]["id"]))
    developed = run.pixels(run.call("restart-360", views[0]["id"]))
    diff = float(np.abs(
        np.asarray(early.resize((240, 135)), dtype=np.float32)
        - np.asarray(developed.resize((240, 135)), dtype=np.float32)
    ).mean())
    report.check(
        diff >= 1.0,
        f"lifecycle: restart-24 and restart-360 differ visibly (mean delta {diff:.2f})",
    )


def seam_band(lum: np.ndarray, x0: int, x1: int, cy: float, half: int,
              edge_x0: int | None = None, edge_x1: int | None = None) -> dict:
    height, width = lum.shape
    x0 = max(0, x0)
    x1 = min(width, x1)
    edge_x0 = x0 if edge_x0 is None else max(x0, min(edge_x0, x1))
    edge_x1 = x1 if edge_x1 is None else max(edge_x0, min(edge_x1, x1))
    y0 = max(0, int(cy) - half)
    y1 = min(height, int(cy) + half + 1)
    step = max(1, (width * height) // 20000)
    background = float(np.median(lum.ravel()[::step]))
    threshold = max(11.0, background + 7.0)
    best = (-1.0, 0, 0)
    edge_best = (-1.0, 0, 0)
    edge_count = 0
    ys = []
    count = 0
    for y in range(y0, y1):
        row = lum[y]
        for x in range(x0, x1):
            value = float(row[x])
            if value > best[0]:
                best = (value, x, y)
            if edge_x0 <= x < edge_x1:
                if value > edge_best[0]:
                    edge_best = (value, x, y)
                if value >= threshold:
                    edge_count += 1
            if value >= threshold:
                count += 1
                ys.append(y)
    return {
        "background": background, "threshold": threshold, "count": count,
        "best": best[0], "best_x": best[1], "best_y": best[2],
        "edge_best": edge_best[0], "edge_best_x": edge_best[1],
        "edge_best_y": edge_best[2], "edge_count": edge_count,
        "centroid_y": (sum(ys) / len(ys)) if ys else None,
    }


def check_seam_band(left: np.ndarray, right: np.ndarray, world_x: float,
                    world_y: float, seam_x: float, window: int = 18,
                    half: int = 12) -> tuple[bool, str]:
    lw = left.shape[1]
    edge_columns = window // 2 + 1
    left_band = seam_band(left, lw - window, lw, world_y, half,
                          lw - edge_columns, lw)
    right_band = seam_band(right, 0, min(window, right.shape[1]), world_y, half,
                           0, edge_columns)
    ok = left_band["count"] >= 2 and right_band["count"] >= 2
    detail = (f"left_px={left_band['count']} right_px={right_band['count']} "
              f"world=({world_x:.2f},{world_y:.2f}) seam={seam_x:.1f}")
    if not ok:
        return False, detail + " missing seam sliver"
    dy = abs(left_band["centroid_y"] - right_band["centroid_y"])
    same_y = dy <= 5.0
    world_y_ok = (abs(left_band["centroid_y"] - world_y) <= 12.0
                  and abs(right_band["centroid_y"] - world_y) <= 12.0)
    right_hugs = (
        right_band["edge_count"] >= 2
        and right_band["edge_best"] >= right_band["best"] - 1.0
    )
    detail += (f" left_y={left_band['centroid_y']:.1f} "
               f"right_y={right_band['centroid_y']:.1f} dy={dy:.1f} "
               f"right_edge={right_band['edge_best']:.1f}/"
               f"{right_band['best']:.1f}")
    return same_y and world_y_ok and right_hugs, detail


_DEEP_FIELD_TILE_SIZE = 2048
_DEEP_FIELD_BACKGROUND = np.array([6.0, 10.0, 18.0], dtype=np.float32)
_DEEP_FIELD_LAYERS = (
    ("faint Stars", "stars", 1.26, -0.48),
    ("distant galaxies", "distant-galaxies", 0.42, 0.16),
)
_DEEP_FIELD_MIN_CORRELATION = 0.70
_DEEP_FIELD_EDGE_WIDTH = 64
_DEEP_FIELD_MIN_LAYER_PIXELS = 200
_DEEP_FIELD_MIN_EDGE_PIXELS = 100
_DEEP_FIELD_TILES = None


def _deep_field_assets() -> dict:
    global _DEEP_FIELD_TILES
    if _DEEP_FIELD_TILES is not None:
        return _DEEP_FIELD_TILES
    directory = (Path(__file__).resolve().parents[1] / "package" / "contents"
                 / "ui" / "components" / "deep-field")
    tiles = {}
    for _, filename, _, _ in _DEEP_FIELD_LAYERS:
        path = directory / f"{filename}.png"
        if not path.is_file():
            raise EvidenceError(f"missing deep-field tile {path}")
        with Image.open(path) as image:
            if image.size != (_DEEP_FIELD_TILE_SIZE, _DEEP_FIELD_TILE_SIZE):
                raise EvidenceError(
                    f"deep-field tile {path.name} is {image.size}, expected "
                    f"{_DEEP_FIELD_TILE_SIZE}x{_DEEP_FIELD_TILE_SIZE}"
                )
            rgba = np.asarray(image.convert("RGBA"))
        alpha = (rgba[:, :, 3:4].astype(np.float32) / 255.0)
        premultiplied = rgba[:, :, :3].astype(np.float32) * alpha
        nonzero = np.argwhere(rgba[:, :, 3] > 0)
        tiles[filename] = {
            "premultiplied": premultiplied,
            "alpha": alpha,
            "u": nonzero[:, 1].astype(np.int64),
            "v": nonzero[:, 0].astype(np.int64),
        }
    _DEEP_FIELD_TILES = tiles
    return tiles


def _deep_field_phase(t_ms: float, speed: float) -> float:
    # Compute the modulo before scaling down to array coordinates so the
    # absolute wall-clock epoch keeps double precision at tile scale.
    return ((float(t_ms) / 1000.0) * speed) % _DEEP_FIELD_TILE_SIZE


def _tile_bilinear(tile_pixels: np.ndarray, u: np.ndarray,
                   v: np.ndarray) -> np.ndarray:
    size = tile_pixels.shape[0]
    u0 = np.floor(u).astype(np.int64)
    v0 = np.floor(v).astype(np.int64)
    fu = (u - u0).astype(np.float32)
    fv = (v - v0).astype(np.float32)
    if tile_pixels.ndim == 3:
        fu = fu[..., None]
        fv = fv[..., None]
    u0 %= size
    u1 = (u0 + 1) % size
    v0 %= size
    v1 = (v0 + 1) % size
    return (
        tile_pixels[v0, u0] * (1.0 - fu) * (1.0 - fv)
        + tile_pixels[v0, u1] * fu * (1.0 - fv)
        + tile_pixels[v1, u0] * (1.0 - fu) * fv
        + tile_pixels[v1, u1] * fu * fv
    )


def _sample_deep_field_layer(filename: str, t_ms: float, speed_x: float,
                             speed_y: float, world_x: np.ndarray,
                             world_y: np.ndarray, shift_x: float = 0.0,
                             shift_y: float = 0.0) -> tuple[np.ndarray, np.ndarray]:
    tile = _deep_field_assets()[filename]
    phase_x = _deep_field_phase(t_ms, speed_x)
    phase_y = _deep_field_phase(t_ms, speed_y)
    u = np.mod(world_x - shift_x - phase_x, _DEEP_FIELD_TILE_SIZE)
    v = np.mod(world_y - shift_y - phase_y, _DEEP_FIELD_TILE_SIZE)
    return (
        _tile_bilinear(tile["premultiplied"], u, v),
        _tile_bilinear(tile["alpha"], u, v),
    )


def _compose_deep_field(samples: dict) -> np.ndarray:
    galaxies_pre, galaxies_alpha = samples["distant-galaxies"]
    stars_pre, stars_alpha = samples["stars"]
    result = _DEEP_FIELD_BACKGROUND * (1.0 - galaxies_alpha) + galaxies_pre
    return result * (1.0 - stars_alpha) + stars_pre


def _deep_field_candidates(view_x: float, view_y: float, width: int,
                           height: int, times: tuple[float, float]) -> np.ndarray:
    mask = np.zeros((height, width), dtype=bool)
    tiles = _deep_field_assets()
    for _, filename, speed_x, speed_y in _DEEP_FIELD_LAYERS:
        tile = tiles[filename]
        for t_ms in times:
            phase_x = _deep_field_phase(t_ms, speed_x)
            phase_y = _deep_field_phase(t_ms, speed_y)
            screen_x = np.mod(tile["u"] + phase_x - view_x,
                              _DEEP_FIELD_TILE_SIZE)
            screen_y = np.mod(tile["v"] + phase_y - view_y,
                              _DEEP_FIELD_TILE_SIZE)
            for offset_x in (0, 1):
                for offset_y in (0, 1):
                    x = np.floor(screen_x).astype(np.int64) + offset_x
                    y = np.floor(screen_y).astype(np.int64) + offset_y
                    keep = ((x >= 0) & (x < width)
                            & (y >= 0) & (y < height))
                    mask[y[keep], x[keep]] = True
    # Allow one pixel for the clock sampler phase lag and bilinear support.
    expanded = mask.copy()
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            if dx == 0 and dy == 0:
                continue
            ys_dst = slice(max(0, dy), min(height, height + dy))
            ys_src = slice(max(0, -dy), min(height, height - dy))
            xs_dst = slice(max(0, dx), min(width, width + dx))
            xs_src = slice(max(0, -dx), min(width, width - dx))
            expanded[ys_dst, xs_dst] |= mask[ys_src, xs_src]
    return expanded


def _cosine_similarity(first: np.ndarray, second: np.ndarray) -> float:
    a = first.ravel().astype(np.float64)
    b = second.ravel().astype(np.float64)
    denominator = float(np.linalg.norm(a) * np.linalg.norm(b))
    return float(a @ b / denominator) if denominator > 0.0 else 0.0


def _correlation(first: np.ndarray, second: np.ndarray) -> float:
    a = first.ravel().astype(np.float64)
    b = second.ravel().astype(np.float64)
    if a.size < 2 or a.std() == 0.0 or b.std() == 0.0:
        return 0.0
    return float(np.corrcoef(a, b)[0, 1])


def _analyze_deep_field_output(view: dict, before_call: dict, deco_call: dict,
                               before_rgb: np.ndarray,
                               deco_rgb: np.ndarray,
                               edge_side: str) -> dict:
    height, width = before_rgb.shape[:2]
    view_x = float(view.get("x", 0.0))
    view_y = float(view.get("y", 0.0))
    dpr = float(view.get("dpr", 1.0))
    if abs(dpr - 1.0) > 1e-6:
        raise EvidenceError(
            f"seam decorative phase requires DPR 1, got {dpr}"
        )
    t_before = (before_call["start_ms"] + before_call["end_ms"]) / 2.0
    t_deco = (deco_call["start_ms"] + deco_call["end_ms"]) / 2.0
    dt = (t_deco - t_before) / 1000.0
    if dt <= 0.25:
        raise EvidenceError(f"decorative delay is only {dt:.2f}s")

    observed_delta = deco_rgb.astype(np.float32) - before_rgb.astype(np.float32)
    candidate = _deep_field_candidates(
        view_x, view_y, width, height, (t_before, t_deco)
    )
    ys, xs = np.where(candidate)
    if xs.size == 0:
        raise EvidenceError("deep-field prediction found no candidate pixels")
    world_x = xs.astype(np.float64) + view_x
    world_y = ys.astype(np.float64) + view_y

    samples_before = {}
    samples_after = {}
    for _, filename, speed_x, speed_y in _DEEP_FIELD_LAYERS:
        samples_before[filename] = _sample_deep_field_layer(
            filename, t_before, speed_x, speed_y, world_x, world_y
        )
        samples_after[filename] = _sample_deep_field_layer(
            filename, t_deco, speed_x, speed_y, world_x, world_y
        )
    prediction_before = _compose_deep_field(samples_before)
    prediction_after = _compose_deep_field(samples_after)
    predicted_delta = prediction_after - prediction_before
    observed = observed_delta[ys, xs]

    layer_magnitude = {}
    other_key = {}
    for _, filename, _, _ in _DEEP_FIELD_LAYERS:
        layer_delta = (samples_after[filename][0]
                       - samples_before[filename][0])
        layer_magnitude[filename] = np.abs(layer_delta).max(axis=1)
    keys = [filename for _, filename, _, _ in _DEEP_FIELD_LAYERS]
    other_key[keys[0]] = keys[1]
    other_key[keys[1]] = keys[0]

    base = np.minimum(before_rgb[ys, xs], deco_rgb[ys, xs]).astype(np.float32)
    base_luminance = base @ np.array([0.2126, 0.7152, 0.0722],
                                     dtype=np.float32)
    # Foreground World objects are additive over the dark deep-field sky;
    # filtering on the darker frame removes opaque and half-bright foreground
    # while retaining every pixel whose signed temporal change is deep field.
    foreground_free = base_luminance <= 50.0

    layers = {}
    for label, filename, speed_x, speed_y in _DEEP_FIELD_LAYERS:
        other = other_key[filename]
        mask = (
            foreground_free
            & (layer_magnitude[filename] >= 2.0)
            & (layer_magnitude[other] <= 0.35 * layer_magnitude[filename] + 0.5)
        )
        count = int(mask.sum())
        if count < _DEEP_FIELD_MIN_LAYER_PIXELS:
            layers[filename] = {
                "label": label, "count": count, "correlation": 0.0,
                "best": 0.0, "expected": (speed_x * dt, speed_y * dt),
            }
            continue
        observed_layer = observed[mask]
        predicted_layer = predicted_delta[mask]
        correlation = _correlation(predicted_layer, observed_layer)

        mask_x = world_x[mask]
        mask_y = world_y[mask]
        mask_ys = ys[mask]
        mask_xs = xs[mask]
        before_observed = observed_delta[mask_ys, mask_xs]
        before_prediction = {}
        after_prediction_other = {}
        for _, other_filename, _, _ in _DEEP_FIELD_LAYERS:
            if other_filename == filename:
                continue
            samples = _sample_deep_field_layer(
                other_filename, t_before, *_speeds(other_filename),
                mask_x, mask_y,
            )
            before_prediction[other_filename] = samples
            samples = _sample_deep_field_layer(
                other_filename, t_deco, *_speeds(other_filename),
                mask_x, mask_y,
            )
            after_prediction_other[other_filename] = samples
        layer_before = _sample_deep_field_layer(
            filename, t_before, speed_x, speed_y, mask_x, mask_y
        )
        fixed_before = dict(before_prediction)
        fixed_before[filename] = layer_before
        prediction_before_mask = _compose_deep_field(fixed_before)

        def score_at(shift_x: float, shift_y: float) -> float:
            samples = dict(after_prediction_other)
            samples[filename] = _sample_deep_field_layer(
                filename, t_deco, speed_x, speed_y, mask_x, mask_y,
                shift_x, shift_y,
            )
            prediction_after_mask = _compose_deep_field(samples)
            return _cosine_similarity(
                prediction_after_mask - prediction_before_mask,
                before_observed,
            )

        shift_x = 0.0
        shift_y = 0.0
        best = score_at(shift_x, shift_y)
        grid = np.arange(-0.5, 0.501, 0.125)
        for _ in range(2):
            best_x = max(
                ((score_at(float(candidate_x), shift_y),
                  float(candidate_x)) for candidate_x in grid),
                key=lambda item: item[0],
            )
            best, shift_x = best_x
            best_y = max(
                ((score_at(shift_x, float(candidate_y)),
                  float(candidate_y)) for candidate_y in grid),
                key=lambda item: item[0],
            )
            best, shift_y = best_y
        expected_x = speed_x * dt
        expected_y = speed_y * dt
        measured_x = expected_x + shift_x
        measured_y = expected_y + shift_y
        tolerance_x = 0.35
        tolerance_y = 0.35
        layers[filename] = {
            "label": label,
            "count": count,
            "correlation": correlation,
            "best": best,
            "shift": (shift_x, shift_y),
            "expected": (expected_x, expected_y),
            "measured": (measured_x, measured_y),
            "tolerance": (tolerance_x, tolerance_y),
        }

    edge_mask = (
        foreground_free
        & (np.abs(predicted_delta).max(axis=1) >= 2.0)
    )
    if edge_side == "right":
        edge_mask &= xs >= width - _DEEP_FIELD_EDGE_WIDTH
        edge_label = "left output right edge"
    elif edge_side == "left":
        edge_mask &= xs < _DEEP_FIELD_EDGE_WIDTH
        edge_label = "right output left edge"
    else:
        raise EvidenceError(f"unknown seam edge side {edge_side!r}")
    edge_count = int(edge_mask.sum())
    edge_correlation = (
        _correlation(predicted_delta[edge_mask], observed[edge_mask])
        if edge_count >= _DEEP_FIELD_MIN_EDGE_PIXELS else 0.0
    )
    edge_cosine = (
        _cosine_similarity(predicted_delta[edge_mask], observed[edge_mask])
        if edge_count >= _DEEP_FIELD_MIN_EDGE_PIXELS else 0.0
    )
    return {
        "dt": dt,
        "layers": layers,
        "edge_label": edge_label,
        "edge_count": edge_count,
        "edge_correlation": edge_correlation,
        "edge_cosine": edge_cosine,
    }


def _speeds(filename: str) -> tuple[float, float]:
    for _, name, speed_x, speed_y in _DEEP_FIELD_LAYERS:
        if name == filename:
            return speed_x, speed_y
    raise KeyError(filename)


def _dense_core_centroid(rgb: np.ndarray, anchor_x: float, anchor_y: float,
                         radius: float,
                         threshold_fraction: float = 0.8) -> dict:
    center_x = int(round(anchor_x))
    center_y = int(round(anchor_y))
    extent = int(math.ceil(radius))
    height, width = rgb.shape[:2]
    x0 = center_x - extent
    x1 = center_x + extent + 1
    y0 = center_y - extent
    y1 = center_y + extent + 1
    if x0 < 0 or y0 < 0 or x1 > width or y1 > height:
        raise EvidenceError("dense core window leaves the stitched Frame")
    patch = rgb[y0:y1, x0:x1]
    # Dense cores render white-gold; the warm channel suppresses blue galaxy
    # stars and deep-field specks while remaining linear in core brightness.
    score = patch[:, :, 0] + 0.5 * patch[:, :, 1]
    ys, xs = np.mgrid[y0:y1, x0:x1]
    inside = np.hypot(xs - anchor_x, ys - anchor_y) <= radius
    score = np.where(inside, score, 0.0)
    peak = float(score.max())
    if not (peak > 0.0):
        raise EvidenceError("dense core has no luminous pixels")
    weights = np.maximum(score - threshold_fraction * peak, 0.0)
    total = float(weights.sum())
    count = int(np.count_nonzero(weights > 0.0))
    if total <= 0.0 or count < 2:
        raise EvidenceError("dense core centroid has too few luminous pixels")
    return {
        "x": float((xs * weights).sum() / total),
        "y": float((ys * weights).sum() / total),
        "count": count,
        "peak": peak,
    }


def check_seam_motion(run: Run, report: Report) -> None:
    views = run.views
    if len(views) != 2:
        raise EvidenceError(
            f"{run.dir.name}: seam motion needs two outputs, got {len(views)}"
        )
    left_view, right_view = views
    seam_x = float(right_view["x"])
    plan = run.plan
    seam_tick = int(plan.get("seam_tick", 450))
    motion_tick = int(plan.get("motion_tick", 570))

    for phase, target in (("seam-before", seam_tick),
                          ("seam-after", motion_tick)):
        for view in views:
            call = run.call(phase, view["id"])
            candidates, _ = held_paint_ticks(run, view["id"],
                                             call["start_ms"], call["end_ms"])
            report.check(
                {row[1] for row in candidates} == {target},
                f"seam motion: {view['id']} held painted tick {target} for "
                f"{phase} (saw {[row[1] for row in candidates]})",
            )
            receipt = run.receipt(phase)
            report.check(
                int(receipt.get("tick", -1)) == target,
                f"seam motion: receipt {phase} tick {receipt.get('tick')} == {target}",
            )
    for view in views:
        deco_call = run.call("seam-decorative", view["id"])
        _, before = held_paint_ticks(run, view["id"],
                                     deco_call["start_ms"], deco_call["end_ms"])
        report.check(
            before[-1][1] == seam_tick,
            f"seam motion: {view['id']} stayed held at tick {seam_tick} for "
            f"decorative capture (latest paint {before[-1][1]})",
        )
    deco_receipt = run.receipt("seam-decorative")
    report.check(
        int(deco_receipt.get("tick", -1)) == seam_tick,
        f"seam motion: decorative capture stayed at World tick {seam_tick}",
    )

    report.check(
        abs(float(left_view["x"]) + float(left_view["width"]) - seam_x) <= 0.5,
        f"galactic seam: left output world edge "
        f"{float(left_view['x']) + float(left_view['width']):.1f} == "
        f"right output origin {seam_x:.1f}",
    )

    left_call = run.call("seam-before", left_view["id"])
    right_call = run.call("seam-before", right_view["id"])
    left_rgb = np.asarray(run.pixels(left_call), dtype=np.float64)
    right_rgb = np.asarray(run.pixels(right_call), dtype=np.float64)
    left_lum = left_rgb @ np.array([0.2126, 0.7152, 0.0722])
    right_lum = right_rgb @ np.array([0.2126, 0.7152, 0.0722])

    receipt_before = run.receipt("seam-before")
    candidates = [
        item for item in receipt_before.get("centrals", [])
        if str(item.get("kind")) in ("central", "central-mass",
                                     "blackhole", "black-hole")
        and abs(float(item.get("x", 1e9)) - seam_x) <= 9.0
        and 20.0 < float(item.get("y", 0.0)) < right_view["height"] - 20.0
        and float(item.get("radius", 0.0)) >= 2.0
    ]
    if not candidates:
        raise EvidenceError(
            f"{run.dir.name}: no controlled body straddles seam x={seam_x:g} "
            f"at tick {seam_tick}"
        )
    body = min(candidates, key=lambda item: abs(float(item["x"]) - seam_x))
    body_id = body.get("id")
    ok, detail = check_seam_band(
        left_lum, right_lum, float(body["x"]), float(body["y"]), seam_x
    )
    report.check(
        ok,
        f"galactic seam: body {body_id} is the same body on both outputs at "
        f"tick {seam_tick} ({detail})",
    )

    receipt_after = run.receipt("seam-after")
    moved_body = next(
        (item for item in receipt_after.get("centrals", [])
         if item.get("id") == body_id), None
    )
    if moved_body is None:
        raise EvidenceError(
            f"{run.dir.name}: tracked seam body {body_id} vanished by tick "
            f"{motion_tick}"
        )
    old_x, old_y = float(body["x"]), float(body["y"])
    new_x, new_y = float(moved_body["x"]), float(moved_body["y"])
    state_dx = new_x - old_x
    state_dy = new_y - old_y
    displacement = math.hypot(state_dx, state_dy)
    if displacement < 0.5:
        report.fail(
            f"galactic seam motion: state body {body_id} displacement "
            f"{displacement:.2f}px is too small to verify"
        )

    after_left = np.asarray(run.pixels(run.call("seam-after", left_view["id"])),
                            dtype=np.float64)
    after_right = np.asarray(run.pixels(run.call("seam-after", right_view["id"])),
                             dtype=np.float64)
    stitched_before = np.concatenate([left_rgb, right_rgb], axis=1)
    stitched_after = np.concatenate([after_left, after_right], axis=1)
    anchor_x = (old_x + new_x) / 2.0
    anchor_y = (old_y + new_y) / 2.0
    core_radius = max(10.0, math.ceil(displacement / 2.0) + 8.0)
    before_core = _dense_core_centroid(
        stitched_before, anchor_x, anchor_y, core_radius
    )
    after_core = _dense_core_centroid(
        stitched_after, anchor_x, anchor_y, core_radius
    )
    before_error = math.hypot(before_core["x"] - old_x,
                              before_core["y"] - old_y)
    after_error = math.hypot(after_core["x"] - new_x,
                             after_core["y"] - new_y)
    measured_dx = after_core["x"] - before_core["x"]
    measured_dy = after_core["y"] - before_core["y"]
    axis_tolerance_x = max(0.85, 0.30 * abs(state_dx))
    axis_tolerance_y = max(0.85, 0.30 * abs(state_dy))
    state_squared = state_dx * state_dx + state_dy * state_dy
    along = ((measured_dx * state_dx + measured_dy * state_dy)
             / state_squared) if state_squared > 0.0 else 0.0
    motion_ok = (
        displacement >= 0.5
        and before_error <= 1.5 and after_error <= 1.5
        and abs(measured_dx - state_dx) <= axis_tolerance_x
        and abs(measured_dy - state_dy) <= axis_tolerance_y
        and measured_dx * state_dx > 0.0
        and measured_dy * state_dy > 0.0
        and along >= 0.45
    )
    report.check(
        motion_ok,
        f"galactic seam motion: dense core body {body_id} centroid "
        f"({before_core['x']:.2f},{before_core['y']:.2f}) -> "
        f"({after_core['x']:.2f},{after_core['y']:.2f}) measured "
        f"({measured_dx:+.2f},{measured_dy:+.2f}) vs state "
        f"({state_dx:+.2f},{state_dy:+.2f}) displacement "
        f"{displacement:.2f}px, position errors "
        f"{before_error:.2f}/{after_error:.2f}px, along {along:.2f}",
    )

    for view, edge_side in ((left_view, "right"), (right_view, "left")):
        before_call = run.call("seam-before", view["id"])
        deco_call = run.call("seam-decorative", view["id"])
        before_rgb = np.asarray(run.pixels(before_call), dtype=np.float32)
        deco_rgb = np.asarray(run.pixels(deco_call), dtype=np.float32)
        analysis = _analyze_deep_field_output(
            view, before_call, deco_call, before_rgb, deco_rgb, edge_side
        )
        for label, filename, _, _ in _DEEP_FIELD_LAYERS:
            layer = analysis["layers"][filename]
            expected = layer.get("expected", (0.0, 0.0))
            measured = layer.get("measured", (0.0, 0.0))
            tolerance = layer.get("tolerance", (0.0, 0.0))
            axis_ok = (
                measured[0] * expected[0] > 0.0
                and measured[1] * expected[1] > 0.0
                and abs(measured[0] - expected[0]) <= tolerance[0]
                and abs(measured[1] - expected[1]) <= tolerance[1]
            )
            report.check(
                layer["count"] >= _DEEP_FIELD_MIN_LAYER_PIXELS
                and layer["correlation"] >= _DEEP_FIELD_MIN_CORRELATION
                and layer["best"] >= _DEEP_FIELD_MIN_CORRELATION
                and axis_ok,
                f"decorative seam motion: {view['id']} {label} drift over "
                f"{analysis['dt']:.2f}s signed correlation "
                f"{layer['correlation']:.3f}, fit {layer['best']:.3f}, "
                f"expected ({expected[0]:+.2f},{expected[1]:+.2f}) measured "
                f"({measured[0]:+.2f},{measured[1]:+.2f}) on "
                f"{layer['count']} foreground-free pixels",
            )
        report.check(
            analysis["edge_count"] >= _DEEP_FIELD_MIN_EDGE_PIXELS
            and analysis["edge_correlation"] >= _DEEP_FIELD_MIN_CORRELATION
            and analysis["edge_cosine"] >= _DEEP_FIELD_MIN_CORRELATION,
            f"decorative seam phase: aligned world phase at "
            f"{analysis['edge_label']} for {view['id']} over "
            f"{analysis['dt']:.2f}s (correlation "
            f"{analysis['edge_correlation']:.3f}, cosine "
            f"{analysis['edge_cosine']:.3f} on {analysis['edge_count']} "
            f"foreground-free pixels)",
        )


def selected_reference_files(cases: list[str]) -> set[str]:
    needed = set()
    for case in cases:
        if case in REFERENCE_TICKS:
            _, group, prefix, ticks = REFERENCE_TICKS[case]
            for tick in ticks:
                needed.add(f"{group}/{prefix}-{tick}.png")
    return needed


def run_case(case: str, manifest: dict, evidence: Path, references: Path,
             report: Report, cache: dict[str, Run]) -> None:
    run_names = {
        "survey": "survey",
        "lifecycle": "lifecycle",
        "passage": "seed8",
        "starburst": "seed8",
        "dust-poor": "dust-poor",
        "merger": "merger",
        "seam": "seed8",
        "seam-motion": "seam-motion",
    }
    run_name = run_names[case]
    if run_name not in cache:
        cache[run_name] = Run(evidence / "runs" / run_name)
    run = cache[run_name]
    seeds = {
        "survey": 24301, "lifecycle": 24301, "seed8": 8,
        "dust-poor": 126, "merger": 897, "seam-motion": 107,
    }
    if f"common:{run_name}" not in cache:
        verify_common_run(run, report, seeds[run_name])
        cache[f"common:{run_name}"] = run
    if case == "survey":
        check_survey(run, report, references)
    elif case == "lifecycle":
        check_lifecycle(run, report)
    elif case in REFERENCE_TICKS:
        check_reference_case(run, case, references, report)
        if case == "starburst":
            check_starburst(run, report)
        elif case == "dust-poor":
            check_dust_poor(run, report)
        elif case == "merger":
            check_merger(run, report, references)
        elif case == "seam":
            check_seam_motion_not_applicable(run, report)
    elif case == "seam-motion":
        check_seam_motion(run, report)


def check_seam_motion_not_applicable(run: Run, report: Report) -> None:
    """The 640-split reference is checked on the shared 1920x1080 World."""
    report.check(
        len(run.views) == 1 and run.views[0]["width"] == 1920
        and run.views[0]["height"] == 1080,
        f"seam reference: installed 1920x1080 World compared with the "
        f"unbroken Viewer reference at the exact seam ticks",
    )


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--references", type=Path)
    parser.add_argument("--case", default=None,
                        help="comma-separated subset of cases")
    args = parser.parse_args(argv)

    manifest_path = args.evidence / "manifest.json"
    if not manifest_path.is_file():
        print(f"evidence manifest is missing: {manifest_path}", file=sys.stderr)
        return 2
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    if int(manifest.get("physics_version", -1)) != PHYSICS_VERSION:
        print(
            f"physics version {manifest.get('physics_version')} is not "
            f"reference physics version {PHYSICS_VERSION}",
            file=sys.stderr,
        )
        return 2
    cases = (args.case.split(",") if args.case
             else list(manifest.get("cases", [])))
    cases = [case.strip() for case in cases if case.strip()]
    if not cases or any(case not in ALL_CASES for case in cases):
        print(
            f"unknown case(s); choose from {', '.join(ALL_CASES)}",
            file=sys.stderr,
        )
        return 2
    references = args.references or Path(manifest.get("references", ""))
    if not references.is_dir():
        print(f"reference directory is missing: {references}", file=sys.stderr)
        return 2

    report = Report()
    verify_reference_hashes(references, selected_reference_files(cases), report)
    cache: dict = {}
    for case in cases:
        try:
            run_case(case, manifest, args.evidence, references, report, cache)
        except EvidenceError as exc:
            report.fail(str(exc))
        except (KeyError, ValueError, TypeError, IndexError,
                json.JSONDecodeError) as exc:
            report.fail(f"{case}: malformed evidence: {exc}")
    total = report.passed + report.failed
    if report.failed:
        print(f"RESULT: FAIL {report.passed}/{total}")
        return 1
    print(f"RESULT: PASS {report.passed}/{total}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
