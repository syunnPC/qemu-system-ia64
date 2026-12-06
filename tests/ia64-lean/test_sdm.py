# SPDX-License-Identifier: GPL-2.0-or-later
"""Tests of wrapped instruction-format columns in pinned SDM extraction."""

import unittest
from pathlib import Path

from sdm import extract_sections, native_format_rows, read_catalog, replacement_formats, section_headings


class NativeFormatTests(unittest.TestCase):
    def test_wrapped_load_form_keeps_both_adjacent_rows(self):
        rows = """
                 (qp) ld16.ldhint r1, ar.csd = [r3]             sixteen_byte_form                  M2
                 (qp) ld16.acq.ldhint r1, ar.csd = [r3]        sixteen_byte_form, acquire_form,
                                                              no_base_update_form                  M2
                 (qp) ld8.fill.ldhint r1 = [r3]                fill_form, no_base_update_form       M2
        """
        self.assertEqual(list(native_format_rows(rows, 151)),
                         [("ld16.ldhint", "M2"), ("ld16.acq.ldhint", "M2"),
                          ("ld8.fill.ldhint", "M2")])

    def test_unterminated_format_row_cannot_skip_to_next_form(self):
        rows = """
                 (qp) ld16.acq.ldhint r1, ar.csd = [r3]        sixteen_byte_form, acquire_form,
                 (qp) ld8.fill.ldhint r1 = [r3]                fill_form, no_base_update_form       M2
        """
        with self.assertRaisesRegex(ValueError, "incomplete native Format row on page 3:151"):
            list(native_format_rows(rows, 151))


class NativeUpdateTests(unittest.TestCase):
    def test_second_blank_brl_format_is_not_a_format_row(self):
        page = """V3-B brl — Branch Long

Format:          (qp) brl.btype.bwh.ph.dh target64              X3
                 (qp) brl.btype.bwh.ph.dh b1 = target64         X4
                      brl.ph.dh target64                      pseudo-op
Format:

Description: A branch condition is evaluated.
Intel® Itanium® Architecture Software Developer’s Manual Specification Update 141
"""
        self.assertEqual(replacement_formats(page, "B"),
                         (141, [("brl.btype.bwh.ph.dh", "X3"),
                                ("brl.btype.bwh.ph.dh", "X4"), ("brl.ph.dh", "pseudo-op")]))

    def test_effective_catalog_keeps_corrected_and_historical_encodings(self):
        snapshot = Path(__file__).with_name("sdm-index.tsv")
        effective = read_catalog(snapshot)
        base = read_catalog(snapshot, include_update=False)
        corrected = {
            "sdm-form:ld:ldsz.ldtype.ldhintx:M1:1",
            "sdm-form:ld:ldsz.ldtype.ldhint:M2:2",
            "sdm-form:st:stsz.sttype.sthintx:M4:1",
            "sdm-form:lfetch:lfetch.fault.lfhint:M13:2",
            "sdm-form:lfetch:lfetch.lftype.lfhint:M14:3",
            "sdm-form:lfetch:lfetch.lftype.lfhint:M15:4",
            "sdm-form:hint:hint.m:M49:4",
            "sdm-form:mov-dahr:mov:M50:1",
            "sdm-form:lfetch:lfetch.lfhint:M51:1",
            "sdm-form:lfetch:lfetch.count.lfhint:M52:8",
        }
        superseded = {
            "sdm-form:ld:ldsz.ldtype.ldhint:M2:1",
            "sdm-form:st:stsz.sttype.sthint:M6:1",
            "sdm-form:lfetch:lfetch.lftype.lfhint:M18:1",
        }
        self.assertLessEqual(corrected, effective.keys())
        self.assertLessEqual(superseded, base.keys())
        self.assertTrue(superseded.isdisjoint(effective))
        self.assertIn("sdm-form:hint:hint.m:M48:4", effective)


