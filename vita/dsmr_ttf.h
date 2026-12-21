/* Read-only, allocation-free sfnt metrics for the Vita CoreGraphics HLE. */
#ifndef DSMR_TTF_H
#define DSMR_TTF_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *data;
    size_t size, head, hhea, maxp, hmtx, cmap, loca, glyf, glyf_size;
    uint32_t loca_len;
    size_t cmap_sub, cmap_end;
    uint16_t upem, num_glyphs, num_hmetrics, cmap_fmt;
    int16_t ascender, descender, line_gap, loca_format;
    uint8_t has_loca;
} dsmr_ttf;

typedef struct { int32_t xmin, ymin, xmax, ymax; } dsmr_ttf_bbox;

static inline uint16_t dsmr_ttf_u16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t dsmr_ttf_u32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline int dsmr_ttf_span(const dsmr_ttf *f, uint64_t off, uint64_t n) {
    return off <= f->size && n <= f->size - (size_t)off;
}
static inline int dsmr_ttf_table(const dsmr_ttf *f, const char tag[4], uint32_t min, size_t *out, uint32_t *len) {
    uint16_t n = dsmr_ttf_u16(f->data + 4);
    int found = 0;
    for (uint16_t i = 0; i < n; ++i) {
        const uint8_t *r = f->data + 12 + (size_t)i * 16;
        if (r[0] == (uint8_t)tag[0] && r[1] == (uint8_t)tag[1] && r[2] == (uint8_t)tag[2] && r[3] == (uint8_t)tag[3]) {
            uint32_t off = dsmr_ttf_u32(r + 8), size = dsmr_ttf_u32(r + 12);
            if (found || size < min || !dsmr_ttf_span(f, off, size)) return -1;
            *out = off;
            if (len) *len = size;
            found = 1;
        }
    }
    return found;
}
/* Returns 0 for malformed/unsupported input. Retains a borrowed pointer only:
 * the caller/provider must keep the bytes immutable and alive for every query. */
