"""Installed wallpaper package configuration contracts (#16/#22/#43).

These tests read the package's KConfig schema and QML entry points directly,
so they do not install the package, start Plasma or build anything.
"""
from __future__ import annotations

import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
KCFG = "{http://www.kde.org/standards/kcfg/1.0}"


class PackageConfigTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.schema = ET.parse(ROOT / "package/contents/config/main.xml").getroot()
        cls.entries = {
            entry.get("name"): entry
            for entry in cls.schema.findall(f".//{KCFG}entry")
        }

    def test_quality_pin_is_private_with_automatic_default(self) -> None:
        entry = self.entries.get("QualityPin")
        self.assertIsNotNone(entry, "main.xml declares the private QualityPin entry")
        self.assertEqual(entry.get("type"), "Int")
        self.assertEqual(entry.findtext(f"{KCFG}default"), "-1")
        self.assertEqual(entry.findtext(f"{KCFG}min"), "-1")
        self.assertEqual(entry.findtext(f"{KCFG}max"), "2")

    def test_speed_settings_entry_is_preserved(self) -> None:
        entry = self.entries.get("Speed")
        self.assertIsNotNone(entry, "main.xml keeps the existing Speed entry")
        self.assertEqual(entry.get("type"), "Double")
        self.assertEqual(entry.findtext(f"{KCFG}default"), "1")
        self.assertEqual(entry.findtext(f"{KCFG}min"), "0.25")
        self.assertEqual(entry.findtext(f"{KCFG}max"), "60")

    def test_settings_page_still_exposes_only_speed(self) -> None:
        page = (ROOT / "package/contents/ui/configGeneral.qml").read_text(
            encoding="utf-8"
        )
        self.assertIn("property real cfg_speed: 1", page)
        self.assertNotIn("QualityPin", page)
        self.assertNotIn("qualityPin", page)

    def test_main_qml_binds_quality_pin_from_private_config(self) -> None:
        main = (ROOT / "package/contents/ui/main.qml").read_text(
            encoding="utf-8"
        )
        self.assertIn(
            "property int qualityPin: root.resolveQualityPin(root.configuration)",
            main,
        )
        self.assertIn("function resolveQualityPin(configuration)", main)


if __name__ == "__main__":
    unittest.main()
