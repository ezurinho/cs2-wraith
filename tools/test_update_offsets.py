#!/usr/bin/env python3
"""Offline tests for tools/update_offsets.py. No network, no game."""

from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import update_offsets as uo  # noqa: E402


def fake_dump(classes: dict) -> tuple[dict, dict]:
    offsets_raw = {
        "client.dll": {
            key: 0x1000 + i
            for i, key in enumerate(uo.CLIENT_OFFSETS + uo.CLIENT_OPTIONAL)
        }
    }
    client_raw = {"client.dll": {"classes": classes}}
    return offsets_raw, client_raw


def all_fields_classes() -> dict:
    classes: dict = {}
    for table in (uo.REQUIRED_FIELDS, uo.OPTIONAL_FIELDS):
        for cls, names in table.items():
            node = classes.setdefault(cls, {"fields": {}, "parent": None})
            for i, name in enumerate(names):
                node["fields"][name] = 0x100 + i
    return classes


class ResolveFieldTests(unittest.TestCase):
    def test_child_overrides_parent(self):
        classes = {
            "Base": {"fields": {"m_x": 4}, "parent": None},
            "Child": {"fields": {"m_x": 8}, "parent": "Base"},
        }
        self.assertEqual(uo.resolve_field(classes, "Child", "m_x"), 8)

    def test_walks_parent_chain(self):
        classes = {
            "Base": {"fields": {"m_x": 4}, "parent": None},
            "Child": {"fields": {}, "parent": "Base"},
        }
        self.assertEqual(uo.resolve_field(classes, "Child", "m_x"), 4)

    def test_missing_field_raises(self):
        with self.assertRaises(KeyError):
            uo.resolve_field({"A": {"fields": {}, "parent": None}}, "A", "m_nope")

    def test_cycle_raises(self):
        classes = {
            "A": {"fields": {}, "parent": "B"},
            "B": {"fields": {}, "parent": "A"},
        }
        with self.assertRaises(KeyError):
            uo.resolve_field(classes, "A", "m_x")


class BuildTests(unittest.TestCase):
    def test_full_dump_builds_all_fields(self):
        offsets_raw, client_raw = fake_dump(all_fields_classes())
        warnings: list[str] = []
        data = uo.build(offsets_raw, client_raw, warnings)
        self.assertEqual(warnings, [])
        expected = {
            f"{cls}.{name}"
            for table in (uo.REQUIRED_FIELDS, uo.OPTIONAL_FIELDS)
            for cls, names in table.items()
            for name in names
        }
        self.assertEqual(set(data["fields"]), expected)
        self.assertEqual(set(data["client"]), set(uo.CLIENT_OFFSETS) | set(uo.CLIENT_OPTIONAL))
        self.assertEqual(data["relative"], uo.RELATIVE)
        self.assertEqual(data["source"], "https://github.com/a2x/cs2-dumper")

    def test_missing_optional_field_is_skipped_with_warning(self):
        classes = all_fields_classes()
        del classes["C_CSPlayerPawn"]["fields"]["m_flFlashDuration"]
        offsets_raw, client_raw = fake_dump(classes)
        warnings: list[str] = []
        data = uo.build(offsets_raw, client_raw, warnings)
        self.assertNotIn("C_CSPlayerPawn.m_flFlashDuration", data["fields"])
        self.assertEqual(len(warnings), 1)
        self.assertIn("m_flFlashDuration", warnings[0])
        self.assertIn("C_CSPlayerPawn.m_iHealth", data["fields"])

    def test_missing_required_field_fails(self):
        classes = all_fields_classes()
        del classes["C_CSPlayerPawn"]["fields"]["m_iHealth"]
        offsets_raw, client_raw = fake_dump(classes)
        with self.assertRaises(KeyError):
            uo.build(offsets_raw, client_raw)

    def test_missing_client_offset_fails(self):
        offsets_raw, client_raw = fake_dump(all_fields_classes())
        del offsets_raw["client.dll"]["dwEntityList"]
        with self.assertRaises(KeyError):
            uo.build(offsets_raw, client_raw)

    def test_missing_optional_client_offset_is_skipped_with_warning(self):
        offsets_raw, client_raw = fake_dump(all_fields_classes())
        del offsets_raw["client.dll"]["dwGameRules"]
        warnings: list[str] = []
        data = uo.build(offsets_raw, client_raw, warnings)
        self.assertNotIn("dwGameRules", data["client"])
        self.assertEqual(len(warnings), 1)
        self.assertIn("dwGameRules", warnings[0])

    def test_missing_class_fails(self):
        classes = all_fields_classes()
        del classes["C_PlantedC4"]
        offsets_raw, client_raw = fake_dump(classes)
        with self.assertRaises(KeyError):
            uo.build(offsets_raw, client_raw)


class RepoSyncTests(unittest.TestCase):
    def test_generator_fields_match_shipped_offsets(self):
        raw = (ROOT / "offsets.json").read_bytes()
        self.assertNotIn(b"\r\n", raw, "offsets.json must use LF line endings")
        shipped = json.loads(raw.decode("utf-8"))
        expected = {
            f"{cls}.{name}"
            for table in (uo.REQUIRED_FIELDS, uo.OPTIONAL_FIELDS)
            for cls, names in table.items()
            for name in names
        }
        self.assertEqual(set(shipped["fields"]), expected)
        self.assertEqual(set(shipped["client"]), set(uo.CLIENT_OFFSETS) | set(uo.CLIENT_OPTIONAL))
        self.assertEqual(shipped["relative"], uo.RELATIVE)

    def test_generator_matches_cpp_loader(self):
        cpp = (ROOT / "src" / "offsets.cpp").read_text(encoding="utf-8")
        required = set(re.findall(r'pullField\(fields,\s*"([^"]+)"', cpp))
        optional = set(re.findall(r'pullFieldOptional\(fields,\s*"([^"]+)"', cpp))
        optional_client = set(re.findall(r'pullClientOptional\(client,\s*"([^"]+)"', cpp))
        gen_required = {
            f"{cls}.{name}"
            for cls, names in uo.REQUIRED_FIELDS.items()
            for name in names
        }
        gen_optional = {
            f"{cls}.{name}"
            for cls, names in uo.OPTIONAL_FIELDS.items()
            for name in names
        }
        self.assertEqual(gen_required, required)
        self.assertEqual(gen_optional, optional)
        self.assertEqual(set(uo.CLIENT_OPTIONAL), optional_client)


if __name__ == "__main__":
    unittest.main()
