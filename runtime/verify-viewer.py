"""Small process-level checks for the Viewer entry point."""

import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time


def require(actual, expected, label):
    print(f"{label}: expected {expected!r}, got {actual!r}", flush=True)
    if actual != expected:
        raise SystemExit(1)


def check_cli(viewer, state):
    bad_layout = state / "broken layout.json"
    bad_layout.write_text("{ broken", encoding="utf-8")
    cases = [
        (["--help"], 0, "--single-window"),
        (["--single-window", "--layout", "baseline-1080p"], 2, "cannot be combined"),
        (["--layout", str(bad_layout)], 2, "invalid layout JSON"),
        (["--seed", "invalid"], 2, "needs an integer"),
        (["--density", "1201"], 2, "choose a valid prototype"),
        (["--scene", "passage"], 2, "choose a valid prototype"),
    ]
    for args, code, message in cases:
        result = subprocess.run([viewer, *args], capture_output=True, text=True, timeout=15)
        label = " ".join(args)
        print(f"{label}\nstdout:\n{result.stdout}\nstderr:\n{result.stderr}", flush=True)
        require(result.returncode, code, f"{label} exit code")
        require(message in result.stdout + result.stderr, True, f"{label} includes {message!r}")


def find_window(process):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline and process.poll() is None:
        result = subprocess.run(
            ["xdotool", "search", "--onlyvisible", "--pid", str(process.pid),
             "--name", "^Galactic Chaos Viewer$"],
            capture_output=True, text=True, timeout=3,
        )
        if result.returncode == 0:
            windows = result.stdout.split()
            require(len(windows), 1, "visible Viewer windows")
            return windows[0]
        time.sleep(0.1)
    raise SystemExit(f"Viewer did not map its window (process status {process.poll()})")


def geometry(window):
    output = subprocess.check_output(
        ["xdotool", "getwindowgeometry", "--shell", window], text=True, timeout=3,
    )
    fields = dict(line.split("=", 1) for line in output.splitlines() if "=" in line)
    return int(fields["WIDTH"]), int(fields["HEIGHT"])


def check_windows(viewer, state):
    for mode, args in [
        ("Arrangement", ["--layout", "baseline-dual-1080p", "--scene", "survey"]),
        ("Single-window", ["--single-window", "--scene", "survey"]),
    ]:
        print(f"Launching {mode}", flush=True)
        with (state / "viewer.log").open("w+", encoding="utf-8") as log:
            with subprocess.Popen(
                [viewer, "--density", "0", *args], stdout=log, stderr=subprocess.STDOUT,
            ) as process:
                try:
                    window = find_window(process)
                    if mode == "Single-window":
                        require(geometry(window), (1280, 800), "initial Single-window size")
                        subprocess.run(
                            ["xdotool", "windowsize", "--sync", window, "1000", "700"],
                            check=True, timeout=5,
                        )
                        require(geometry(window), (1000, 700), "resized Single-window size")
                    require(process.poll(), None, f"{mode} process still running")
                finally:
                    if process.poll() is None:
                        process.terminate()
                        try:
                            process.wait(timeout=5)
                        except subprocess.TimeoutExpired:
                            process.kill()
                            process.wait()
                    log.seek(0)
                    print(log.read(), end="", flush=True)


ROUTINE_STAR_KINDS = {"star-formed", "star-captured", "star-flung", "star-consumed"}


def routine_event_signature(row):
    return {key: value for key, value in row.items()
            if key not in ("sequence", "sequenceText")}