static inline int dsmr_ttf_open(dsmr_ttf *f, const uint8_t *data, size_t size) {
    if (!f) return 0;
    *f = (dsmr_ttf){0};
    f->data = data;
    f->size = size;
    if (!data || size < 12) return 0;
    if (!((data[0]==0 && data[1]==1 && data[2]==0 && data[3]==0) ||
          (data[0]=='t' && data[1]=='r' && data[2]=='u' && data[3]=='e') ||
          (data[0]=='O' && data[1]=='T' && data[2]=='T' && data[3]=='O'))) return 0;
    uint16_t n = dsmr_ttf_u16(data + 4);
    if (n == 0 || 12 + (uint64_t)n * 16 > size) return 0;
    uint32_t hmtx_len, cmap_len;
    if (dsmr_ttf_table(f, "head", 54, &f->head, NULL) != 1 ||
        dsmr_ttf_table(f, "hhea", 36, &f->hhea, NULL) != 1 ||
        dsmr_ttf_table(f, "maxp", 6, &f->maxp, NULL) != 1 ||
        dsmr_ttf_table(f, "hmtx", 0, &f->hmtx, &hmtx_len) != 1 ||
        dsmr_ttf_table(f, "cmap", 4, &f->cmap, &cmap_len) != 1) return 0;
    f->cmap_end = f->cmap + cmap_len;
    f->upem = dsmr_ttf_u16(data + f->head + 18);
    if (!f->upem) return 0;
    f->loca_format = (int16_t)dsmr_ttf_u16(data + f->head + 50);
    f->ascender = (int16_t)dsmr_ttf_u16(data + f->hhea + 4);
    f->descender = (int16_t)dsmr_ttf_u16(data + f->hhea + 6);
    f->line_gap = (int16_t)dsmr_ttf_u16(data + f->hhea + 8);
    f->num_hmetrics = dsmr_ttf_u16(data + f->hhea + 34);
    f->num_glyphs = dsmr_ttf_u16(data + f->maxp + 4);
    if (!f->num_hmetrics || f->num_hmetrics > f->num_glyphs) return 0;
    uint32_t metric_bytes = (uint32_t)f->num_hmetrics * 4 +
                            (uint32_t)(f->num_glyphs - f->num_hmetrics) * 2;
    if (metric_bytes > hmtx_len) return 0;
    uint32_t glyf_len = 0;
    int has_loca = dsmr_ttf_table(f, "loca", 0, &f->loca, &f->loca_len);
    int has_glyf = dsmr_ttf_table(f, "glyf", 0, &f->glyf, &glyf_len);
    if (has_loca < 0 || has_glyf < 0 || has_loca != has_glyf) return 0;
    f->glyf_size = glyf_len; f->has_loca = (uint8_t)has_loca;
    if (f->has_loca) {
        if ((f->loca_format != 0 && f->loca_format != 1) ||
            (uint64_t)(f->num_glyphs + 1u) * (f->loca_format ? 4u : 2u) > f->loca_len) return 0;
    }
    uint16_t count = dsmr_ttf_u16(data + f->cmap + 2);
    uint64_t records_end = (uint64_t)f->cmap + 4 + (uint64_t)count * 8;
    if (records_end > f->cmap_end) return 0;
    int best = 99;
    size_t best_end = 0;
    for (uint16_t i = 0; i < count; ++i) {
        uint64_t r = (uint64_t)f->cmap + 4 + (uint64_t)i * 8;
        if (r + 8 > f->cmap_end) return 0;
        uint16_t plat = dsmr_ttf_u16(data + r), enc = dsmr_ttf_u16(data + r + 2);
        uint64_t sub = (uint64_t)f->cmap + dsmr_ttf_u32(data + r + 4);
        if (sub < records_end || sub + 4 > f->cmap_end) return 0;
        uint16_t fmt = dsmr_ttf_u16(data + sub);
        uint32_t declared = 0;
        if (fmt == 12) {
            if (sub + 16 > f->cmap_end) return 0;
            declared = dsmr_ttf_u32(data + sub + 4);
            uint64_t groups = dsmr_ttf_u32(data + sub + 12);
            if (declared < 16 || sub + declared > f->cmap_end || 16 + groups * 12 > declared) return 0;
        } else if (fmt == 4) {
            if (sub + 14 > f->cmap_end) return 0;
            declared = dsmr_ttf_u16(data + sub + 2);
            uint16_t seg_count_x2 = dsmr_ttf_u16(data + sub + 6);
            uint32_t segs = seg_count_x2 / 2;
            if (!segs || seg_count_x2 % 2 || declared < 16 || sub + declared > f->cmap_end ||
                16 + (uint64_t)segs * 8 > declared) return 0;
        }
        int rank = (fmt == 12 && (plat == 0 || (plat == 3 && enc == 10))) ? 0 :
                   (fmt == 4 && (plat == 0 || (plat == 3 && enc == 1))) ? 1 : 99;
        if (rank < best) { best = rank; f->cmap_fmt = fmt; f->cmap_sub = (size_t)sub; best_end = (size_t)sub + declared; }
    }
    f->cmap_end = best_end;
    return f->cmap_fmt == 4 || f->cmap_fmt == 12;
}
static inline uint16_t dsmr_ttf_glyph(const dsmr_ttf *f, int32_t cp) {
    const uint8_t *d = f->data; uint64_t s = f->cmap_sub;
    if (cp < 0 || cp > 0x10ffff) return 0;
    if (f->cmap_fmt == 12) {
        if (s + 16 > f->cmap_end) return 0;
        uint32_t n = dsmr_ttf_u32(d + s + 12);
        if (s + 16 + (uint64_t)n * 12 > f->cmap_end) return 0;
        uint32_t lo = 0, hi = n;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2, start = dsmr_ttf_u32(d + s + 16 + mid * 12);
            if ((uint32_t)cp < start) hi = mid; else lo = mid + 1;
        }
        if (!lo) return 0;
        uint64_t g = s + 16 + (uint64_t)(lo - 1) * 12;
        uint32_t start = dsmr_ttf_u32(d + g), end = dsmr_ttf_u32(d + g + 4), id = dsmr_ttf_u32(d + g + 8);
        uint64_t gid = (uint64_t)id + (uint32_t)cp - start;
        return (uint32_t)cp <= end && gid < f->num_glyphs ? (uint16_t)gid : 0;
    }
    if (cp > 0xffff || s + 14 > f->cmap_end) return 0;
    uint16_t segs = dsmr_ttf_u16(d + s + 6) / 2;
    uint64_t endb = s + 14, startb = endb + segs * 2 + 2, deltab = startb + segs * 2, rangeb = deltab + segs * 2;
    if (!segs || endb + (uint64_t)segs * 8 + 2 > f->cmap_end) return 0;
    for (uint16_t i = 0; i < segs; ++i) {
        uint16_t end = dsmr_ttf_u16(d + endb + i * 2);
        if (cp > end) continue;
        uint16_t start = dsmr_ttf_u16(d + startb + i * 2);
        if (cp < start) return 0;
        uint16_t delta = dsmr_ttf_u16(d + deltab + i * 2), ro = dsmr_ttf_u16(d + rangeb + i * 2);
        if (!ro) { uint32_t q = ((uint32_t)cp + delta) & 0xffffu; return q < f->num_glyphs ? (uint16_t)q : 0; }
        uint64_t a = rangeb + i * 2 + ro + (uint64_t)(cp - start) * 2;
        if (ro % 2 || a < rangeb + (uint64_t)segs * 2 || a + 2 > f->cmap_end) return 0;
        uint16_t g = dsmr_ttf_u16(d + a);
        if (!g) return 0;
        uint32_t q = (g + delta) & 0xffffu;
        return q < f->num_glyphs ? (uint16_t)q : 0;
    }
    return 0;
}
static inline uint16_t dsmr_ttf_advance(const dsmr_ttf *f, uint16_t glyph, int *ok) {
    if (glyph >= f->num_glyphs) { if (ok) *ok = 0; return 0; }
    if (ok) *ok = 1;
    uint16_t i = glyph < f->num_hmetrics ? glyph : (uint16_t)(f->num_hmetrics - 1);
    return dsmr_ttf_u16(f->data + f->hmtx + (size_t)i * 4);
}
static inline int dsmr_ttf_bounds(const dsmr_ttf *f, uint16_t glyph, dsmr_ttf_bbox *out) {
    if (!out || glyph >= f->num_glyphs) return 0;
    *out = (dsmr_ttf_bbox){0,0,0,0};
    if (!f->has_loca) return 0;
    uint32_t a, b;
    if (f->loca_format == 0) {
        if (!dsmr_ttf_span(f, (uint64_t)f->loca + (size_t)(glyph + 1) * 2, 2)) return 0;
        a = 2u * dsmr_ttf_u16(f->data + f->loca + (size_t)glyph * 2);
        b = 2u * dsmr_ttf_u16(f->data + f->loca + (size_t)(glyph + 1) * 2);
    } else if (f->loca_format == 1) {
        if (!dsmr_ttf_span(f, (uint64_t)f->loca + (size_t)(glyph + 1) * 4, 4)) return 0;
        a = dsmr_ttf_u32(f->data + f->loca + (size_t)glyph * 4);
        b = dsmr_ttf_u32(f->data + f->loca + (size_t)(glyph + 1) * 4);
    } else return 0;
    if (a > b || b > f->glyf_size) return 0;
    if (a == b) return 1;
    if (b - a < 10) return 0;
    const uint8_t *p = f->data + f->glyf + a + 2;
    out->xmin = (int16_t)dsmr_ttf_u16(p); out->ymin = (int16_t)dsmr_ttf_u16(p + 2);
    out->xmax = (int16_t)dsmr_ttf_u16(p + 4); out->ymax = (int16_t)dsmr_ttf_u16(p + 6);
    return 1;
}
#endif
