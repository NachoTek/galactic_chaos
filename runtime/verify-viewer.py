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


def check_seed_roundtrip(viewer, state):
    # Use the real Viewer process and the same save method as the Layouts UI.
    # The timer is only a way to invoke save without editing the seed in JS.
    probe = state / "save layout.qml"
    probe.write_text(
        'import QtQuick\n'
        'Timer {\n'
        '    running: true\n'
        '    interval: 0\n'
        '    onTriggered: Qt.exit(viewerWorld.saveLayout(saveName).length ? 0 : 2)\n'
        '    property string saveName: "saved"\n'
        '}\n',
        encoding="utf-8",
    )
    seed = 2**53 + 1
    subprocess.run(
        [viewer, "--seed", str(seed), "--density", "0", "--qml", str(probe)],
        check=True, timeout=15,
    )
    saved = state / "galactic-chaos-viewer/layouts/saved.json"
    stored_seed = json.loads(saved.read_text(encoding="utf-8"))["seed"]
    probe.write_text(
        probe.read_text(encoding="utf-8").replace('saveName: "saved"', 'saveName: "reopened"'),
        encoding="utf-8",
    )
    subprocess.run(
        [viewer, "--layout", str(saved), "--density", "0", "--qml", str(probe)],
        check=True, timeout=15,
    )
    reopened = saved.with_name("reopened.json")
    reopened_seed = json.loads(reopened.read_text(encoding="utf-8"))["seed"]
    require((int(stored_seed), int(reopened_seed)), (seed, seed), "saved and reopened layout seed")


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
