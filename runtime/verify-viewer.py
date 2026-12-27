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
        ("Arrangement", ["--layout", "baseline-dual-1080p"]),
        ("Single-window", ["--single-window"]),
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("viewer", type=Path)
    parser.add_argument("scenario", choices=("cli", "viewer", "seed-roundtrip"))
    args = parser.parse_args()
    checks = {"cli": check_cli, "viewer": check_windows, "seed-roundtrip": check_seed_roundtrip}
    with tempfile.TemporaryDirectory(prefix="gc-viewer-") as directory:
        os.environ["XDG_STATE_HOME"] = directory
        checks[args.scenario](args.viewer.resolve(), Path(directory))


if __name__ == "__main__":
    main()
