/* Synthetic sfnt data for host tests. No font file or glyph artwork is bundled. */
#ifndef DSMR_TEST_FONT_FIXTURE_H
#define DSMR_TEST_FONT_FIXTURE_H
#include <stdint.h>
#include <string.h>

static inline void fixture_u16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)(value >> 8);
    p[1] = (uint8_t)value;
}
static inline void fixture_u32(uint8_t *p, uint32_t value) {
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

enum { FIXTURE_HEAD = 124, FIXTURE_HHEA = 180, FIXTURE_MAXP = 216,
       FIXTURE_HMTX = 224, FIXTURE_CMAP = 236, FIXTURE_LOCA = 284,
       FIXTURE_GLYF = 292, FIXTURE_SIZE = 304 };

static inline void fixture_font(uint8_t data[FIXTURE_SIZE], int format) {
    memset(data, 0, FIXTURE_SIZE);
    fixture_u32(data, 0x00010000);
    fixture_u16(data + 4, 7);
    const char *tags[] = {"head", "hhea", "maxp", "hmtx", "cmap", "loca", "glyf"};
    const uint32_t offsets[] = {FIXTURE_HEAD, FIXTURE_HHEA, FIXTURE_MAXP, FIXTURE_HMTX,
                                FIXTURE_CMAP, FIXTURE_LOCA, FIXTURE_GLYF};
    const uint32_t lengths[] = {54, 36, 6, 10, format == 4 ? 46u : 40u, 8, 10};
    for (unsigned i = 0; i < 7; ++i) {
        uint8_t *record = data + 12 + i * 16;
        memcpy(record, tags[i], 4);
        fixture_u32(record + 8, offsets[i]);
        fixture_u32(record + 12, lengths[i]);
    }
    fixture_u16(data + FIXTURE_HEAD + 18, 1000);
    fixture_u16(data + FIXTURE_HHEA + 4, 800);
    fixture_u16(data + FIXTURE_HHEA + 6, (uint16_t)-200);
    fixture_u16(data + FIXTURE_HHEA + 8, 50);
    fixture_u16(data + FIXTURE_HHEA + 34, 2);
    fixture_u16(data + FIXTURE_MAXP + 4, 3);
    fixture_u16(data + FIXTURE_HMTX, 500);
    fixture_u16(data + FIXTURE_HMTX + 4, 600);
    fixture_u16(data + FIXTURE_LOCA + 4, 5);
    fixture_u16(data + FIXTURE_LOCA + 6, 5);
    fixture_u16(data + FIXTURE_GLYF, 1);
    fixture_u16(data + FIXTURE_GLYF + 2, (uint16_t)-10);
    fixture_u16(data + FIXTURE_GLYF + 6, 500);
    fixture_u16(data + FIXTURE_GLYF + 8, 700);
    uint8_t *cmap = data + FIXTURE_CMAP;
    fixture_u16(cmap + 2, 1);
    fixture_u16(cmap + 4, 3);
    fixture_u16(cmap + 6, format == 4 ? 1 : 10);
    fixture_u32(cmap + 8, 12);
    uint8_t *sub = cmap + 12;
    fixture_u16(sub, (uint16_t)format);
    if (format == 12) {
        fixture_u32(sub + 4, 28);
        fixture_u32(sub + 12, 1);
        fixture_u32(sub + 16, 65);
        fixture_u32(sub + 20, 65);
        fixture_u32(sub + 24, 1);
    } else {
        fixture_u16(sub + 2, 34);
        fixture_u16(sub + 6, 4);
        fixture_u16(sub + 8, 4);
        fixture_u16(sub + 10, 1);
        fixture_u16(sub + 14, 65);
        fixture_u16(sub + 16, 0xffff);
        fixture_u16(sub + 20, 65);
        fixture_u16(sub + 22, 0xffff);
        fixture_u16(sub + 26, 1);
        fixture_u16(sub + 28, 4);
        fixture_u16(sub + 32, 1);
    }
}
#endif
