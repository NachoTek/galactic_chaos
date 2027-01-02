"""Focused tests for the motion-capture reference tick contract.

These tests stub the session bus, PlasmaShell and capture functions, so they
do not start Plasma, touch a live D-Bus session or depend on a GPU.
"""
from __future__ import annotations

import importlib.util
import json
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / "runtime"
CAPTURE = RUNTIME / "capture-motion.py"

SINGLE_VIEW = [
    {"id": "Virtual-0", "x": 0, "y": 0, "width": 1920, "height": 1080, "dpr": 1}
]
DUAL_VIEWS = SINGLE_VIEW + [
    {"id": "Virtual-1", "x": 1920, "y": 0, "width": 1920, "height": 1080, "dpr": 1}
]
TRIPLE_VIEWS = DUAL_VIEWS + [
    {"id": "Virtual-2", "x": 3840, "y": 0, "width": 1920, "height": 1080, "dpr": 1}
]


def load_capture_motion():
    dbus_stub = types.ModuleType("dbus")
    with mock.patch.dict(sys.modules, {"dbus": dbus_stub}), mock.patch.object(
        sys, "path", [str(RUNTIME), *sys.path]
    ):
        spec = importlib.util.spec_from_file_location("capture_motion", CAPTURE)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
    return module


class FakeWorld:
    def __init__(self, start_tick: int = 0, reject: tuple[int, ...] = ()):
        self.tick = start_tick
        self.rejected = set(reject)
        self.capture_calls: list[int] = []
        self.speed_calls: list[float] = []

    def SetSpeed(self, speed):
        self.speed_calls.append(float(speed))
        return True

    def SetCaptureTick(self, tick):
        tick = int(tick)
        self.capture_calls.append(tick)
        if tick in self.rejected:
            return False
        if tick:
            self.tick = tick
        return True

    def SnapshotRender(self, **kwargs):
        return {
            "tick": self.tick,
            "elapsedUsec": self.tick * 1_000_000 // 120,
            "objects": [],
        }


class FakeBus:
    def __init__(self, module, world):
        self.module = module
        self.world = world
        self.plasma = object()

    def get_object(self, service, path):
        if service == self.module.WORLD_BUS:
            return self.world
        return self.plasma


class FakeDBus:
    def __init__(self, module, world):
        self.bus = FakeBus(module, world)

    def SessionBus(self):
        return self.bus

    def Interface(self, obj, interface):
        return obj


class CaptureMotionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.module = load_capture_motion()

    def run_capture(
        self,
        views,
        *,
        speed: float = 1.0,
        seconds: float = 5.0,
        freeze: bool = False,
        start_tick: int = 0,
        reject: tuple[int, ...] = (),
        world=None,
    ):
        world = world or FakeWorld(start_tick=start_tick, reject=reject)
        captured = []
        with tempfile.TemporaryDirectory(prefix="gc-capture-motion-") as tmp:
            base = Path(tmp)
            topology = base / "topology.json"
            topology.write_text(json.dumps(views) + "\n", encoding="utf-8")
            evidence = base / "evidence"
            evidence.mkdir()
            argv = [
                str(CAPTURE),
                "--topology",
                str(topology),
                "--evidence",
                str(evidence),
                "--speed",
                str(speed),
                "--seconds",
                str(seconds),
            ]
            if freeze:
                argv.append("--freeze")
            opened = []

            def topology_file(path):
                handle = open(path, encoding="utf-8")
                opened.append(handle)
                return handle

            fake_time = types.SimpleNamespace(monotonic=lambda: 100.0, sleep=lambda _: None)
            with mock.patch.object(sys, "argv", argv), mock.patch.object(
                self.module, "dbus", FakeDBus(self.module, world)
            ), mock.patch.object(
                self.module,
                "capture_state",
                lambda _w, _p, _v, _e, tick, label, deadline: captured.append(
                    (int(tick), label, deadline - 100.0)
                ),
            ), mock.patch.object(self.module, "time", fake_time), mock.patch.object(
                self.module.argparse, "FileType", lambda *a, **k: topology_file
            ):
                try:
                    self.module.main()
                finally:
                    for handle in opened:
                        handle.close()
        return world, captured

    def test_single_1080p_reference_uses_tick_3000_and_interval_5s(self):
        world, captured = self.run_capture(SINGLE_VIEW)
        self.assertEqual(captured, [(3000, "motion-before", 45.0), (3600, "motion-after", 30.0)])
        self.assertEqual(world.capture_calls, [3000, 3600, 0])
        self.assertEqual(world.speed_calls, [1.0, 1.0])

    def test_dual_1080p_reference_keeps_tick_1479_and_interval_5s(self):
        world, captured = self.run_capture(DUAL_VIEWS)
        self.assertEqual(captured, [(1479, "motion-before", 45.0), (2079, "motion-after", 30.0)])
        self.assertEqual(world.capture_calls, [1479, 2079, 0])

    def test_more_than_two_1080p_views_keep_the_existing_1479_reference(self):
        world, captured = self.run_capture(TRIPLE_VIEWS)
        self.assertEqual(captured, [(1479, "motion-before", 45.0), (2079, "motion-after", 30.0)])
        self.assertEqual(world.capture_calls, [1479, 2079, 0])

    def test_other_speed_interval_and_windows_arm_future_ticks(self):
        cases = [
            ("speed", SINGLE_VIEW, 2.0, 5.0, [(620, "motion-before", 20.0),
                                              (1820, "motion-after", 30.0)]),
            ("interval", SINGLE_VIEW, 1.0, 10.0, [(560, "motion-before", 20.0),
                                                  (1760, "motion-after", 40.0)]),
            ("window", [{"id": "Virtual-0", "x": 0, "y": 0, "width": 1280,
                         "height": 800, "dpr": 1}], 1.0, 5.0,
             [(560, "motion-before", 20.0), (1160, "motion-after", 30.0)]),
            ("dpr", [{"id": "Virtual-0", "x": 0, "y": 0, "width": 1920,
                      "height": 1080, "dpr": 2}], 1.0, 5.0,
             [(560, "motion-before", 20.0), (1160, "motion-after", 30.0)]),
        ]
        for name, views, speed, seconds, expected in cases:
            with self.subTest(name=name):
                world, captured = self.run_capture(
                    views, speed=speed, seconds=seconds, start_tick=500
                )
                self.assertEqual(captured, expected)
                self.assertEqual(world.capture_calls, [expected[0][0], expected[1][0], 0])

    def test_frozen_single_reference_captures_same_tick(self):
        world, captured = self.run_capture(SINGLE_VIEW, freeze=True)
        self.assertEqual(captured, [(3000, "motion-before", 45.0),
                                    (3000, "motion-after", 30.0)])
        self.assertEqual(world.capture_calls, [3000, 0])

    def test_rejected_reference_tick_falls_back_and_keeps_45s_deadline(self):
        world, captured = self.run_capture(SINGLE_VIEW, reject=(3000,))
        self.assertEqual(captured, [(60, "motion-before", 45.0),
                                    (660, "motion-after", 30.0)])
        self.assertEqual(world.capture_calls, [3000, 60, 660, 0])


if __name__ == "__main__":
    unittest.main()
