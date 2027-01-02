/*
 * HX-DOS-X Direct3D 7: Freestanding S3TC / DXT1-DXT5 Software Decoder
 *
 * Used by:
 *   - SW-SSE1 reference rasterizer (direct ARGB8888 texel sampling)
 *   - 3dfx Voodoo2 SST-2 HAL (converted to ARGB1555/ARGB4444 on TMU upload)
 *   - Optional NV11 debug fallback (HX_NV11_SWDXT=1)
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2, zero CRT / libgcc / libm.
 */

#include "hx_d3d7_internal.h"

uint32_t hx_d3d7_is_s3tc_fourcc(uint32_t fourcc) {
    return (fourcc == HX_FOURCC_DXT1 ||
            fourcc == HX_FOURCC_DXT3 ||
            fourcc == HX_FOURCC_DXT5) ? 1u : 0u;
}

uint32_t hx_d3d7_s3tc_level_bytes(uint32_t fourcc, uint32_t w, uint32_t h) {
    uint32_t bx = (w + 3u) >> 2;
    uint32_t by = (h + 3u) >> 2;
    if (bx == 0u) bx = 1u;
    if (by == 0u) by = 1u;
    return bx * by * ((fourcc == HX_FOURCC_DXT1) ? 8u : 16u);
}

static inline uint32_t s3tc_read_u16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static inline uint32_t s3tc_read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void s3tc_rgb565_to_rgb8(uint32_t c, uint32_t *r, uint32_t *g, uint32_t *b) {
    uint32_t r5 = (c >> 11) & 0x1Fu;
    uint32_t g6 = (c >>  5) & 0x3Fu;
    uint32_t b5 =  c        & 0x1Fu;
    *r = (r5 << 3) | (r5 >> 2);
    *g = (g6 << 2) | (g6 >> 4);
    *b = (b5 << 3) | (b5 >> 2);
}

static inline void s3tc_build_color_lut(const uint8_t *cblk, uint32_t allow_alpha, uint32_t lut[4]) {
    uint32_t c0 = s3tc_read_u16(cblk);
    uint32_t c1 = s3tc_read_u16(cblk + 2u);
    uint32_t r0, g0, b0, r1, g1, b1;
    s3tc_rgb565_to_rgb8(c0, &r0, &g0, &b0);
    s3tc_rgb565_to_rgb8(c1, &r1, &g1, &b1);

    lut[0] = 0xFF000000u | (r0 << 16) | (g0 << 8) | b0;
    lut[1] = 0xFF000000u | (r1 << 16) | (g1 << 8) | b1;

    if (!allow_alpha || c0 > c1) {
        uint32_t r2 = (2u * r0 + r1 + 1u) / 3u;
        uint32_t g2 = (2u * g0 + g1 + 1u) / 3u;
        uint32_t b2 = (2u * b0 + b1 + 1u) / 3u;
        uint32_t r3 = (r0 + 2u * r1 + 1u) / 3u;
        uint32_t g3 = (g0 + 2u * g1 + 1u) / 3u;
        uint32_t b3 = (b0 + 2u * b1 + 1u) / 3u;
        lut[2] = 0xFF000000u | (r2 << 16) | (g2 << 8) | b2;
        lut[3] = 0xFF000000u | (r3 << 16) | (g3 << 8) | b3;
    } else {
        uint32_t r2 = (r0 + r1) >> 1;
        uint32_t g2 = (g0 + g1) >> 1;
        uint32_t b2 = (b0 + b1) >> 1;
        lut[2] = 0xFF000000u | (r2 << 16) | (g2 << 8) | b2;
        lut[3] = 0x00000000u; /* 1-bit punchthrough transparent */
    }
}

