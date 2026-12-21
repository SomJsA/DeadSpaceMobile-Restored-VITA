/* Host-side CoreGraphics font service backed by a sequential data provider.
 * The probe adapts guest callbacks. The provider owns an immutable font snapshot. */
#ifndef DSMR_CORETEXT_FONT_H
#define DSMR_CORETEXT_FONT_H
#include <limits.h>
#include <stdlib.h>
#include "dsmr_ttf.h"

/* Reads advance monotonically from pos. Zero marks EOF; short positive reads
 * are valid. The adapter must not write more than count bytes. */
typedef size_t (*dsmr_read_fn)(void *info, uint8_t *dst, size_t pos, size_t count);
typedef void (*dsmr_release_fn)(void *info);
typedef struct { dsmr_read_fn read; dsmr_release_fn release; } dsmr_provider_ops;
typedef struct dsmr_provider {
    void *info;
    dsmr_provider_ops ops;
    unsigned refs;
    uint8_t *font;
    size_t size;
    int snapshot_failed;
} dsmr_provider;
typedef struct dsmr_cgfont {
    dsmr_provider *provider;
    dsmr_ttf ttf;
    unsigned refs;
} dsmr_cgfont;

enum { DSMR_FONT_READ_CHUNK = 65536, DSMR_FONT_MAX_BYTES = 64 * 1024 * 1024 };

/* Transfer ownership of info only on success. release may be NULL. */
static inline int dsmr_provider_create(dsmr_provider **out, void *info, dsmr_provider_ops ops) {
    if (!out) return 0;
    *out = NULL;
    if (!ops.read) return 0;
    dsmr_provider *p = (dsmr_provider *)calloc(1, sizeof(*p));
    if (!p) return 0;
    p->info = info;
    p->ops = ops;
    p->refs = 1;
    *out = p;
    return 1;
}
static inline void dsmr_provider_release(dsmr_provider *p) {
    if (!p || !p->refs || --p->refs) return;
    if (p->ops.release) p->ops.release(p->info);
    free(p->font);
    free(p);
}

/* Consume a sequential stream once, preserving every short read. After a
 * failure the stream may no longer be rewindable, so do not retry it. */
static inline int dsmr_provider_snapshot(dsmr_provider *p) {
    if (p->font) return 1;
    if (p->snapshot_failed) return 0;
    uint8_t *buf = NULL;
    size_t used = 0, cap = 0;
    while (used < DSMR_FONT_MAX_BYTES) {
        if (used == cap) {
            size_t next = cap ? cap * 2 : DSMR_FONT_READ_CHUNK;
            uint8_t *larger = (uint8_t *)realloc(buf, next);
            if (!larger) goto failed;
            buf = larger;
            cap = next;
        }
        size_t request = cap - used;
        if (request > DSMR_FONT_READ_CHUNK) request = DSMR_FONT_READ_CHUNK;
        size_t got = p->ops.read(p->info, buf + used, used, request);
        if (got > request) goto failed;
        if (!got) goto complete;
        used += got;
    }
    /* Accept a stream at the exact ceiling only when the next read is EOF. */
    uint8_t extra;
    if (p->ops.read(p->info, &extra, used, 1)) goto failed;
complete:
    p->font = buf;
    p->size = used;
    return 1;
failed:
    free(buf);
    p->snapshot_failed = 1;
    return 0;
}

static inline int dsmr_font_create(dsmr_cgfont **out, dsmr_provider *p) {
    if (!out) return 0;
    *out = NULL;
    if (!p || !p->refs || p->refs == UINT_MAX || !dsmr_provider_snapshot(p)) return 0;
    dsmr_cgfont *f = (dsmr_cgfont *)calloc(1, sizeof(*f));
    if (!f) return 0;
    if (!dsmr_ttf_open(&f->ttf, p->font, p->size)) {
        free(f);
        return 0;
    }
    ++p->refs;
    f->provider = p;
    f->refs = 1;
    *out = f;
    return 1;
}
static inline dsmr_cgfont *dsmr_font_retain(dsmr_cgfont *f) {
    if (!f || !f->refs || f->refs == UINT_MAX) return NULL;
    ++f->refs;
    return f;
}
static inline void dsmr_font_release(dsmr_cgfont *f) {
    if (!f || !f->refs || --f->refs) return;
    dsmr_provider *p = f->provider;
    free(f);
    dsmr_provider_release(p);
}
/* These are signed CoreGraphics font-space metrics, including the descent
 * below the baseline. */
static inline int dsmr_font_units_per_em(dsmr_cgfont *f) { return f && f->refs ? f->ttf.upem : 0; }
static inline int dsmr_font_ascent(dsmr_cgfont *f) { return f && f->refs ? f->ttf.ascender : 0; }
static inline int dsmr_font_descent(dsmr_cgfont *f) { return f && f->refs ? f->ttf.descender : 0; }
static inline int dsmr_font_leading(dsmr_cgfont *f) { return f && f->refs ? f->ttf.line_gap : 0; }
static inline int dsmr_font_advances(dsmr_cgfont *f, const uint16_t *glyphs, size_t count, int *out) {
    if (!f || !f->refs || (count && (!glyphs || !out))) return 0;
    for (size_t i = 0; i < count; ++i) {
        if (glyphs[i] >= f->ttf.num_glyphs) return 0;
    }
    for (size_t i = 0; i < count; ++i) {
        out[i] = dsmr_ttf_advance(&f->ttf, glyphs[i], NULL);
    }
    return 1;
}
#endif
