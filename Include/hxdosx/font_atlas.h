/*
 * HX-DOS-X Freestanding Unicode Bitmap Font Atlas Runtime (HXFNT1)
 *
 * Strictly freestanding C11 header: zero CRT/libgcc, zero SSE2 instructions.
 * All helper routines are marked HX_NO_SSE for IRQ/pre-SSE safety.
 *
 * Binary layout (.HXF, little-endian):
 *   1. hx_font_header_t (32 bytes, magic = "HXFNT1\0\0")
 *   2. hx_font_glyph_t[glyph_count] (20 bytes each, sorted ascending by codepoint)
 *   3. uint8_t pages[page_count * atlas_w * atlas_h] (8-bit coverage alpha per pixel)
 */
#ifndef HXDOSX_FONT_ATLAS_H
#define HXDOSX_FONT_ATLAS_H

#include "hxdosx/types.h"

#define HX_FONT_FLAG_ALPHA8  1u
#define HX_FONT_FLAG_MONO1   2u

typedef struct __attribute__((packed)) hx_font_header {
    char     magic[8];     /* "HXFNT1\0\0" */
    uint16_t pixel_height;
    int16_t  ascent;
    int16_t  descent;
    int16_t  line_gap;
    uint16_t atlas_w;
    uint16_t atlas_h;
    uint16_t page_count;
    uint16_t reserved0;
    uint32_t glyph_count;
    uint32_t flags;
} hx_font_header_t;

_Static_assert(sizeof(hx_font_header_t) == 32u, "hx_font_header_t must be 32 bytes");

typedef struct __attribute__((packed)) hx_font_glyph {
    uint32_t codepoint;
    uint16_t page;
    uint16_t x;
    uint16_t y;
    uint8_t  w;
    uint8_t  h;
    int8_t   xoff;
    int8_t   yoff;
    uint16_t xadvance;
    uint16_t reserved;
    uint16_t reserved2;
} hx_font_glyph_t;

_Static_assert(sizeof(hx_font_glyph_t) == 20u, "hx_font_glyph_t must be 20 bytes");

typedef struct hx_font {
    const hx_font_header_t *hdr;
    const hx_font_glyph_t  *glyphs;
    const uint8_t          *pages;
    uint32_t                page_stride; /* atlas_w * atlas_h */
} hx_font_t;