def run_routine_recording_case(viewer, state, record):
    label = "routine-on" if record else "routine-off"
    case_state = state / label
    case_state.mkdir()
    env = {**os.environ, "XDG_STATE_HOME": str(case_state)}
    args = [str(viewer), "--single-window", "--seed", "8", "--density", "1200",
            "--quality", "0"]
    if record:
        args.append("--record-routine-star-events")
    expected_events = 2157 if record else 48
    with (case_state / "viewer.log").open("w+", encoding="utf-8") as log:
        process = subprocess.Popen(args, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 15
            window = None
            while time.monotonic() < deadline and process.poll() is None:
                result = subprocess.run(
                    ["xdotool", "search", "--onlyvisible", "--pid", str(process.pid)],
                    capture_output=True, text=True, timeout=3,
                )
                if result.returncode == 0 and result.stdout.split():
                    window = result.stdout.split()[0]
                    break
                time.sleep(0.1)
            require(window is not None, True, f"{label} native Viewer window")
            subprocess.run(["xdotool", "windowfocus", "--sync", window],
                           check=True, timeout=5)
            time.sleep(1)
            subprocess.run(["xdotool", "key", "g"], check=True, timeout=5)
            subprocess.run(["xdotool", "type", "--delay", "30", "1800"],
                           check=True, timeout=10)
            subprocess.run(["xdotool", "key", "Return"], check=True, timeout=5)
            deadline = time.monotonic() + 60
            rows = []
            event_path = None
            while time.monotonic() < deadline:
                files = sorted((case_state / "galactic-chaos-viewer" / "events").glob("*.jsonl"))
                if files:
                    event_path = files[0]
                    lines = [line for line in event_path.read_text(encoding="utf-8").splitlines()
                             if line.strip()]
                    rows = [json.loads(line) for line in lines]
                    if len(rows) >= expected_events + 1:
                        time.sleep(0.5)
                        lines = [line for line in event_path.read_text(encoding="utf-8")
                                 .splitlines() if line.strip()]
                        rows = [json.loads(line) for line in lines]
                        if len(rows) == expected_events + 1:
                            break
                time.sleep(0.1)
            require(event_path is not None, True, f"{label} JSONL log exists")
            require(len(rows), expected_events + 1, f"{label} JSONL lines")
            require(rows[0].get("type"), "run", f"{label} JSONL header")
            require(rows[0].get("recordRoutineStarEvents"), record,
                    f"{label} header records policy")
            gaps = [row for row in rows if row.get("type") == "gap"]
            require(len(gaps), 0, f"{label} gap records")
            events = [row for row in rows if row.get("type") == "event"]
            require(len(events), expected_events,
                    "default retained events" if not record else "opt-in recorded events")
            sequences = [row.get("sequence") for row in events]
            require(sequences == list(range(expected_events)), True,
                    f"{label} contiguous event sequences")
            if record:
                require(ROUTINE_STAR_KINDS <= {row.get("kind") for row in events},
                        True, f"{label} includes all routine Star kinds")
            else:
                require(any(row.get("kind") in ROUTINE_STAR_KINDS for row in events),
                        False, f"{label} records no routine Star events")
            return events
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            log.seek(0)
            print(log.read(), end="", flush=True)


def check_routine_star_recording(viewer, state):
    off_events = run_routine_recording_case(viewer, state, False)
    on_events = run_routine_recording_case(viewer, state, True)
    on_non_routine = [routine_event_signature(row) for row in on_events
                      if row.get("kind") not in ROUTINE_STAR_KINDS]
    off_rows = [routine_event_signature(row) for row in off_events]
    require(len(on_non_routine), len(off_rows), "non-routine event count")
    mismatch = next((index for index, (a, b) in enumerate(zip(on_non_routine, off_rows))
                     if a != b), None)
    require(mismatch, None, "non-routine events identical in order and values")


def write_save_probe(path, save_name):
    # Use the real Viewer process and the same save method as the Layouts UI.
    # The timer is only a way to invoke save without editing the seed in JS.
    path.write_text(
        'import QtQuick\n'
        'Timer {\n'
        '    running: true\n'
        '    interval: 0\n'
        '    onTriggered: Qt.exit(viewerWorld.saveLayout(saveName).length ? 0 : 2)\n'
        f'    property string saveName: "{save_name}"\n'
        '}\n',
        encoding="utf-8",
    )


def layout_seed(document, path):
    value = document.get("seed")
    if isinstance(value, bool) or not isinstance(value, (int, str)):
        raise SystemExit(f"{path}: layout seed is not a decimal integer: {value!r}")
    text = str(value)
    if not text.isascii() or not text.isdecimal():
        raise SystemExit(f"{path}: layout seed is not a decimal integer: {value!r}")
    return int(text)


def run_viewer(viewer, args, env, label):
    result = subprocess.run(
        [str(viewer), *args], env=env, capture_output=True, text=True, timeout=15,
    )
    print(f"{label}\nstdout:\n{result.stdout}\nstderr:\n{result.stderr}", flush=True)
    require(result.returncode, 0, f"{label} exit code")


def check_seed_roundtrip(viewer, state):
    for seed in (2**53 + 1, 2**64 - 1):
        case_state = state / f"seed-{seed}"
        case_state.mkdir()
        env = {**os.environ, "XDG_STATE_HOME": str(case_state)}
        probe = case_state / "save layout.qml"
        write_save_probe(probe, "saved")
        run_viewer(
            viewer,
            ["--seed", str(seed), "--density", "0", "--qml", str(probe)],
            env,
            f"seed {seed} save",
        )
        saved = case_state / "galactic-chaos-viewer/layouts/saved.json"
        require(saved.is_file(), True, f"seed {seed} saved layout exists")
        stored = json.loads(saved.read_text(encoding="utf-8"))
        require(layout_seed(stored, saved), seed, f"seed {seed} saved layout seed")

        write_save_probe(probe, "reopened")
        run_viewer(
            viewer,
            ["--layout", str(saved), "--density", "0", "--qml", str(probe)],
            env,
            f"seed {seed} reopen",
        )
        reopened = saved.with_name("reopened.json")
        require(reopened.is_file(), True, f"seed {seed} reopened layout exists")
        restored = json.loads(reopened.read_text(encoding="utf-8"))
        require(layout_seed(restored, reopened), seed, f"seed {seed} reopened layout seed")
        require(restored["speed"], stored["speed"], f"seed {seed} reopened layout speed")
        require(restored["outputs"], stored["outputs"], f"seed {seed} reopened layout outputs")

    # Representative existing version-1 layout with an ordinary numeric seed.
    source = Path(__file__).resolve().parent / "viewer/layouts/baseline-dual-1080p.json"
    original = json.loads(source.read_text(encoding="utf-8"))
    case_state = state / "legacy-v1"
    case_state.mkdir()
    legacy = case_state / "legacy v1.json"
    legacy.write_bytes(source.read_bytes())
    env = {**os.environ, "XDG_STATE_HOME": str(case_state)}
    probe = case_state / "save layout.qml"
    write_save_probe(probe, "resaved")
    run_viewer(
        viewer,
        ["--layout", str(legacy), "--density", "0", "--qml", str(probe)],
        env,
        "existing v1 layout load and resave",
    )
    resaved_path = case_state / "galactic-chaos-viewer/layouts/resaved.json"
    require(resaved_path.is_file(), True, "resaved legacy layout exists")
    resaved = json.loads(resaved_path.read_text(encoding="utf-8"))
    print(f"existing v1 layout resaved: {json.dumps(resaved, sort_keys=True)}", flush=True)
    require(resaved.get("version"), original.get("version"), "resaved layout version")
    require(layout_seed(resaved, resaved_path), int(original["seed"]), "resaved layout seed")
    require(resaved.get("speed"), original.get("speed"), "resaved layout speed")
    require(resaved.get("outputs"), original.get("outputs"), "resaved layout outputs")


def check_viewer(viewer, state):
    check_windows(viewer, state)
    check_routine_star_recording(viewer, state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("viewer", type=Path)
    parser.add_argument("scenario", choices=("cli", "viewer", "seed-roundtrip"))
    args = parser.parse_args()
    checks = {"cli": check_cli, "viewer": check_viewer, "seed-roundtrip": check_seed_roundtrip}
    with tempfile.TemporaryDirectory(prefix="gc-viewer-") as directory:
        os.environ["XDG_STATE_HOME"] = directory
        checks[args.scenario](args.viewer.resolve(), Path(directory))


if __name__ == "__main__":
    main()
