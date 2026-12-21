"""Host tests for the read-only TrueType oracle; no bundled font bytes."""
from __future__ import annotations

import os
import struct
from pathlib import Path
import unittest

from ttf_metrics import FontFormatError, TrueTypeFont


def system_font() -> Path | None:
    windir = os.environ.get("WINDIR")
    if not windir:
        return None
    candidates = [Path(windir) / "Fonts" / name for name in ("arial.ttf", "segoeui.ttf")]
    return next((p for p in candidates if p.is_file()), None)


def synthetic_font(fmt: int = 12) -> tuple[bytearray, dict[str, int], int]:
    head = bytearray(54)
    struct.pack_into(">H", head, 18, 1000)
    hhea = bytearray(36)
    struct.pack_into(">hhh", hhea, 4, 800, -200, 50)
    struct.pack_into(">H", hhea, 34, 2)
    if fmt == 12:
        sub = struct.pack(">HHIIIIII", 12, 0, 28, 0, 1, 65, 65, 1)
        encoding = 10
    else:
        sub = struct.pack(">17H", 4, 34, 0, 4, 4, 1, 0, 65, 0xFFFF, 0,
                          65, 0xFFFF, 0, 1, 4, 0, 1)
        encoding = 1
    tables = {
        "head": head, "hhea": hhea, "maxp": struct.pack(">IH", 0x10000, 3),
        "hmtx": struct.pack(">5H", 500, 0, 600, 0, 0),
        "cmap": struct.pack(">HHHHI", 0, 1, 3, encoding, 12) + sub,
        "loca": struct.pack(">4H", 0, 0, 5, 5),
        "glyf": struct.pack(">5h", 1, -10, 0, 500, 700),
    }
    data = bytearray(12 + 16 * len(tables))
    struct.pack_into(">IH", data, 0, 0x10000, len(tables))
    records = {}
    offsets = {}
    for index, (tag, contents) in enumerate(tables.items()):
        while len(data) % 4:
            data.append(0)
        rec = 12 + index * 16
        records[tag] = rec
        offsets[tag] = len(data)
        struct.pack_into(">4sIII", data, rec, tag.encode("ascii"), 0, len(data), len(contents))
        data.extend(contents)
    return data, records, offsets["cmap"] + 12


class SyntheticFontTests(unittest.TestCase):
    def test_metrics_and_both_cmap_formats(self):
        for fmt in (4, 12):
            data, _, _ = synthetic_font(fmt)
            font = TrueTypeFont(bytes(data))
            with self.subTest(fmt=fmt):
                self.assertEqual((font.metrics.units_per_em, font.metrics.ascender,
                                  font.metrics.descender, font.metrics.line_gap), (1000, 800, -200, 50))
                self.assertEqual(font.glyph_id(65), 1)
                self.assertEqual(font.glyph_id(66), 0)
                self.assertEqual([font.advance(i) for i in range(3)], [500, 600, 600])
                self.assertEqual(font.bounds(1), (-10, 0, 500, 700))
                self.assertEqual(font.bounds(2), (0, 0, 0, 0))

    def test_short_or_missing_tables_and_subtable_headers(self):
        for fmt in (4, 12):
            for tag, length in (("hmtx", 0), ("hmtx", 8), ("cmap", 4), ("loca", 0), ("cmap", 16)):
                data, records, _ = synthetic_font(fmt)
                struct.pack_into(">I", data, records[tag] + 12, length)
                with self.subTest(fmt=fmt, tag=tag, length=length), self.assertRaises(FontFormatError):
                    TrueTypeFont(bytes(data))
        for tag in ("hmtx", "cmap", "loca"):
            data, records, _ = synthetic_font()
            data[records[tag]:records[tag] + 4] = b"junk"
            with self.subTest(tag=tag), self.assertRaises(FontFormatError):
                TrueTypeFont(bytes(data))

    def test_cmap_mapping_cannot_escape_subtable_or_glyph_count(self):
        data, _, sub = synthetic_font(4)
        struct.pack_into(">H", data, sub + 28, 0xFFFE)
        with self.assertRaises(FontFormatError):
            TrueTypeFont(bytes(data)).glyph_id(65)
        data, _, sub = synthetic_font(12)
        struct.pack_into(">I", data, sub + 24, 65537)
        self.assertEqual(TrueTypeFont(bytes(data)).glyph_id(65), 0)


class TrueTypeMetricsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.path = system_font()
        if cls.path is None:
            raise unittest.SkipTest("no read-only system TrueType sample available")
        cls.data = cls.path.read_bytes()
        cls.font = TrueTypeFont(cls.data)

    def test_real_header_and_vertical_metrics(self):
        m = self.font.metrics
        self.assertGreaterEqual(m.units_per_em, 16)
        self.assertLessEqual(m.units_per_em, 16384)
        self.assertGreater(m.num_glyphs, 0)
        self.assertGreater(m.ascender, 0)
        self.assertLessEqual(m.descender, 0)
        self.assertGreater(len(self.font.tables), 5)
        self.assertNotEqual(self.font.glyph_id(ord("A")), 0)

    def test_ascii_advances_are_real_font_values(self):
        glyphs = [self.font.glyph_id(ord(c)) for c in "AVifi 0123"]
        self.assertTrue(all(g > 0 for g in glyphs))
        advances = [self.font.advance(g) for g in glyphs]
        self.assertTrue(all(0 < a <= self.font.units_per_em * 2 for a in advances))
        self.assertNotEqual(advances[0], advances[3])  # A and i have distinct real advances
        a_bounds = self.font.bounds(glyphs[0])
        self.assertLess(a_bounds[0], a_bounds[2])
        self.assertLess(a_bounds[1], a_bounds[3])

    def test_unknown_and_invalid_codepoints(self):
        self.assertEqual(self.font.glyph_id(0x10FFFE), 0)
        with self.assertRaises(ValueError):
            self.font.glyph_id(-1)
        with self.assertRaises(ValueError):
            self.font.glyph_id(0x110000)
        with self.assertRaises(IndexError):
            self.font.advance(self.font.num_glyphs)

    def test_malformed_inputs_fail_without_host_overread(self):
        for bad in (b"", self.data[:8], b"NOTFONT" + self.data[7:]):
            with self.assertRaises(FontFormatError):
                TrueTypeFont(bad)
        # A directory record pointing outside the supplied span must fail.
        corrupt = bytearray(self.data)
        corrupt[12 + 8:12 + 16] = b"\xff\xff\xff\xf0\xff\xff\xff\xf0"
        with self.assertRaises(FontFormatError):
            TrueTypeFont(bytes(corrupt))

    def test_declared_table_lengths_are_hard_boundaries(self):
        for tag in (b"hmtx", b"cmap", b"loca"):
            mutated = bytearray(self.data)
            count = int.from_bytes(mutated[4:6], "big")
            rec = next(12 + i * 16 for i in range(count)
                       if mutated[12 + i * 16:16 + i * 16] == tag)
            mutated[rec + 12:rec + 16] = b"\0\0\0\0"
            with self.subTest(tag=tag), self.assertRaises(FontFormatError):
                TrueTypeFont(bytes(mutated))
        # A format-12 subtable cannot read groups beyond its own declared length.
        mutated = bytearray(self.data)
        cmap_rec = next(12 + i * 16 for i in range(int.from_bytes(mutated[4:6], "big"))
                        if mutated[12 + i * 16:16 + i * 16] == b"cmap")
        cmap_off = int.from_bytes(mutated[cmap_rec + 8:cmap_rec + 12], "big")
        nrec = int.from_bytes(mutated[cmap_off + 2:cmap_off + 4], "big")
        for i in range(nrec):
            r = cmap_off + 4 + i * 8
            sub = cmap_off + int.from_bytes(mutated[r + 4:r + 8], "big")
            if int.from_bytes(mutated[sub:sub + 2], "big") == 12:
                mutated[sub + 4:sub + 8] = (20).to_bytes(4, "big")
                with self.assertRaises(FontFormatError):
                    TrueTypeFont(bytes(mutated))
                break
        else:
            self.skipTest("sample has no format-12 cmap")


if __name__ == "__main__":
    unittest.main()
