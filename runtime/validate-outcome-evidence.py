#!/usr/bin/env python3
"""Trusted-local validator for the Galactic Chaos full outcome audit.

Run from a trusted revision, outside the PR checkout. It executes no project
code and loads the expected inventory from the trusted ``verification.json``
beside this runtime directory, never from evidence.

Minimal transfer schema (docs/verification/trusted-validator.md):
  bundle/
    worker.json                    # {head, run_id, checks[{id,profile,status,exit_code,log}]}
    preview.png                    # optional; byte-identical to a required nested seam capture
    <check-id>.log                 # one regular log per trusted check
    nested/<UTC-run>/              # sanitized nested evidence, no links/specials
      summary.txt views.txt topology.json
      real-seam.log real-seam-pixels.log real-seam-<view>.png
      pace/{meta.json,windows.tsv,monitor.jsonl,service.log,settings-probe.log}

Trusted metadata is separate JSON supplied by the dispatcher:
  {"head": "<40 hex>", "run_id": "<safe token>"}   (schema_version optional, must be 1)

Exit status: 0 valid, 1 rejected, 2 command-line usage error.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import stat
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audit_evidence import NATIVE_TESTS, NESTED_FILES, PACE_LOGS, VIEW_NAME, VISUAL_TESTS, complete_capture
from plasma_pace_analysis import (  # noqa: E402
    DENSE_WINDOW_SECONDS,
    DENSE_WINDOWS_PER_SPEED,
    AnalysisError,
    analyze_run,
    load_windows,
)

VALIDATOR = "galactic-chaos-outcome-evidence"
PROFILES = ["desktop", "cli", "visual-design", "animation"]
SHA_RE = re.compile(r"^[0-9a-f]{40}$")
RUN_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._:-]{0,127}$")
MAX_FILE, MAX_TOTAL, MAX_ENTRIES = 32 << 20, 256 << 20, 5000
POLICY = Path(__file__).resolve().parents[1] / "verification.json"


class Rejected(Exception):
    pass


def parse_json(data: bytes, label: str):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError(f"duplicate JSON key: {key!r}")
            result[key] = value
        return result

    def finite(value):
        raise ValueError(f"non-finite JSON number: {value}")

    try:
        return json.loads(data.decode("utf-8"), object_pairs_hook=unique, parse_constant=finite)
    except (UnicodeDecodeError, json.JSONDecodeError, ValueError) as exc:
        raise Rejected(f"{label} is not valid JSON: {exc}") from exc


def is_int(value) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def load_json_file(path: Path, label: str, limit: int = 1 << 20):
    try:
        st = path.lstat()
    except OSError as exc:
        raise Rejected(f"cannot inspect {label}: {exc}") from exc
    if stat.S_ISLNK(st.st_mode) or not stat.S_ISREG(st.st_mode):
        raise Rejected(f"{label} must be a regular file")
    if st.st_size > limit:
        raise Rejected(f"{label} is too large")
    try:
        return parse_json(path.read_bytes(), label)
    except OSError as exc:
        raise Rejected(f"cannot read {label}: {exc}") from exc


def load_policy():
    policy = load_json_file(POLICY, "trusted verification.json")
    if not isinstance(policy, dict) or policy.get("schema_version") != 1:
        raise Rejected("trusted verification.json has an invalid schema_version")
    if policy.get("project") != "galactic-chaos":
        raise Rejected("trusted verification.json project must be galactic-chaos")
    profiles = policy.get("profiles")
    if not isinstance(profiles, dict) or list(profiles) != PROFILES:
        raise Rejected(f"trusted verification.json must define profiles {PROFILES}")
    inventory = []
    seen = set()
    for profile, group in profiles.items():
        checks = group.get("checks") if isinstance(group, dict) else None
        if not isinstance(checks, list) or not checks:
            raise Rejected(f"trusted profile {profile!r} has no checks")
        for check in checks:
            if not isinstance(check, dict):
                raise Rejected(f"trusted profile {profile!r} has an invalid check")
            cid = check.get("id")
            if not isinstance(cid, str) or not cid.isprintable() or "/" in cid or "\\" in cid:
                raise Rejected("trusted verification.json has an invalid check id")
            if cid in seen:
                raise Rejected(f"trusted verification.json duplicates check {cid!r}")
            if check.get("required", True) is not True or check.get("enabled", True) is not True:
                raise Rejected(f"trusted check {cid!r} must be required and enabled")
            command = check.get("command")
            if not (isinstance(command, list) and command and all(isinstance(x, str) and x for x in command)):
                raise Rejected(f"trusted check {cid!r} has an invalid command")
            if command[:2] != ["bash", "runtime/verify-outcomes.sh"]:
                raise Rejected(f"trusted check {cid!r} has an unsupported runner command")
            seen.add(cid)
            inventory.append({"id": cid, "profile": profile})
    return inventory


def load_metadata(path: Path):
    data = load_json_file(path, "trusted metadata")
    if not isinstance(data, dict) or data.get("schema_version", 1) != 1:
        raise Rejected("trusted metadata schema_version must be 1")
    head, run_id = data.get("head"), data.get("run_id")
    if not isinstance(head, str) or not SHA_RE.fullmatch(head):
        raise Rejected("trusted metadata head must be a 40-character lowercase hex SHA")
    if not isinstance(run_id, str) or not RUN_RE.fullmatch(run_id):
        raise Rejected("trusted metadata run_id must be a safe non-empty token")
    return {"head": head, "run_id": run_id}


class Bundle:
    """Bounded regular-file reader; symlinks and special files are rejected."""

    def __init__(self, root: Path):
        self.root, self.files, self.dirs, self.total = root, {}, set(), 0

    def scan(self):
        try:
            st = self.root.lstat()
        except OSError as exc:
            raise Rejected(f"cannot inspect bundle: {exc}") from exc
        if stat.S_ISLNK(st.st_mode) or not stat.S_ISDIR(st.st_mode):
            raise Rejected("bundle must be a real directory, not a link or file")
        entries = 0
        for directory, dirnames, filenames in os.walk(self.root, followlinks=False):
            base = Path(directory)
            entries += len(dirnames) + len(filenames)
            if entries > MAX_ENTRIES:
                raise Rejected("bundle has too many entries")
            for name in sorted(dirnames + filenames):
                path = base / name
                rel = path.relative_to(self.root).as_posix()
                if not name.isprintable() or "\\" in name or ":" in name:
                    raise Rejected(f"unsafe evidence entry name: {rel}")
                try:
                    mode = path.lstat().st_mode
                except OSError as exc:
                    raise Rejected(f"cannot inspect evidence {rel}: {exc}") from exc
                if stat.S_ISLNK(mode):
                    raise Rejected(f"bundle contains a symlink: {rel}")
                if stat.S_ISDIR(mode):
                    self.dirs.add(rel)
                elif stat.S_ISREG(mode):
                    size = path.lstat().st_size
                    self.total += size
                    if size > MAX_FILE or self.total > MAX_TOTAL:
                        raise Rejected(f"evidence file exceeds the size bound: {rel}")
                    self.files[rel] = path
                else:
                    raise Rejected(f"bundle contains a special file: {rel}")
        if not self.files:
            raise Rejected("evidence bundle is empty")

    def has(self, rel: str) -> bool:
        return rel in self.files

    def read_bytes(self, rel: str, limit: int = MAX_FILE) -> bytes:
        path = self.files.get(rel)
        if path is None:
            raise Rejected(f"missing required evidence file: {rel}")
        if path.lstat().st_size > limit:
            raise Rejected(f"evidence file too large: {rel}")
        try:
            fd = os.open(path, os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0))
            with os.fdopen(fd, "rb") as handle:
                if not stat.S_ISREG(os.fstat(handle.fileno()).st_mode):
                    raise Rejected(f"evidence entry is not a regular file: {rel}")
                data = handle.read(limit + 1)
        except OSError as exc:
            raise Rejected(f"cannot read evidence {rel}: {exc}") from exc
        if len(data) > limit:
            raise Rejected(f"evidence file too large: {rel}")
        return data

    def read_text(self, rel: str, limit: int = 8 << 20) -> str:
        try:
            return self.read_bytes(rel, limit).decode("utf-8")
        except UnicodeDecodeError as exc:
            raise Rejected(f"{rel} is not UTF-8 text") from exc

    def read_json(self, rel: str):
        return parse_json(self.read_bytes(rel), rel)

    def path(self, rel: str) -> Path:
        if rel not in self.files:
            raise Rejected(f"missing required evidence file: {rel}")
        return self.files[rel]


class Nested:
    def __init__(self, bundle: Bundle, prefix: str):
        self.bundle, self.prefix = bundle, prefix

    def _p(self, rel: str) -> str:
        return self.prefix + "/" + rel

    def has(self, rel: str) -> bool:
        return self.bundle.has(self._p(rel))

    def read_bytes(self, rel: str) -> bytes:
        return self.bundle.read_bytes(self._p(rel))

    def read_text(self, rel: str) -> str:
        return self.bundle.read_text(self._p(rel))

    def read_json(self, rel: str):
        return self.bundle.read_json(self._p(rel))

    def path(self, rel: str) -> Path:
        return self.bundle.path(self._p(rel))


def add(errors: list[str], condition: bool, message: str) -> bool:
    if not condition:
        errors.append(message)
        return False
    return True


def check_worker(bundle: Bundle, metadata: dict, inventory: list[dict], errors: list[str]):
    if not bundle.has("worker.json"):
        raise Rejected("missing required evidence file: worker.json")
    worker = bundle.read_json("worker.json")
    if not isinstance(worker, dict):
        raise Rejected("worker.json must be a JSON object")
    add(errors, worker.get("head") == metadata["head"], "worker.json head does not match trusted metadata head")
    add(errors, worker.get("run_id") == metadata["run_id"], "worker.json run_id does not match trusted metadata run_id")
    checks = worker.get("checks")
    if not isinstance(checks, list):
        errors.append("worker.json checks must be a list")
        return []
    keys = [{"id": c.get("id"), "profile": c.get("profile")} for c in checks if isinstance(c, dict)]
    expected = [{"id": row["id"], "profile": row["profile"]} for row in inventory]
    add(errors, len(keys) == len(checks) and keys == expected,
        f"worker.json check inventory differs from trusted verification.json: expected {expected}, got {keys}")
    logs = set()
    for check in checks:
        if not isinstance(check, dict):
            continue
        cid = check.get("id")
        if not isinstance(cid, str) or not cid.isprintable():
            errors.append("worker.json has a check with an invalid id")
            continue
        fields = {"id", "profile", "status", "exit_code", "log"}
        add(errors, set(check) == fields, f"worker.json check {cid!r} fields must be {sorted(fields)}")
        add(errors, check.get("status") == "passed", f"worker.json check {cid!r} status is {check.get('status')!r}, not passed")
        add(errors, check.get("exit_code") == 0 and is_int(check.get("exit_code")), f"worker.json check {cid!r} did not exit 0")
        log = cid + ".log"
        add(errors, check.get("log") == log, f"worker.json check {cid!r} log must be {log!r}")
        logs.add(log)
    for log in sorted(logs):
        if not bundle.has(log):
            errors.append(f"missing scenario log: {log}")
        else:
            try:
                text = bundle.read_text(log)
                if add(errors, bool(text.strip()), f"scenario log is empty: {log}"):
                    check_scenario_log(log.removesuffix(".log"), text, errors)
            except Rejected as exc:
                errors.append(str(exc))
    allowed = {"worker.json", "preview.png"} | logs
    for rel in sorted(bundle.files):
        if rel not in allowed and not rel.startswith("nested/"):
            errors.append(f"unexpected top-level evidence file: {rel}")
    return checks


def check_scenario_log(check_id, text, errors):
    if check_id in ("native-suite", "render-contracts"):
        results = re.findall(r"^\s*\d+/\d+\s+Test\s+#\d+:\s+(\S+)\s+\.+\s+Passed\s+[\d.]+ sec$", text, re.MULTILINE)
        observed = set(results)
        expected = NATIVE_TESTS if check_id == "native-suite" else VISUAL_TESTS
        reported = re.findall(r"^\s*\d+/\d+\s+Test\s+#\d+:", text, re.MULTILINE)
        add(errors, expected <= observed and len(observed) == len(results) == len(reported)
            and f"100% tests passed out of {len(results)}" in text.splitlines(),
            f"{check_id} must record every required CTest as passed. Missing passing tests: {sorted(expected - observed)}")
    elif check_id == "viewer-seed-roundtrip":
        expected = [
            f"seed {seed} {phase} layout seed: expected {seed}, got {seed}"
            for seed in (9007199254740993, 18446744073709551615)
            for phase in ("saved", "reopened")
        ]
        expected.append("resaved layout seed: expected 24301, got 24301")
        add(errors, set(expected) <= set(text.splitlines()),
            "Viewer seed round-trip log lacks the exact saved and reopened seeds")
    elif check_id == "viewer-windows":
        add(errors, text.splitlines().count("visible Viewer windows: expected 1, got 1") == 2
            and "initial Single-window size: expected (1280, 800), got (1280, 800)" in text
            and "resized Single-window size: expected (1000, 700), got (1000, 700)" in text,
            "Viewer window log lacks the two window assertions and resize result")
    elif check_id == "viewer-cli":
        add(errors, len(re.findall(r"exit code: expected 2, got 2$", text, re.MULTILINE)) == 5
            and "--help exit code: expected 0, got 0" in text
            and len(re.findall(r"includes '.+': expected True, got True$", text, re.MULTILINE)) == 6,
            "Viewer CLI log lacks the required exit codes and diagnostic results")


def check_summary(nested: Nested, errors: list[str]):
    if not nested.has("summary.txt"):
        errors.append("missing nested evidence: summary.txt")
        return
    text = nested.read_text("summary.txt")
    lines = text.splitlines()
    add(errors, bool(lines) and lines[0] == "Galactic Chaos nested Plasma check — summary",
        "nested summary.txt has an unexpected header")
    add(errors, "geometry: 1920x1080 scale=1 outputs=2" in lines,
        "nested summary.txt does not record geometry 1920x1080 scale=1 outputs=2")
    try:
        start = lines.index("checks:") + 1
    except ValueError:
        errors.append("nested summary.txt lacks its checks section")
        return
    passed, failed, skipped = [], 0, 0
    for line in lines[start:]:
        if not line.strip():
            break
        if line.startswith("PASS  "):
            passed.append(line[6:])
        elif line.startswith("FAIL  "):
            failed += 1
        elif line.startswith("SKIP  "):
            skipped += 1
        else:
            errors.append(f"nested summary.txt has a malformed check line: {line!r}")
    if failed or skipped:
        errors.append(f"nested summary.txt records failures or skips (failed={failed}, skipped={skipped})")
    counts = re.findall(r"^passed: (\d+)  failed: (\d+)  skipped: (\d+)$", text, re.MULTILINE)
    if len(counts) != 1:
        errors.append("nested summary.txt must contain one passed/failed/skipped count line")
    else:
        p, f, s = map(int, counts[0])
        add(errors, f == 0 and s == 0 and p == len(passed),
            "nested summary.txt counts are not a complete zero-skip result")
    add(errors, re.findall(r"^exit code: (\d+)$", text, re.MULTILINE) == ["0"],
        "nested summary.txt exit code is not 0")
    verdicts = re.findall(r"^RESULT: PASS (\d+)/(\d+)$", text, re.MULTILINE)
    if len(verdicts) != 1:
        errors.append("nested summary.txt lacks one RESULT: PASS n/n verdict")
    else:
        a, b = map(int, verdicts[0])
        add(errors, a == b == len(passed) and not failed and not skipped,
            "nested summary.txt RESULT PASS is not a full zero-skip verdict")
    required = [
        ("per-view slicing", r"^per-view slicing:"),
        ("same-tick live seam", r"^real seam crossing: same-tick containments align at the body"),
        ("capacity-aware pace", r"^simulation pace matches matrix classifier"),
        ("missing-module control", r"^missing-module control:"),
        ("teardown", r"^teardown: no processes remain in the private session$"),
    ]
    for label, pattern in required:
        add(errors, any(re.search(pattern, line) for line in passed),
            f"nested summary.txt lacks required PASS outcome: {label}")


def check_views(nested: Nested, errors: list[str]):
    if not nested.has("views.txt"):
        errors.append("missing nested evidence: views.txt")
        return []
    views = []
    for line in nested.read_text("views.txt").splitlines():
        if not line.strip():
            continue
        fields = line.split()
        if len(fields) != 6 or not VIEW_NAME.fullmatch(fields[0]):
            errors.append(f"nested views.txt has an invalid line: {line!r}")
            return []
        try:
            views.append(dict(zip(("id", "width", "height", "dpr", "x", "y"),
                (fields[0], int(fields[1]), int(fields[2]), float(fields[3]), int(fields[4]), int(fields[5])))))
        except ValueError:
            errors.append(f"nested views.txt has an invalid line: {line!r}")
            return []
    if len(views) != 2:
        errors.append(f"nested run must have exactly two outputs, got {len(views)}")
        return []
    add(errors, views[0]["id"] != views[1]["id"], "nested outputs must have distinct names")
    geometry = [(v["width"], v["height"], v["dpr"], v["x"], v["y"]) for v in views]
    add(errors, geometry == [(1920, 1080, 1.0, 0, 0), (1920, 1080, 1.0, 1920, 0)],
        f"nested outputs are not adjacent dual 1920x1080 DPR1: {geometry}")
    if not nested.has("topology.json"):
        errors.append("missing nested evidence: topology.json")
        return views
    wanted = [{k: v[k] for k in ("id", "x", "y", "width", "height", "dpr")} for v in views]
    add(errors, nested.read_json("topology.json") == wanted, "nested topology.json does not match views.txt")
    return views


def check_seam(nested: Nested, views: list[dict], errors: list[str]):
    for rel in ("real-seam.log", "real-seam-pixels.log"):
        if not nested.has(rel):
            errors.append(f"missing nested evidence: {rel}")
            return
    seam_log, pixels = nested.read_text("real-seam.log"), nested.read_text("real-seam-pixels.log")
    seam, names = views[1]["x"], {v["id"] for v in views}
    paints = []
    for match in re.finditer(r"^galacticchaos\.pacing\.paint: \d+ (\S+) (\d+) \d+$", pixels, re.MULTILINE):
        paints.append((match.group(1), int(match.group(2))))
    bodies = []
    for match in re.finditer(
        r"^id=([^,]+), kind=([^,]+), x=(-?\d+(?:\.\d+)?), y=(-?\d+(?:\.\d+)?), radius=(-?\d+(?:\.\d+)?), "
        r"elapsedUsec=(\d+), render ticks=(\d+)/(\d+)$", seam_log, re.MULTILINE):
        bodies.append({
            "id": match.group(1), "kind": match.group(2), "x": float(match.group(3)),
            "y": float(match.group(4)), "radius": float(match.group(5)),
            "elapsed": int(match.group(6)), "t1": int(match.group(7)), "t2": int(match.group(8)),
        })
    if not bodies:
        errors.append("real-seam.log lacks the live body render-tick record")
        return
    blocks = {}
    for match in re.finditer(r"^object ([^:]+):.*?(?=^object |\Z)", pixels, re.MULTILINE | re.DOTALL):
        blocks[match.group(1)] = match.group(0)
    proof = None
    for body in bodies:
        block = blocks.get(body["id"], "")
        tick = body["t1"]
        if (body["kind"] in ("central", "central-mass", "blackhole", "black-hole")
                and abs(body["x"] - seam) <= 9.0 and 20.0 < body["y"] < 1060.0 and body["radius"] >= 2.0
                and tick > 0 and body["t1"] == body["t2"]
                and abs(body["elapsed"] - tick * 1_000_000.0 / 120.0) <= 1000.0
                and {v for v, t in paints if t == tick} == names
                and "passed: 5  failed: 0" in block and not re.search(r"^FAIL  ", block, re.MULTILINE)
                and len(re.findall(r"^PASS  ", block, re.MULTILINE)) == 5):
            proof = body
            break
    add(errors, proof is not None, "nested live seam lacks the same-tick painted body proof")
    for view in views:
        rel = f"real-seam-{view['id']}.png"
        if not nested.has(rel):
            errors.append(f"missing nested seam capture: {rel}")
            continue
        add(errors, complete_capture(nested.read_bytes(rel)),
            f"nested seam capture is not a complete 1920x1080 PNG: {rel}")


def check_pace(nested: Nested, metadata: dict, errors: list[str]):
    required = ["pace/meta.json", "pace/windows.tsv", "pace/monitor.jsonl",
                "pace/service.log", "pace/settings-probe.log"]
    for rel in required:
        if not nested.has(rel):
            errors.append(f"missing nested pace evidence: {rel}")
    if not all(nested.has(rel) for rel in required):
        return
    meta = nested.read_json("pace/meta.json")
    if not isinstance(meta, dict):
        errors.append("nested pace/meta.json must be an object")
        return
    expected = {"case": "nested-2", "workload": "dense", "outputs": 2, "density": 1200,
                "seed": 24301, "window_seconds": DENSE_WINDOW_SECONDS,
                "windows": DENSE_WINDOWS_PER_SPEED, "commit": metadata["head"]}
    for key, value in expected.items():
        add(errors, meta.get(key) == value, f"nested pace/meta.json {key} must be {value!r}, got {meta.get(key)!r}")
    add(errors, meta.get("monotonic_clock") in (None, "CLOCK_MONOTONIC"),
        "nested pace/meta.json clock is not CLOCK_MONOTONIC")
    try:
        windows = load_windows(nested.path("pace/windows.tsv"), DENSE_WINDOWS_PER_SPEED)
    except (AnalysisError, OSError, ValueError, KeyError) as exc:
        errors.append(f"nested pace/windows.tsv rejected: {exc}")
    else:
        for window in windows:
            mono_delta_ns = window["end_mono_ns"] - window["start_mono_ns"]
            wall_delta_ms = window["end_wall_ms"] - window["start_wall_ms"]
            min_mono_ns = int(DENSE_WINDOW_SECONDS * 1_000_000_000)
            max_mono_ns = 13_000_000_000
            min_wall_ms = int(DENSE_WINDOW_SECONDS * 1000) - 1
            max_wall_ms = 13_000 + 1
            add(
                errors,
                min_mono_ns <= mono_delta_ns <= max_mono_ns
                and min_wall_ms <= wall_delta_ms <= max_wall_ms,
                f"nested pace window {window['label']} measured "
                f"{mono_delta_ns / 1e9:.3f}s mono / "
                f"{wall_delta_ms / 1000:.3f}s wall, "
                f"expected official {DENSE_WINDOW_SECONDS:g} s windows",
            )
    try:
        result = analyze_run(nested.path("pace/meta.json").parent)
    except (AnalysisError, OSError, ValueError, KeyError, json.JSONDecodeError) as exc:
        errors.append(f"nested pace analyzer rejected raw evidence: {exc}")
        return
    if result.get("passed") is not True:
        failed = [c.get("name", "?") for c in result.get("criteria", []) if not (isinstance(c, dict) and c.get("ok") is True)]
        errors.append("nested capacity-aware pace classification failed: " + "; ".join(failed))
    elif not any(isinstance(c, dict) and str(c.get("name", "")).startswith("dense ") and c.get("ok") is True
                 for c in result.get("criteria", [])):
        errors.append("nested pace result lacks a passing capacity-aware dense criterion")


def check_preview(bundle: Bundle, nested: Nested, views: list[dict], errors: list[str]):
    if not bundle.has("preview.png"):
        return
    preview = bundle.read_bytes("preview.png")
    captures = {
        nested.read_bytes(f"real-seam-{view['id']}.png")
        for view in views if nested.has(f"real-seam-{view['id']}.png")
    }
    add(errors, preview in captures,
        "preview.png must be byte-identical to a required nested seam capture")


def check_nested(bundle: Bundle, metadata: dict, errors: list[str]):
    if "nested" not in bundle.dirs:
        errors.append("missing nested evidence directory")
        return
    runs = sorted({d[len("nested/"):].split("/", 1)[0] for d in bundle.dirs if d.startswith("nested/")})
    if any(p.startswith("nested/") and "/" not in p[len("nested/"):] for p in bundle.files):
        errors.append("nested evidence must live under nested/<run>/")
    if len(runs) != 1 or not runs[0]:
        errors.append(f"nested evidence must contain exactly one run directory, found {runs}")
        return
    root = "nested/" + runs[0]
    nested = Nested(bundle, root)
    check_summary(nested, errors)
    views = check_views(nested, errors)
    if views:
        expected = {*NESTED_FILES, *PACE_LOGS, *(f"real-seam-{view['id']}.png" for view in views)}
        actual = {path.removeprefix(root + "/") for path in bundle.files if path.startswith(root + "/")}
        add(errors, actual <= expected, f"unexpected nested evidence files: {sorted(actual - expected)}")
        check_seam(nested, views, errors)
    check_preview(bundle, nested, views, errors)
    check_pace(nested, metadata, errors)


def validate(bundle_dir: Path, metadata: dict, inventory: list[dict]):
    errors, checks = [], []
    bundle = Bundle(bundle_dir)
    try:
        bundle.scan()
        checks = check_worker(bundle, metadata, inventory, errors)
        check_nested(bundle, metadata, errors)
    except Rejected as exc:
        errors.append(str(exc))
    ok = not errors
    return {
        "schema_version": 1, "validator": VALIDATOR, "ok": ok, "valid": ok,
        "head": metadata["head"], "run_id": metadata["run_id"], "profiles": PROFILES,
        "checks": [{"id": c.get("id"), "profile": c.get("profile"), "status": c.get("status"),
                    "exit_code": c.get("exit_code")} for c in checks if isinstance(c, dict)],
        "errors": errors, "warnings": [],
    }


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", required=True, type=Path)
    parser.add_argument("--metadata", required=True, type=Path)
    parser.add_argument("--json", action="store_true")
    try:
        args = parser.parse_args(argv)
    except SystemExit as exc:
        return int(exc.code or 0)
    try:
        metadata = load_metadata(args.metadata)
        inventory = load_policy()
    except Rejected as exc:
        result = {"schema_version": 1, "validator": VALIDATOR, "ok": False, "valid": False,
                  "head": None, "run_id": None, "profiles": PROFILES, "checks": [],
                  "errors": [str(exc)], "warnings": []}
    else:
        result = validate(args.bundle, metadata, inventory)
    if args.json:
        print(json.dumps(result, indent=2))
    elif result["ok"]:
        print(f"VALID evidence for head {result['head']} run {result['run_id']} "
              f"({len(result['checks'])} checks across {len(result['profiles'])} profiles)")
    else:
        print(f"INVALID evidence for head {result['head']} run {result['run_id']}: "
              f"{len(result['errors'])} error(s)")
        for error in result["errors"]:
            print(f"  - {error}")
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
