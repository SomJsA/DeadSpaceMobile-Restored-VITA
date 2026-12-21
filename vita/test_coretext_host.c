#include <stdio.h>
#include <string.h>
#include "dsmr_coretext_font.h"
#include "test_font_fixture.h"

#define REQUIRE(condition) do { if (!(condition)) { fprintf(stderr, "FAIL line %d\n", __LINE__); return 1; } } while (0)

typedef struct {
    const uint8_t *data;
    size_t size, pos, calls;
    unsigned released;
    int invalid_pos;
} fixture;

/* Deliberately return short positive reads to model a sequential callback. */
static size_t read_cb(void *info, uint8_t *dst, size_t pos, size_t count) {
    fixture *s = info;
    ++s->calls;
    if (pos != s->pos) { s->invalid_pos = 1; return 0; }
    size_t n = s->size - s->pos;
    if (n > count) n = count;
    if (n > 97) n = 97;
    memcpy(dst, s->data + s->pos, n);
    s->pos += n;
    return n;
}
static void release_cb(void *info) { ++((fixture *)info)->released; }
static size_t bad_read(void *info, uint8_t *dst, size_t pos, size_t count) {
    (void)info; (void)dst; (void)pos;
    return count + 1;
}

int main(void) {
    /* A large synthetic stream forces multiple allocation sizes. Only the
     * small sfnt at its front is significant to the metrics parser. */
    size_t length = 150000;
    uint8_t *data = calloc(length, 1);
    REQUIRE(data);
    fixture_font(data, 12);
    fixture fx = {data, length, 0, 0, 0, 0};
    dsmr_provider_ops ops = {read_cb, release_cb};
    dsmr_provider *p = NULL;
    dsmr_cgfont *f = NULL;
    REQUIRE(dsmr_provider_create(&p, &fx, ops) && dsmr_font_create(&f, p));
    REQUIRE(fx.pos == length && !fx.invalid_pos && fx.calls > 1);
    REQUIRE(p->refs == 2 && f->refs == 1 && !fx.released);
    REQUIRE(dsmr_font_units_per_em(f) == 1000 && dsmr_font_ascent(f) == 800 &&
            dsmr_font_descent(f) == -200 && dsmr_font_leading(f) == 50);
    uint16_t glyphs[] = {0, 1, 2};
    int advances[3] = {0};
    REQUIRE(dsmr_font_advances(f, glyphs, 3, advances));
    REQUIRE(advances[0] == 500 && advances[1] == 600 && advances[2] == 600);
    REQUIRE(!dsmr_font_advances(f, glyphs, 1, NULL));
    uint16_t bad[] = {1, 3};
    REQUIRE(!dsmr_font_advances(f, bad, 2, advances) && advances[0] == 500);
    size_t calls = fx.calls;
    dsmr_cgfont *other = NULL;
    REQUIRE(dsmr_font_create(&other, p) && fx.calls == calls && p->refs == 3);
    REQUIRE(dsmr_font_retain(f) == f);
    dsmr_font_release(f);
    dsmr_font_release(other);
    dsmr_provider_release(p); /* the remaining font still holds the provider */
    REQUIRE(!fx.released && dsmr_font_units_per_em(f) == 1000);
    dsmr_font_release(f);
    REQUIRE(fx.released == 1);
    free(data);

    /* A failed read never masquerades as a valid or retryable snapshot. */
    static const uint8_t junk[] = {0, 1, 2};
    fixture badfx = {junk, sizeof(junk), 0, 0, 0, 0};
    REQUIRE(dsmr_provider_create(&p, &badfx, (dsmr_provider_ops){bad_read, release_cb}));
    REQUIRE(!dsmr_font_create(&f, p) && f == NULL && p->snapshot_failed);
    REQUIRE(!dsmr_font_create(&f, p));
    dsmr_provider_release(p);
    REQUIRE(badfx.released == 1);
    /* Optional cleanup callback. Invalid font content is still rejected. */
    REQUIRE(dsmr_provider_create(&p, &badfx, (dsmr_provider_ops){read_cb, NULL}));
    REQUIRE(!dsmr_font_create(&f, p));
    dsmr_provider_release(p);
    REQUIRE(badfx.released == 1);
    puts("PASS: sequential provider, signed metrics, refcounts and failure handling");
    return 0;
}
