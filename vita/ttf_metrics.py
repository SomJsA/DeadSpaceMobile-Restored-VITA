"""Read-only TrueType metrics oracle for the Vita CGDataProvider/CGFont HLE.

No font bytes are bundled.  Callers supply data from a system font or from a
guest data provider.  All table offsets are checked against the supplied span.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass


class FontFormatError(ValueError):
    pass


@dataclass(frozen=True)
class FontMetrics:
    units_per_em: int
    ascender: int
    descender: int
    line_gap: int
    num_glyphs: int


class TrueTypeFont:
    def __init__(self, data: bytes):
        self.data = memoryview(data)
        if len(self.data) < 12:
            raise FontFormatError("truncated sfnt header")
        sfnt = bytes(self.data[:4])
        if sfnt not in (b"\x00\x01\x00\x00", b"true", b"OTTO"):
            raise FontFormatError("not a TrueType/OpenType sfnt")
        count = self.u16(4)
        self.tables: dict[str, tuple[int, int]] = {}
        for index in range(count):
            rec = 12 + index * 16
            if rec + 16 > len(self.data):
                raise FontFormatError("truncated directory")
            tag = bytes(self.data[rec:rec + 4]).decode("latin1")
            offset, length = struct.unpack_from(">II", self.data, rec + 8)
            if offset > len(self.data) or length > len(self.data) - offset:
                raise FontFormatError(f"table out of range: {tag}")
            if tag in self.tables:
                raise FontFormatError(f"duplicate table: {tag}")
            self.tables[tag] = (offset, length)
        head = self._table("head", 54)
        self.units_per_em = self._u16_at(head + 18)
        self.index_to_loc_format = struct.unpack_from(">h", self.data, head + 50)[0]
        if self.units_per_em == 0:
            raise FontFormatError("zero unitsPerEm")
        hhea = self._table("hhea", 36)
        self.ascender, self.descender, self.line_gap = struct.unpack_from(">hhh", self.data, hhea + 4)
        self.hhea_number_of_hmetrics = self._u16_at(hhea + 34)
        maxp = self._table("maxp", 6)
        self.num_glyphs = self._u16_at(maxp + 4)
        hmtx = self._table("hmtx", 0)
        hmtx_len = self.tables["hmtx"][1]
        if self.hhea_number_of_hmetrics == 0 or self.hhea_number_of_hmetrics > self.num_glyphs:
            raise FontFormatError("invalid numberOfHMetrics")
        needed = (self.hhea_number_of_hmetrics * 4
                  + (self.num_glyphs - self.hhea_number_of_hmetrics) * 2)
        if needed > hmtx_len:
            raise FontFormatError("truncated hmtx advances")
        self._advances = [self._u16_at(hmtx + 4 * i) for i in range(self.hhea_number_of_hmetrics)]
        cmap = self._table("cmap", 4)
        cmap_len = self.tables["cmap"][1]
        self._cmap_end = cmap + cmap_len
        self._cmap = self._choose_cmap(cmap)
        if "loca" in self.tables or "glyf" in self.tables:
            self._table("loca", 0)
            loca_len = self.tables["loca"][1]
            self._table("glyf", 0)
            if self.index_to_loc_format not in (0, 1):
                raise FontFormatError("invalid loca format")
            if loca_len < (self.num_glyphs + 1) * (2 if self.index_to_loc_format == 0 else 4):
                raise FontFormatError("short loca table")
        self._cached_metrics = FontMetrics(self.units_per_em, self.ascender, self.descender,
                                           self.line_gap, self.num_glyphs)

    def _table(self, tag: str, minimum: int) -> int:
        if tag not in self.tables:
            raise FontFormatError(f"missing required table: {tag}")
        offset, length = self.tables[tag]
        if length < minimum:
            raise FontFormatError(f"short table: {tag}")
        return offset

    def u16(self, offset: int) -> int:
        if offset < 0 or offset + 2 > len(self.data):
            raise FontFormatError("u16 outside data")
        return struct.unpack_from(">H", self.data, offset)[0]

    def _u16_at(self, offset: int) -> int:
        return self.u16(offset)

    def _choose_cmap(self, cmap: int) -> tuple[int, int]:
        count = self._u16_at(cmap + 2)
        records_end = cmap + 4 + count * 8
        if records_end > self._cmap_end:
            raise FontFormatError("truncated cmap encoding records")
        candidates = []
        for i in range(count):
            rec = cmap + 4 + i * 8
            if rec + 8 > self._cmap_end:
                raise FontFormatError("truncated cmap encoding records")
            platform, encoding, offset = struct.unpack_from(">HHI", self.data, rec)
            sub = cmap + offset
            if sub < records_end or sub + 4 > self._cmap_end:
                raise FontFormatError("cmap subtable outside data")
            fmt = self._u16_at(sub)
            declared = 0
            if fmt == 12:
                if sub + 16 > self._cmap_end:
                    raise FontFormatError("short cmap format 12 header")
                declared = struct.unpack_from(">I", self.data, sub + 4)[0]
                groups = struct.unpack_from(">I", self.data, sub + 12)[0]
                if declared < 16 or sub + declared > self._cmap_end or 16 + groups * 12 > declared:
                    raise FontFormatError("invalid cmap format 12 bounds")
            elif fmt == 4:
                if sub + 14 > self._cmap_end:
                    raise FontFormatError("short cmap format 4 header")
                declared = self._u16_at(sub + 2)
                seg_count_x2 = self._u16_at(sub + 6)
                segs = seg_count_x2 // 2
                if (not segs or seg_count_x2 % 2 or declared < 16
                        or sub + declared > self._cmap_end or 16 + segs * 8 > declared):
                    raise FontFormatError("invalid cmap format 4 bounds")
            if fmt == 12 and (platform == 0 or (platform == 3 and encoding == 10)):
                candidates.append((0, fmt, sub, declared))
            elif fmt == 4 and (platform == 0 or (platform == 3 and encoding == 1)):
                candidates.append((1, fmt, sub, declared))
        if not candidates:
            raise FontFormatError("no supported Unicode cmap")
        _, fmt, sub, declared = min(candidates, key=lambda item: item[0])
        self._cmap_end = sub + declared
        return sub, fmt

    @property
    def metrics(self) -> FontMetrics:
        return self._cached_metrics

    def glyph_id(self, codepoint: int) -> int:
        if not 0 <= codepoint <= 0x10FFFF:
            raise ValueError("invalid Unicode scalar")
        sub, fmt = self._cmap
        if fmt == 12:
            count = struct.unpack_from(">I", self.data, sub + 12)[0]
            if sub + 16 + count * 12 > self._cmap_end:
                raise FontFormatError("truncated cmap format 12 groups")
            lo, hi = 0, count
            while lo < hi:
                mid = (lo + hi) // 2
                start, end, gid = struct.unpack_from(">III", self.data, sub + 16 + mid * 12)
                if codepoint < start:
                    hi = mid
                elif codepoint > end:
                    lo = mid + 1
                else:
                    glyph = gid + codepoint - start
                    return glyph if glyph < self.num_glyphs else 0
            return 0
        # Format 4 counts are 16-bit; codepoints outside BMP map to missing.
        if codepoint > 0xFFFF:
            return 0
        seg_count = self._u16_at(sub + 6) // 2
        end_base = sub + 14
        start_base = end_base + seg_count * 2 + 2
        delta_base = start_base + seg_count * 2
        range_base = delta_base + seg_count * 2
        if range_base + seg_count * 2 > self._cmap_end:
            raise FontFormatError("truncated cmap format 4")
        for i in range(seg_count):
            end = self._u16_at(end_base + i * 2)
            if codepoint > end:
                continue
            start = self._u16_at(start_base + i * 2)
            if codepoint < start:
                return 0
            delta = self._u16_at(delta_base + i * 2)
            ro = self._u16_at(range_base + i * 2)
            if ro == 0:
                glyph = (codepoint + delta) & 0xFFFF
                return glyph if glyph < self.num_glyphs else 0
            addr = range_base + i * 2 + ro + 2 * (codepoint - start)
            if ro % 2 or addr < range_base + seg_count * 2 or addr + 2 > self._cmap_end:
                raise FontFormatError("cmap format 4 glyph array offset out of range")
            glyph = self._u16_at(addr)
            glyph = 0 if glyph == 0 else (glyph + delta) & 0xFFFF
            return glyph if glyph < self.num_glyphs else 0
        return 0

    def advance(self, glyph: int) -> int:
        if not 0 <= glyph < self.num_glyphs:
            raise IndexError("glyph out of range")
        return self._advances[min(glyph, len(self._advances) - 1)]

    def bounds(self, glyph: int) -> tuple[int, int, int, int]:
        """Return TrueType outline bounds, with zeros for empty glyphs."""
        if not 0 <= glyph < self.num_glyphs:
            raise IndexError("glyph out of range")
        if "loca" not in self.tables or "glyf" not in self.tables:
            raise FontFormatError("TrueType outlines are unavailable")
        loca = self.tables["loca"][0]
        glyf, glyf_len = self.tables["glyf"]
        if self.index_to_loc_format == 0:
            a = self._u16_at(loca + glyph * 2) * 2
            b = self._u16_at(loca + (glyph + 1) * 2) * 2
        else:
            a = struct.unpack_from(">I", self.data, loca + glyph * 4)[0]
            b = struct.unpack_from(">I", self.data, loca + (glyph + 1) * 4)[0]
        if a > b or b > glyf_len:
            raise FontFormatError("invalid glyf/loca entry")
        if a == b:
            return (0, 0, 0, 0)
        if b - a < 10:
            raise FontFormatError("short glyf entry")
        return struct.unpack_from(">hhhh", self.data, glyf + a + 2)
