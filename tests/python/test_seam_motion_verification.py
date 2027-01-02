"""Focused pixel checks for the seam-motion decorative and body verification."""
from __future__ import annotations

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CHECKER = ROOT / "runtime" / "check-plasma-parity.py"
sys.path.insert(0, str(Path(__file__).resolve().parent))
from seam_parity_fixture import write_seam_evidence  # noqa: E402


class SeamMotionVerificationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.evidence = self.base / "evidence"
        self.evidence.mkdir()
        self.refs = self.base / "references"
        self.refs.mkdir()

    def build(self, **kwargs) -> None:
        write_seam_evidence(self.evidence, self.refs, **kwargs)

    def check(self) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [sys.executable, str(CHECKER), str(self.evidence),
             "--case", "seam-motion"],
            capture_output=True, text=True, timeout=60,
        )

    def failed_lines(self, result) -> list[str]:
        return [line for line in result.stdout.splitlines()
                if line.startswith("FAIL")]

    def test_accepts_absolute_phase_sampler_lag_and_foreground_filter(self) -> None:
        self.build(
            deco_time_shift_ms=80.0,
            foreground_boxes=(
                (120, 100, 520, 360, (220, 190, 150)),
                (1380, 620, 1820, 980, (180, 185, 205)),
            ),
        )
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("dense core", result.stdout)
        self.assertIn("faint Stars", result.stdout)
        self.assertIn("distant galaxies", result.stdout)
        self.assertIn("world phase at left output right edge", result.stdout)
        self.assertIn("world phase at right output left edge", result.stdout)

    def test_accepts_extended_body_motion(self) -> None:
        self.build(
            body_state_after=(1924.013306232868, 854.2537894369779),
        )
        result = self.check()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("dense core", result.stdout)

    def test_rejects_stationary_decorative_field(self) -> None:
        self.build(deco_frozen=True)
        result = self.check()
        self.assertNotEqual(result.returncode, 0)
        failures = "\n".join(self.failed_lines(result))
        self.assertIn("decorative", failures)
        self.assertIn("faint Stars", failures)
        self.assertIn("distant galaxies", failures)

    def test_rejects_each_frozen_deep_field_layer(self) -> None:
        for layer, label in (("stars", "faint Stars"),
                             ("distant-galaxies", "distant galaxies")):
            with self.subTest(layer=layer):
                evidence = self.base / f"frozen-{layer}"
                evidence.mkdir()
                old = self.evidence
                self.evidence = evidence
                self.build(freeze_deco_layers=(layer,))
                result = self.check()
                self.evidence = old
                self.assertNotEqual(result.returncode, 0)
                failures = "\n".join(self.failed_lines(result))
                self.assertIn(f"decorative seam motion: Virtual-0 {label}",
                              failures)

    def test_rejects_wrong_direction_each_axis_and_layer(self) -> None:
        cases = (
            ("stars-y", {"stars": (1.0, -1.0)}, "faint Stars"),
            ("stars-x", {"stars": (-1.0, 1.0)}, "faint Stars"),
            ("galaxies-y", {"distant-galaxies": (1.0, -1.0)},
             "distant galaxies"),
            ("galaxies-x", {"distant-galaxies": (-1.0, 1.0)},
             "distant galaxies"),
        )
        for name, signs, label in cases:
            with self.subTest(case=name):
                evidence = self.base / f"direction-{name}"
                evidence.mkdir()
                old = self.evidence
                self.evidence = evidence
                self.build(deco_layer_signs=signs)
                result = self.check()
                self.evidence = old
                self.assertNotEqual(result.returncode, 0)
                failures = "\n".join(self.failed_lines(result))
                self.assertIn(f"decorative seam motion: Virtual-0 {label}",
                              failures)

    def test_rejects_missing_or_scaled_axis_motion(self) -> None:
        cases = (
            ("stars-y-stationary", {"stars": (1.0, 0.0)}, "faint Stars"),
            ("galaxies-y-stationary",
             {"distant-galaxies": (1.0, 0.0)}, "distant galaxies"),
            ("stars-x-half", {"stars": (0.5, 1.0)}, "faint Stars"),
        )
        for name, signs, label in cases:
            with self.subTest(case=name):
                evidence = self.base / f"axis-{name}"
                evidence.mkdir()
                old = self.evidence
                self.evidence = evidence
                self.build(deco_layer_signs=signs)
                result = self.check()
                self.evidence = old
                self.assertNotEqual(result.returncode, 0)
                failures = "\n".join(self.failed_lines(result))
                self.assertIn(f"decorative seam motion: Virtual-0 {label}",
                              failures)

    def test_rejects_shifted_seam_world_phase(self) -> None:
        self.build(phase_shift_right=(48.0, 0.0))
        result = self.check()
        self.assertNotEqual(result.returncode, 0)
        failures = "\n".join(self.failed_lines(result))
        self.assertIn("Virtual-1", failures)
        self.assertIn("decorative", failures)

    def test_rejects_stationary_body_image(self) -> None:
        self.build(
            body_state_after=(1920.013306232868 + 4.0,
                              858.2537894369779 - 3.0),
            body_image_after=(1920.013306232868, 858.2537894369779),
        )
        result = self.check()
        self.assertNotEqual(result.returncode, 0)
        failures = "\n".join(self.failed_lines(result))
        self.assertIn("dense core", failures)
        self.assertIn("seam motion", failures)

    def test_rejects_wrong_direction_body_image(self) -> None:
        old_x, old_y = 1920.013306232868, 858.2537894369779
        state_after = (old_x + 3.0, old_y - 1.0)
        cases = (
            ("both", (old_x - 3.0, old_y + 1.0)),
            ("x", (old_x - 3.0, old_y - 1.0)),
            ("y", (old_x + 3.0, old_y + 1.0)),
        )
        for name, image_after in cases:
            with self.subTest(case=name):
                evidence = self.base / f"body-{name}"
                evidence.mkdir()
                old = self.evidence
                self.evidence = evidence
                self.build(
                    body_state_after=state_after,
                    body_image_after=image_after,
                )
                result = self.check()
                self.evidence = old
                self.assertNotEqual(result.returncode, 0)
                failures = "\n".join(self.failed_lines(result))
                self.assertIn("dense core", failures)
                self.assertIn("seam motion", failures)


if __name__ == "__main__":
    unittest.main()