/* RFC 3629 UTF-8 decoder: returns 1 with *out_cp set, 0 at end-of-string. */
static inline HX_NO_SSE int32_t hx_utf8_next(const char **pp, uint32_t *out_cp) {
    const uint8_t *p = (const uint8_t *)(*pp);
    if (!p || p[0] == 0u) {
        if (out_cp) *out_cp = 0u;
        return 0;
    }
    uint32_t b0 = p[0];
    uint32_t cp = '?';
    if (b0 < 0x80u) {
        cp = b0;
        p += 1;
    } else if ((b0 & 0xE0u) == 0xC0u && (p[1] & 0xC0u) == 0x80u) {
        uint32_t v = ((b0 & 0x1Fu) << 6) | (p[1] & 0x3Fu);
        if (v >= 0x80u) { cp = v; p += 2; }
        else { p += 1; }
    } else if ((b0 & 0xF0u) == 0xE0u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
        uint32_t v = ((b0 & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
        if (v >= 0x800u && !(v >= 0xD800u && v <= 0xDFFFu)) { cp = v; p += 3; }
        else { p += 1; }
    } else if ((b0 & 0xF8u) == 0xF0u && (p[1] & 0xC0u) == 0x80u &&
               (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) {
        uint32_t v = ((b0 & 0x07u) << 18) | ((uint32_t)(p[1] & 0x3Fu) << 12) |
                     ((uint32_t)(p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
        if (v >= 0x10000u && v <= 0x10FFFFu) { cp = v; p += 4; }
        else { p += 1; }
    } else {
        p += 1;
    }
    *pp = (const char *)p;
    if (out_cp) *out_cp = cp;
    return 1;
}

static inline HX_NO_SSE int32_t hx_font_init_from_memory(hx_font_t *f, const void *buf, uint32_t bytes) {
    static const char kMagic[8] = { 'H', 'X', 'F', 'N', 'T', '1', '\0', '\0' };
    if (!f || !buf || bytes < sizeof(hx_font_header_t)) return 0;

    const hx_font_header_t *hdr = (const hx_font_header_t *)buf;
    for (uint32_t i = 0u; i < 8u; i++) {
        if (hdr->magic[i] != kMagic[i]) return 0;
    }
    if (hdr->atlas_w == 0u || hdr->atlas_h == 0u || hdr->page_count == 0u) return 0;

    uint64_t stride = (uint64_t)hdr->atlas_w * (uint64_t)hdr->atlas_h;
    uint64_t glyphs_bytes = (uint64_t)hdr->glyph_count * (uint64_t)sizeof(hx_font_glyph_t);
    uint64_t pages_bytes = stride * (uint64_t)hdr->page_count;
    uint64_t total = (uint64_t)sizeof(hx_font_header_t) + glyphs_bytes + pages_bytes;
    if (total > (uint64_t)bytes) return 0;

    f->hdr = hdr;
    f->glyphs = (const hx_font_glyph_t *)((const uint8_t *)buf + sizeof(hx_font_header_t));
    f->pages = (const uint8_t *)f->glyphs + (uint32_t)glyphs_bytes;
    f->page_stride = (uint32_t)stride;
    return 1;
}

static inline HX_NO_SSE const hx_font_glyph_t *hx_font_find_exact(const hx_font_t *f, uint32_t cp) {
    if (!f || !f->hdr || f->hdr->glyph_count == 0u) return HX_NULL;
    uint32_t lo = 0u;
    uint32_t hi = f->hdr->glyph_count;
    while (lo < hi) {
        uint32_t mid = lo + ((hi - lo) >> 1);
        uint32_t mcp = f->glyphs[mid].codepoint;
        if (mcp == cp) return &f->glyphs[mid];
        if (mcp < cp) lo = mid + 1u;
        else hi = mid;
    }
    return HX_NULL;
}

static inline HX_NO_SSE const hx_font_glyph_t *hx_font_find_glyph(const hx_font_t *f, uint32_t cp) {
    const hx_font_glyph_t *g = hx_font_find_exact(f, cp);
    if (g) return g;
    g = hx_font_find_exact(f, 0x3Fu); /* '?' */
    if (g) return g;
    return hx_font_find_exact(f, 0xFFFDu);
}

static inline HX_NO_SSE uint32_t hx_font_line_height(const hx_font_t *f) {
    if (!f || !f->hdr) return 0u;
    int32_t h = (int32_t)f->hdr->ascent - (int32_t)f->hdr->descent + (int32_t)f->hdr->line_gap;
    if (h < (int32_t)f->hdr->pixel_height) h = (int32_t)f->hdr->pixel_height;
    return (uint32_t)h;
}

static inline HX_NO_SSE void hx_font_measure_utf8(const hx_font_t *f, const char *utf8,
                                                  uint32_t *out_w, uint32_t *out_h) {
    if (!f || !f->hdr || !utf8) {
        if (out_w) *out_w = 0u;
        if (out_h) *out_h = 0u;
        return;
    }
    uint32_t lh = hx_font_line_height(f);
    uint32_t cur_w = 0u, max_w = 0u, lines = 1u;
    const char *p = utf8;
    uint32_t cp = 0u;
    while (hx_utf8_next(&p, &cp)) {
        if (cp == '\r') continue;
        if (cp == '\n') {
            if (cur_w > max_w) max_w = cur_w;
            cur_w = 0u;
            lines++;
            continue;
        }
        const hx_font_glyph_t *g = hx_font_find_glyph(f, cp);
        if (g) cur_w += g->xadvance;
    }
    if (cur_w > max_w) max_w = cur_w;
    if (out_w) *out_w = max_w;
    if (out_h) *out_h = lines * lh;
}

static inline HX_NO_SSE uint16_t hx_font_blend_rgb565(uint16_t dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0u) return dst;
    if (a >= 250u) return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    uint32_t dr = ((dst >> 11) & 0x1Fu) << 3;
    uint32_t dg = ((dst >> 5) & 0x3Fu) << 2;
    uint32_t db = (dst & 0x1Fu) << 3;
    uint32_t inv = 255u - (uint32_t)a;
    uint32_t rr = ((uint32_t)r * a + dr * inv) >> 8;
    uint32_t gg = ((uint32_t)g * a + dg * inv) >> 8;
    uint32_t bb = ((uint32_t)b * a + db * inv) >> 8;
    return (uint16_t)(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
}

static inline HX_NO_SSE uint32_t hx_font_blend_xrgb8888(uint32_t dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0u) return dst;
    if (a >= 250u) return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    uint32_t dr = (dst >> 16) & 0xFFu;
    uint32_t dg = (dst >> 8) & 0xFFu;
    uint32_t db = dst & 0xFFu;
    uint32_t inv = 255u - (uint32_t)a;
    uint32_t rr = ((uint32_t)r * a + dr * inv) >> 8;
    uint32_t gg = ((uint32_t)g * a + dg * inv) >> 8;
    uint32_t bb = ((uint32_t)b * a + db * inv) >> 8;
    return (rr << 16) | (gg << 8) | bb;
}

static inline HX_NO_SSE void hx_font_blit_glyph_rgb565(const hx_font_t *f,
                                                       const hx_font_glyph_t *g,
                                                       uint16_t *fb,
                                                       uint32_t pitch_bytes,
                                                       uint32_t fb_w,
                                                       uint32_t fb_h,
                                                       int32_t dst_x,
                                                       int32_t dst_y,
                                                       uint8_t r, uint8_t gr, uint8_t b) {
    if (!g || g->w == 0u || g->h == 0u || g->page >= f->hdr->page_count) return;
    const uint8_t *page = f->pages + (uint32_t)g->page * f->page_stride;
    uint32_t aw = f->hdr->atlas_w;

    for (uint32_t gy = 0u; gy < g->h; gy++) {
        int32_t py = dst_y + (int32_t)gy;
        if (py < 0 || py >= (int32_t)fb_h) continue;
        const uint8_t *srow = page + ((uint32_t)g->y + gy) * aw + g->x;
        uint16_t *drow = (uint16_t *)((uint8_t *)fb + (uint32_t)py * pitch_bytes);
        for (uint32_t gx = 0u; gx < g->w; gx++) {
            uint8_t a = srow[gx];
            if (a == 0u) continue;
            int32_t px = dst_x + (int32_t)gx;
            if (px < 0 || px >= (int32_t)fb_w) continue;
            drow[px] = hx_font_blend_rgb565(drow[px], r, gr, b, a);
        }
    }
}

static inline HX_NO_SSE void hx_font_blit_glyph_xrgb8888(const hx_font_t *f,
                                                         const hx_font_glyph_t *g,
                                                         uint32_t *fb,
                                                         uint32_t pitch_bytes,
                                                         uint32_t fb_w,
                                                         uint32_t fb_h,
                                                         int32_t dst_x,
                                                         int32_t dst_y,
                                                         uint8_t r, uint8_t gr, uint8_t b) {
    if (!g || g->w == 0u || g->h == 0u || g->page >= f->hdr->page_count) return;
    const uint8_t *page = f->pages + (uint32_t)g->page * f->page_stride;
    uint32_t aw = f->hdr->atlas_w;

    for (uint32_t gy = 0u; gy < g->h; gy++) {
        int32_t py = dst_y + (int32_t)gy;
        if (py < 0 || py >= (int32_t)fb_h) continue;
        const uint8_t *srow = page + ((uint32_t)g->y + gy) * aw + g->x;
        uint32_t *drow = (uint32_t *)((uint8_t *)fb + (uint32_t)py * pitch_bytes);
        for (uint32_t gx = 0u; gx < g->w; gx++) {
            uint8_t a = srow[gx];
            if (a == 0u) continue;
            int32_t px = dst_x + (int32_t)gx;
            if (px < 0 || px >= (int32_t)fb_w) continue;
            drow[px] = hx_font_blend_xrgb8888(drow[px], r, gr, b, a);
        }
    }
}

static inline HX_NO_SSE uint32_t hx_font_draw_rgb565(const hx_font_t *f,
                                                     uint16_t *fb,
                                                     uint32_t pitch_bytes,
                                                     uint32_t fb_w,
                                                     uint32_t fb_h,
                                                     int32_t x,
                                                     int32_t y,
                                                     const char *utf8,
                                                     uint32_t rgb888,
                                                     uint32_t shadow_rgb888,
                                                     uint8_t enable_shadow) {
    if (!f || !f->hdr || !fb || !utf8) return 0u;
    uint8_t r = (uint8_t)((rgb888 >> 16) & 0xFFu);
    uint8_t g8 = (uint8_t)((rgb888 >> 8) & 0xFFu);
    uint8_t b = (uint8_t)(rgb888 & 0xFFu);
    uint8_t sr = (uint8_t)((shadow_rgb888 >> 16) & 0xFFu);
    uint8_t sg = (uint8_t)((shadow_rgb888 >> 8) & 0xFFu);
    uint8_t sb = (uint8_t)(shadow_rgb888 & 0xFFu);

    int32_t cx = x;
    int32_t baseline = y + (int32_t)f->hdr->ascent;
    int32_t lh = (int32_t)hx_font_line_height(f);
    uint32_t drawn = 0u;
    const char *p = utf8;
    uint32_t cp = 0u;

    while (hx_utf8_next(&p, &cp)) {
        if (cp == '\r') continue;
        if (cp == '\n') { cx = x; baseline += lh; continue; }
        const hx_font_glyph_t *g = hx_font_find_glyph(f, cp);
        if (!g) continue;
        int32_t dx = cx + (int32_t)g->xoff;
        int32_t dy = baseline + (int32_t)g->yoff;
        if (enable_shadow) {
            hx_font_blit_glyph_rgb565(f, g, fb, pitch_bytes, fb_w, fb_h, dx + 1, dy + 1, sr, sg, sb);
        }
        hx_font_blit_glyph_rgb565(f, g, fb, pitch_bytes, fb_w, fb_h, dx, dy, r, g8, b);
        cx += (int32_t)g->xadvance;
        drawn++;
    }
    return drawn;
}

static inline HX_NO_SSE uint32_t hx_font_draw_xrgb8888(const hx_font_t *f,
                                                       uint32_t *fb,
                                                       uint32_t pitch_bytes,
                                                       uint32_t fb_w,
                                                       uint32_t fb_h,
                                                       int32_t x,
                                                       int32_t y,
                                                       const char *utf8,
                                                       uint32_t rgb888,
                                                       uint32_t shadow_rgb888,
                                                       uint8_t enable_shadow) {
    if (!f || !f->hdr || !fb || !utf8) return 0u;
    uint8_t r = (uint8_t)((rgb888 >> 16) & 0xFFu);
    uint8_t g8 = (uint8_t)((rgb888 >> 8) & 0xFFu);
    uint8_t b = (uint8_t)(rgb888 & 0xFFu);
    uint8_t sr = (uint8_t)((shadow_rgb888 >> 16) & 0xFFu);
    uint8_t sg = (uint8_t)((shadow_rgb888 >> 8) & 0xFFu);
    uint8_t sb = (uint8_t)(shadow_rgb888 & 0xFFu);

    int32_t cx = x;
    int32_t baseline = y + (int32_t)f->hdr->ascent;
    int32_t lh = (int32_t)hx_font_line_height(f);
    uint32_t drawn = 0u;
    const char *p = utf8;
    uint32_t cp = 0u;

    while (hx_utf8_next(&p, &cp)) {
        if (cp == '\r') continue;
        if (cp == '\n') { cx = x; baseline += lh; continue; }
        const hx_font_glyph_t *g = hx_font_find_glyph(f, cp);
        if (!g) continue;
        int32_t dx = cx + (int32_t)g->xoff;
        int32_t dy = baseline + (int32_t)g->yoff;
        if (enable_shadow) {
            hx_font_blit_glyph_xrgb8888(f, g, fb, pitch_bytes, fb_w, fb_h, dx + 1, dy + 1, sr, sg, sb);
        }
        hx_font_blit_glyph_xrgb8888(f, g, fb, pitch_bytes, fb_w, fb_h, dx, dy, r, g8, b);
        cx += (int32_t)g->xadvance;
        drawn++;
    }
    return drawn;
}

#endif /* HXDOSX_FONT_ATLAS_H */