class SectionTests(unittest.TestCase):
    def test_section_at_top_of_new_contents_page_is_retained(self):
        manual = (
            "Contents\n4 Instruction Formats . . . 3:1\n"
            "  4.6 Floating-point Encodings . . . 3:1\n"
            "\f  4.6.2 Parallel Floating-point Select . . . 3:2\nFigures\n"
            "\fInstruction Formats                  4\n"
            "4.6   Floating-point Encodings\nVolume 3: Instruction Formats  3:1\n"
            "\f4.6.2   Parallel Floating-point Select\nVolume 3: Instruction Formats  3:2"
        )
        by_number = {heading.number: heading for heading in section_headings(3, manual)}
        self.assertEqual(by_number["4.6.2"].page, 2)
        self.assertTrue(by_number["4.6.2"].in_contents)

    def test_unlisted_dependency_subsection_is_recovered_from_body(self):
        manual = (
            "Contents\n5 Resource and Dependency Semantics . . . 3:1\n"
            "  5.3 Dependencies . . . 3:1\nFigures\n"
            "\fResource and Dependency Semantics     5\n"
            "5.3   Dependencies\nVolume 3: Resource and Dependency Semantics  3:1\n"
            "\f5.3.2    Read After Write\nVolume 3: Resource and Dependency Semantics  3:2"
        )
        self.assertEqual(dict(extract_sections(3, manual))["sdm-section:v3:5.3.2"], "v3 p.3:2")

    def test_repeated_chapter_numbers_keep_parts_distinct(self):
        manual = (
            "Contents\nPart I: Application Architecture Guide\n2 Model . . . 1:1\n"
            "Part II: Optimization Guide\n2 Strategy\n       . . . 1:2\nFigures\n"
            "\fModel              2\n2.1   Program State\nVolume 1, Part 1: Model      1:1\n"
            "\fStrategy           2\n2.1   Example\nVolume 1, Part 2: Strategy  1:2"
        )
        headings = {(heading.part, heading.number): heading for heading in section_headings(1, manual)}
        self.assertEqual(headings[1, "2.1"].category, "architecture")
        self.assertEqual(headings[2, "2.1"].category, "optimization-guide")
        self.assertEqual(dict(extract_sections(1, manual)), {
            "sdm-section:v1:2": "v1 p.1:1",
            "sdm-section:v1:2.1": "v1 p.1:1",
        })

    def test_printed_heading_disagrees_with_contents_page(self):
        manual = (
            "Contents\n4 Instruction Formats . . . 3:1\n"
            " 4.1 Format Summary . . . 3:2\nFigures\n"
            "\fInstruction Formats                  4\n"
            "4.1   Format Summary\nVolume 3: Instruction Formats  3:1\n"
            "\fVolume 3: Instruction Formats  3:2"
        )
        with self.assertRaisesRegex(ValueError, "4.1"):
            list(section_headings(3, manual))


    def test_body_chapter_missing_from_contents_is_recovered(self):
        manual = (
            "Contents\n4 Instruction Formats . . . 3:1\nFigures\n"
            "\fInstruction Formats                 4\nVolume 3: Instruction Formats  3:1\n"
            "\fResource and Dependency Semantics    5\n"
            "5.1   Reading and Writing Resources\nVolume 3: Resource and Dependency Semantics  3:2"
        )
        rows = dict(extract_sections(3, manual))
        self.assertEqual(rows["sdm-section:v3:5"], "v3 p.3:2")
        self.assertEqual(rows["sdm-section:v3:5.1"], "v3 p.3:2")

    def test_numbered_example_is_not_a_section(self):
        manual = (
            "Contents\n2 Base IA-32 Instruction Reference . . . 4:1\n"
            "  2.2   Instructions . . . 4:1\n"
            "  2.2.1   Layout . . . 4:1\nFigures\n"
            "\fBase IA-32 Instruction Reference       2\n"
            "2.2   Instructions\n2.2.1   Layout\n"
            "2.2.1.0.0.1   CMC—Complement Carry Flag\n"
            "Volume 4: Base IA-32 Instruction Reference  4:1"
        )
        rows = dict(extract_sections(4, manual))
        self.assertEqual(set(rows), {"sdm-section:v4:2", "sdm-section:v4:2.2", "sdm-section:v4:2.2.1"})

    def test_committed_catalog_contains_dependency_and_compatibility_sections(self):
        rows = read_catalog(Path(__file__).with_name("sdm-index.tsv"))
        self.assertEqual(rows["sdm-section:v3:4.6.2"],
                         "v3 p.3:359 | 248699-014 V3-L p.250 [PDF p.252]")
        for section in ("5.1", "5.2", "5.3", "5.3.2", "5.3.3", "5.3.4", "5.3.5", "5.4"):
            self.assertIn(f"sdm-section:v3:{section}", rows)
        self.assertIn("sdm-section:v4:4.7.1.9", rows)
        self.assertIn("sdm-section:v2:10.6.10.1.2", rows)
        self.assertFalse(any(key.startswith("sdm-section:v1-p2:") for key in rows))

    def test_spec_update_uses_body_locations_and_preserves_base_view(self):
        catalog = Path(__file__).with_name("sdm-index.tsv")
        rows = read_catalog(catalog, effective=False)
        expected = {
            "sdm-section:v3:3": "248699-014 V3-K pp.171–181",
            "sdm-section:v3:4": "248699-014 V3-L pp.181–261 [PDF pp.183–263]",
            "sdm-section:v3:5.3.2": "248699-014 V3-M p.266 [PDF p.268]",
            "sdm-section:v3:5.3.3": "248699-014 V3-M p.274 [PDF p.276]",
            "sdm-section:v3:5.3.4": "248699-014 V3-M p.279 [PDF p.281]",
            "sdm-section:v3:5.3.5": "248699-014 V3-M p.279 [PDF p.281]",
            "sdm-ia32:CPUID": "248699-014 V4-A pp.289–295 [PDF pp.291–297]",
            "sdm-section:v2:11.10": "248699-014 V2-M p.61",
            "sdm-pal:PAL_TEST_PROC": "248699-014 V2-X pp.107–109",
        }
        for key, citation in expected.items():
            self.assertTrue(rows[key].endswith(citation), key)
        base = read_catalog(catalog, effective=False, include_update=False)
        self.assertEqual(base["sdm-section:v3:4.6.2"], "v3 p.3:359")
        self.assertEqual(base["sdm-pal:PAL_TEST_PROC"], "v2 Table 11-53, index 258")
        for key in ("sdm-section:v1:4.4.6.3", "sdm-section:v2:11.10.2.5",
                    "sdm-section:v3:4.4.8.3"):
            self.assertIn(key, rows)
            self.assertNotIn(key, base)


if __name__ == "__main__":
    unittest.main()
