"""Live-session frame probe CLI selection contracts.

These tests stay at the public `galactic-chaos-frame-probe` command boundary.
Every invocation uses only Qt's offscreen platform with a temporary screen
configuration, private HOME/XDG state and a disabled D-Bus address: no display
server, session bus, compositor or GPU is used, and no build is started. The
configuration provides named and duplicate screen lists so the positive
second-output selection, ambiguous-name rejection, fail-closed CLI paths and
preserved default behavior are all covered here.
"""
from __future__ import annotations

import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if "GC_FRAME_PROBE" in os.environ:
    PROBE = Path(os.environ["GC_FRAME_PROBE"])
    PROBE_EXPLICIT = True
else:
    PROBE_EXPLICIT = False
    PROBE = ROOT / "runtime" / "build" / "galactic-chaos-frame-probe"
    if not PROBE.is_file():
        PROBE = ROOT / ".verification" / "build" / "galactic-chaos-frame-probe"
BASE_ARGS = (
    "--qml",
    str(ROOT / "package" / "contents" / "ui" / "components" / "ComposedRenderer.qml"),
    "--fixture",
    str(ROOT / "runtime" / "fixtures" / "scene-69.json"),
)


class FrameProbeCliTests(unittest.TestCase):
    def write_screens(self, filename: str, entries: list[dict]) -> Path:
        path = self.home / filename
        path.write_text(json.dumps({"screens": entries}), encoding="utf-8")
        return path

    def setUp(self) -> None:
        if not PROBE.is_file():
            if PROBE_EXPLICIT:
                self.fail(f"GC_FRAME_PROBE does not exist: {PROBE}")
            self.skipTest(f"frame probe binary not built at {PROBE}")
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.home = Path(self.tmp.name)
        self.runtime = self.home / "run"
        for name in ("run", "data", "config", "state", "cache"):
            (self.home / name).mkdir(mode=0o700)
        self.screens = self.write_screens(
            "screens.json",
            [
                {"name": "Virtual-0", "x": 0, "y": 0, "width": 960, "height": 540},
                {"name": "Virtual-1", "x": 960, "y": 0, "width": 960, "height": 540},
            ],
        )
        self.env = os.environ.copy()
        for key in (
            "DISPLAY",
            "WAYLAND_DISPLAY",
            "WAYLAND_SOCKET",
            "DBUS_SESSION_BUS_ADDRESS",
            "QML_IMPORT_PATH",
            "QML2_IMPORT_PATH",
            "GALACTIC_CHAOS_TOPOLOGY",
            "GALACTIC_CHAOS_TOPOLOGY_JSON",
            "GALACTIC_CHAOS_SPEED",
            "GALACTIC_CHAOS_SEED",
        ):
            self.env.pop(key, None)
        self.env.update(
            {
                "HOME": str(self.home),
                "XDG_RUNTIME_DIR": str(self.runtime),
                "XDG_DATA_HOME": str(self.home / "data"),
                "XDG_CONFIG_HOME": str(self.home / "config"),
                "XDG_STATE_HOME": str(self.home / "state"),
                "XDG_CACHE_HOME": str(self.home / "cache"),
                "XDG_CONFIG_DIRS": "/etc/xdg",
                "DBUS_SESSION_BUS_ADDRESS": "disabled:",
                "QT_QPA_PLATFORM": f"offscreen:configfile={self.screens}",
                "QT_QUICK_BACKEND": "software",
                "QT_NO_XDG_DESKTOP_PORTAL": "1",
            }
        )

    def run_probe(self, *args: str, platform: str | None = None,
                  timeout: int = 15):
        env = self.env.copy()
        if platform is not None:
            env["QT_QPA_PLATFORM"] = platform
        return subprocess.run(
            [str(PROBE), *BASE_ARGS, *args],
            capture_output=True,
            text=True,
            env=env,
            timeout=timeout,
            check=False,
        )

    def assert_no_window_or_result(self, result) -> None:
        output = result.stdout + result.stderr
        self.assertNotIn("view 0 shown", output)
        self.assertNotIn("RESULT ", result.stdout)

    def result_payload(self, result) -> dict:
        lines = [
            line[len("RESULT "):]
            for line in result.stdout.splitlines()
            if line.startswith("RESULT ")
        ]
        self.assertEqual(len(lines), 1, result.stdout)
        return json.loads(lines[0])

    def test_missing_screen_value_is_rejected(self) -> None:
        result = self.run_probe("--screen")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--screen needs a value", result.stderr)
        self.assert_no_window_or_result(result)

    def test_empty_screen_name_is_rejected_before_any_window(self) -> None:
        result = self.run_probe("--screen", "")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--screen needs a non-empty output name", result.stderr)
        self.assert_no_window_or_result(result)

    def test_unknown_screen_is_rejected_before_any_window(self) -> None:
        result = self.run_probe("--screen", "DP-3")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("screen 'DP-3' not found", result.stderr)
        self.assertIn("Qt sees 'Virtual-0', 'Virtual-1'", result.stderr)
        self.assert_no_window_or_result(result)

    def test_ambiguous_screen_name_is_rejected_before_any_window(self) -> None:
        duplicate = self.write_screens(
            "duplicate.json",
            [
                {"name": "Virtual-0", "x": 0, "y": 0, "width": 960, "height": 540},
                {"name": "Virtual-0", "x": 960, "y": 0, "width": 960, "height": 540},
            ],
        )
        result = self.run_probe(
            "--screen", "Virtual-0",
            platform=f"offscreen:configfile={duplicate}",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(
            "screen 'Virtual-0' is ambiguous: 2 Qt screens share that name",
            result.stderr,
        )
        self.assert_no_window_or_result(result)

    def test_named_second_output_selects_only_that_screen(self) -> None:
        result = self.run_probe(
            "--screen", "Virtual-1", "--warmup", "0", "--duration", "0",
            "--quality", "0", "--label", "cli-named",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("view 0 shown on Virtual-1", result.stderr)
        payload = self.result_payload(result)
        self.assertEqual(payload["outputs"], 1)
        self.assertEqual(payload["label"], "cli-named")
        self.assertEqual(len(payload["views"]), 1)
        self.assertEqual(payload["views"][0]["screen"], "Virtual-1")
        self.assertEqual(payload["views"][0]["logical_width"], 960)
        self.assertEqual(payload["views"][0]["logical_height"], 540)

    def test_screen_with_multiple_outputs_is_rejected(self) -> None:
        result = self.run_probe("--screen", "DP-3", "--outputs", "2")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--screen selects a single output", result.stderr)
        self.assertIn("--outputs 2", result.stderr)
        self.assert_no_window_or_result(result)

    def test_screen_with_capture_is_rejected(self) -> None:
        capture = self.home / "capture.json"
        result = self.run_probe(
            "--screen", "Virtual-1", "--capture", str(capture),
            "--capture-timeout", "100",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--screen cannot be combined with --capture", result.stderr)
        self.assertNotIn("service never became Ready", result.stderr)
        self.assertFalse(capture.exists())
        self.assert_no_window_or_result(result)

    def test_screen_value_named_capture_does_not_enter_capture_mode(self) -> None:
        result = self.run_probe(
            "--screen", "--capture", "--capture-timeout", "100",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("screen '--capture' not found", result.stderr)
        self.assertNotIn("service never became Ready", result.stderr)
        self.assert_no_window_or_result(result)

    def test_empty_capture_path_is_rejected_before_service(self) -> None:
        result = self.run_probe("--capture", "", "--capture-timeout", "100")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--capture needs a non-empty output path", result.stderr)
        self.assertNotIn("service never became Ready", result.stderr)
        self.assert_no_window_or_result(result)

    def test_repeated_screen_option_is_rejected(self) -> None:
        result = self.run_probe(
            "--screen", "Virtual-0", "--screen", "Virtual-1",
            "--warmup", "0", "--duration", "0",
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--screen may only be specified once", result.stderr)
        self.assert_no_window_or_result(result)

    def test_qt_platform_option_remains_compatible_without_screen(self) -> None:
        result = self.run_probe(
            "-platform", "offscreen",
            "--warmup", "0", "--duration", "0",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("view 0 shown on ", result.stderr)
        payload = self.result_payload(result)
        self.assertEqual(payload["views"][0]["screen"], "")

    def test_default_single_output_selection_is_unchanged(self) -> None:
        result = self.run_probe(
            "--outputs", "1", "--warmup", "0", "--duration", "0",
            "--quality", "0", "--label", "cli-default",
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("view 0 shown on Virtual-0", result.stderr)
        payload = self.result_payload(result)
        self.assertEqual(payload["outputs"], 1)
        self.assertEqual(payload["label"], "cli-default")
        self.assertEqual(len(payload["views"]), 1)
        self.assertEqual(payload["views"][0]["screen"], "Virtual-0")

    def test_default_multiple_outputs_still_fails_closed_when_short(self) -> None:
        result = self.run_probe("--outputs", "3")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("wanted 3 output(s), Qt sees 2", result.stderr)
        self.assert_no_window_or_result(result)


if __name__ == "__main__":
    unittest.main()