void hx_d3d7_decode_s3tc_argb8888(uint32_t fourcc, uint32_t w, uint32_t h,
                                  const uint8_t *src, uint32_t *dst) {
    if (!src || !dst || w == 0u || h == 0u) return;

    uint32_t bx_cnt = (w + 3u) >> 2;
    uint32_t by_cnt = (h + 3u) >> 2;
    uint32_t blk_bytes = (fourcc == HX_FOURCC_DXT1) ? 8u : 16u;
    const uint8_t *blk = src;

    for (uint32_t by = 0u; by < by_cnt; by++) {
        uint32_t py_base = by << 2;
        for (uint32_t bx = 0u; bx < bx_cnt; bx++, blk += blk_bytes) {
            uint32_t px_base = bx << 2;
            uint32_t clut[4];

            if (fourcc == HX_FOURCC_DXT1) {
                s3tc_build_color_lut(blk, 1u, clut);
                uint32_t cidx = s3tc_read_u32(blk + 4u);
                for (uint32_t ty = 0u; ty < 4u; ty++) {
                    uint32_t y = py_base + ty;
                    if (y >= h) break;
                    uint32_t *row = dst + y * w;
                    for (uint32_t tx = 0u; tx < 4u; tx++) {
                        uint32_t x = px_base + tx;
                        uint32_t sel = (cidx >> ((ty * 4u + tx) * 2u)) & 3u;
                        if (x < w) row[x] = clut[sel];
                    }
                }
            } else if (fourcc == HX_FOURCC_DXT3) {
                s3tc_build_color_lut(blk + 8u, 0u, clut);
                uint32_t cidx = s3tc_read_u32(blk + 12u);
                for (uint32_t ty = 0u; ty < 4u; ty++) {
                    uint32_t y = py_base + ty;
                    if (y >= h) break;
                    uint32_t *row = dst + y * w;
                    uint32_t arow = s3tc_read_u16(blk + ty * 2u);
                    for (uint32_t tx = 0u; tx < 4u; tx++) {
                        uint32_t x = px_base + tx;
                        uint32_t a4 = (arow >> (tx * 4u)) & 0xFu;
                        uint32_t a8 = (a4 << 4) | a4;
                        uint32_t sel = (cidx >> ((ty * 4u + tx) * 2u)) & 3u;
                        if (x < w) {
                            row[x] = (clut[sel] & 0x00FFFFFFu) | (a8 << 24);
                        }
                    }
                }
            } else if (fourcc == HX_FOURCC_DXT5) {
                uint32_t a0 = (uint32_t)blk[0];
                uint32_t a1 = (uint32_t)blk[1];
                uint32_t alut[8];
                alut[0] = a0;
                alut[1] = a1;
                if (a0 > a1) {
                    alut[2] = (6u * a0 + 1u * a1 + 3u) / 7u;
                    alut[3] = (5u * a0 + 2u * a1 + 3u) / 7u;
                    alut[4] = (4u * a0 + 3u * a1 + 3u) / 7u;
                    alut[5] = (3u * a0 + 4u * a1 + 3u) / 7u;
                    alut[6] = (2u * a0 + 5u * a1 + 3u) / 7u;
                    alut[7] = (1u * a0 + 6u * a1 + 3u) / 7u;
                } else {
                    alut[2] = (4u * a0 + 1u * a1 + 2u) / 5u;
                    alut[3] = (3u * a0 + 2u * a1 + 2u) / 5u;
                    alut[4] = (2u * a0 + 3u * a1 + 2u) / 5u;
                    alut[5] = (1u * a0 + 4u * a1 + 2u) / 5u;
                    alut[6] = 0u;
                    alut[7] = 255u;
                }
                /* 16 x 3-bit indices packed LSB-first in blk[2..7] (two 24-bit halves) */
                uint32_t abits_lo = (uint32_t)blk[2] | ((uint32_t)blk[3] << 8) | ((uint32_t)blk[4] << 16);
                uint32_t abits_hi = (uint32_t)blk[5] | ((uint32_t)blk[6] << 8) | ((uint32_t)blk[7] << 16);

                s3tc_build_color_lut(blk + 8u, 0u, clut);
                uint32_t cidx = s3tc_read_u32(blk + 12u);

                for (uint32_t ty = 0u; ty < 4u; ty++) {
                    uint32_t y = py_base + ty;
                    if (y >= h) break;
                    uint32_t *row = dst + y * w;
                    for (uint32_t tx = 0u; tx < 4u; tx++) {
                        uint32_t x = px_base + tx;
                        uint32_t pidx = ty * 4u + tx;
                        uint32_t asel = (pidx < 8u)
                            ? ((abits_lo >> (pidx * 3u)) & 7u)
                            : ((abits_hi >> ((pidx - 8u) * 3u)) & 7u);
                        uint32_t csel = (cidx >> (pidx * 2u)) & 3u;
                        if (x < w) {
                            row[x] = (clut[csel] & 0x00FFFFFFu) | (alut[asel] << 24);
                        }
                    }
                }
            }
        }
    }
}
