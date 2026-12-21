#include <stdio.h>
#include <stdlib.h>
#include "dsmr_ttf.h"
#include "test_font_fixture.h"

#define REQUIRE(condition) do { if (!(condition)) { fprintf(stderr, "FAIL line %d\n", __LINE__); return 1; } } while (0)

static int check_font(int format) {
    uint8_t data[FIXTURE_SIZE];
    fixture_font(data, format);
    dsmr_ttf f;
    REQUIRE(dsmr_ttf_open(&f, data, sizeof(data)));
    REQUIRE(f.upem == 1000 && f.ascender == 800 && f.descender == -200 && f.line_gap == 50);
    REQUIRE(dsmr_ttf_glyph(&f, 65) == 1 && dsmr_ttf_glyph(&f, 66) == 0);
    REQUIRE(dsmr_ttf_glyph(&f, -1) == 0 && dsmr_ttf_glyph(&f, 0x110000) == 0);
    int ok = 0;
    REQUIRE(dsmr_ttf_advance(&f, 1, &ok) == 600 && ok);
    REQUIRE(dsmr_ttf_advance(&f, 2, &ok) == 600 && ok);
    dsmr_ttf_advance(&f, 3, &ok);
    REQUIRE(!ok);
    dsmr_ttf_bbox b;
    REQUIRE(dsmr_ttf_bounds(&f, 1, &b));
    REQUIRE(b.xmin == -10 && b.ymin == 0 && b.xmax == 500 && b.ymax == 700);
    REQUIRE(dsmr_ttf_bounds(&f, 2, &b) && b.xmin == 0 && b.xmax == 0);
    REQUIRE(!dsmr_ttf_open(&f, data, 8));
    for (unsigned table = 3; table <= 5; ++table) {
        fixture_font(data, format);
        fixture_u32(data + 12 + table * 16 + 12, 0);
        REQUIRE(!dsmr_ttf_open(&f, data, sizeof(data)));
    }
    fixture_font(data, format);
    fixture_u32(data + 12 + 3 * 16 + 12, 8); /* trailing side bearing is absent */
    REQUIRE(!dsmr_ttf_open(&f, data, sizeof(data)));
    fixture_font(data, format);
    fixture_u32(data + 12 + 4 * 16 + 12, 16); /* subtable header is incomplete */
    REQUIRE(!dsmr_ttf_open(&f, data, sizeof(data)));
    fixture_font(data, format);
    fixture_u32(data + 12 + 5 * 16 + 8, FIXTURE_SIZE);
    fixture_u32(data + 12 + 6 * 16 + 8, FIXTURE_SIZE);
    REQUIRE(!dsmr_ttf_open(&f, data, sizeof(data)));
    fixture_font(data, format);
    fixture_u16(data + FIXTURE_LOCA + 4, 100);
    fixture_u16(data + FIXTURE_LOCA + 6, 100);
    REQUIRE(dsmr_ttf_open(&f, data, sizeof(data)) && !dsmr_ttf_bounds(&f, 2, &b));
    fixture_font(data, format);
    uint8_t *sub = data + FIXTURE_CMAP + 12;
    if (format == 4) {
        fixture_u16(sub + 28, 0xfffe);
    } else {
        fixture_u32(sub + 24, 65537);
    }
    REQUIRE(dsmr_ttf_open(&f, data, sizeof(data)) && dsmr_ttf_glyph(&f, 65) == 0);
    return 0;
}

static int check_sample(const char *path) {
    FILE *in = fopen(path, "rb");
    REQUIRE(in);
    REQUIRE(fseek(in, 0, SEEK_END) == 0);
    long size = ftell(in);
    REQUIRE(size > 0);
    rewind(in);
    uint8_t *data = malloc((size_t)size);
    REQUIRE(data && fread(data, 1, (size_t)size, in) == (size_t)size);
    fclose(in);
    dsmr_ttf f;
    REQUIRE(dsmr_ttf_open(&f, data, (size_t)size));
    uint16_t glyph = dsmr_ttf_glyph(&f, 'A');
    int ok = 0;
    uint16_t advance = dsmr_ttf_advance(&f, glyph, &ok);
    REQUIRE(glyph && ok && advance);
    printf("sample: units=%u glyph A=%u advance=%u\n", f.upem, glyph, advance);
    free(data);
    return 0;
}

int main(int argc, char **argv) {
    if (check_font(4) || check_font(12)) return 1;
    if (argc > 1 && check_sample(argv[1])) return 1;
    puts("PASS: TrueType formats 4/12, metrics and malformed tables");
    return 0;
}
