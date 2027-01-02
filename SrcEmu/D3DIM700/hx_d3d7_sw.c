/*
 * HX-DOS-X Milestone 4 Phase 4A: Reference Software Rasterizer (SW-RGB)
 *
 * Supports:
 *   - 16bpp (RGB565) and 32bpp (XRGB8888) render targets
 *   - 16-bit (Z16) and 32-bit (Z24S8) Z-buffers, all 8 D3DCMP_* functions
 *   - Perspective-correct 2-stage multitexturing (RGB565, ARGB1555, ARGB4444,
 *     XRGB1555, XRGB8888, ARGB8888; WRAP/CLAMP/MIRROR; point & bilinear)
 *   - TSS ops (DISABLE, SELECTARG1/2, MODULATE/2X/4X, ADD, ADDSIGNED,
 *     SUBTRACT, BLENDTEXTUREALPHA, BLENDDIFFUSEALPHA, BLENDFACTORALPHA,
 *     BLENDCURRENTALPHA; D3DTA_COMPLEMENT & D3DTA_ALPHAREPLICATE)
 *   - Gouraud/Flat shading, Wireframe/Point fill modes
 *   - Alpha test, ColorKey, Alpha blend, Linear Fog
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2, zero CRT / libgcc / libm.
 */

#include "hx_d3d7_internal.h"

/* ============================================================================
 * Pixel Format Helpers
 * ============================================================================ */
static inline float sw_fast_log2f(float x) {
    if (x <= 1e-12f) return -32.0f;
    union { float f; uint32_t u; } v;
    v.f = x;
    int32_t exp = (int32_t)((v.u >> 23) & 0xFFu) - 127;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u; /* mantissa in [1, 2) */
    float m = v.f - 1.0f;
    return (float)exp + m * (1.442695f - 0.442695f * m);
}

static inline uint32_t read_mip_texel_argb(const HX_D3D7_TEX_VIEW *tv,
                                           const HX_D3D7_MIP_LEVEL *ml,
                                           int32_t tx, int32_t ty) {
    if (ml->s3tc_argb) {
        return ml->s3tc_argb[(uint32_t)ty * ml->width + (uint32_t)tx];
    }
    const uint8_t *row = ml->bits + ty * ml->pitch;
    if (tv->bpp == 16u) {
        uint16_t p = ((const uint16_t *)row)[tx];
        uint32_t a, r, g, b;
        if (tv->amask == 0xF000u) { /* ARGB4444 */
            a = (uint32_t)((p >> 12) & 0xFu); a |= (a << 4);
            r = (uint32_t)((p >>  8) & 0xFu); r |= (r << 4);
            g = (uint32_t)((p >>  4) & 0xFu); g |= (g << 4);
            b = (uint32_t)( p        & 0xFu); b |= (b << 4);
        } else if (tv->amask == 0x8000u) { /* ARGB1555 */
            a = (p & 0x8000u) ? 255u : 0u;
            r = (uint32_t)((p >> 10) & 0x1Fu); r = (r << 3) | (r >> 2);
            g = (uint32_t)((p >>  5) & 0x1Fu); g = (g << 3) | (g >> 2);
            b = (uint32_t)( p        & 0x1Fu); b = (b << 3) | (b >> 2);
        } else if (tv->gmask == 0x03E0u) { /* XRGB1555 */
            a = 255u;
            r = (uint32_t)((p >> 10) & 0x1Fu); r = (r << 3) | (r >> 2);
            g = (uint32_t)((p >>  5) & 0x1Fu); g = (g << 3) | (g >> 2);
            b = (uint32_t)( p        & 0x1Fu); b = (b << 3) | (b >> 2);
        } else { /* RGB565 */
            a = 255u;
            r = (uint32_t)((p >> 11) & 0x1Fu); r = (r << 3) | (r >> 2);
            g = (uint32_t)((p >>  5) & 0x3Fu); g = (g << 2) | (g >> 4);
            b = (uint32_t)( p        & 0x1Fu); b = (b << 3) | (b >> 2);
        }
        return (a << 24) | (r << 16) | (g << 8) | b;
    } else if (tv->bpp == 32u) {
        uint32_t p = ((const uint32_t *)row)[tx];
        if (tv->amask == 0u) p |= 0xFF000000u;
        return p;
    }
    return 0xFFFFFFFFu;
}

static inline int32_t wrap_coord(int32_t c, int32_t dim, uint32_t mode) {
    if (dim <= 1) return 0;
    if (mode == HX_D3DTADDRESS_CLAMP) {
        if (c < 0) return 0;
        if (c >= dim) return dim - 1;
        return c;
    }
    if (mode == HX_D3DTADDRESS_MIRROR) {
        int32_t period = dim * 2;
        int32_t m = c % period;
        if (m < 0) m += period;
        if (m >= dim) m = (period - 1) - m;
        return m;
    }
    /* Default: WRAP */
    int32_t m = c % dim;
    if (m < 0) m += dim;
    return m;
}

static inline void sample_mip_level(const HX_D3D7_TEX_VIEW *tv,
                                    uint32_t level,
                                    float u, float v,
                                    uint32_t addr_u, uint32_t addr_v,
                                    uint32_t is_linear,
                                    uint32_t *or_r, uint32_t *or_g, uint32_t *or_b, uint32_t *or_a,
                                    uint32_t *ck_hit) {
    const HX_D3D7_MIP_LEVEL *ml = &tv->mips[level];
    int32_t w = (int32_t)ml->width;
    int32_t h = (int32_t)ml->height;
    float fu = u * (float)w;
    float fv = v * (float)h;

    if (is_linear) {
        fu -= 0.5f;
        fv -= 0.5f;
        int32_t ix = (int32_t)fu;
        int32_t iy = (int32_t)fv;
        if (fu < (float)ix) ix--;
        if (fv < (float)iy) iy--;
        int32_t fx = (int32_t)((fu - (float)ix) * 256.0f);
        int32_t fy = (int32_t)((fv - (float)iy) * 256.0f);
        if (fx < 0) fx = 0;
        if (fx > 256) fx = 256;
        if (fy < 0) fy = 0;
        if (fy > 256) fy = 256;
        int32_t ix0 = wrap_coord(ix,     w, addr_u);
        int32_t ix1 = wrap_coord(ix + 1, w, addr_u);
        int32_t iy0 = wrap_coord(iy,     h, addr_v);
        int32_t iy1 = wrap_coord(iy + 1, h, addr_v);

        uint32_t c00 = read_mip_texel_argb(tv, ml, ix0, iy0);
        uint32_t c10 = read_mip_texel_argb(tv, ml, ix1, iy0);
        uint32_t c01 = read_mip_texel_argb(tv, ml, ix0, iy1);
        uint32_t c11 = read_mip_texel_argb(tv, ml, ix1, iy1);

        uint32_t w00 = (uint32_t)((256 - fx) * (256 - fy));
        uint32_t w10 = (uint32_t)(fx * (256 - fy));
        uint32_t w01 = (uint32_t)((256 - fx) * fy);
        uint32_t w11 = (uint32_t)(fx * fy);

        *or_a = (((c00 >> 24) & 0xFFu) * w00 + ((c10 >> 24) & 0xFFu) * w10 +
                 ((c01 >> 24) & 0xFFu) * w01 + ((c11 >> 24) & 0xFFu) * w11) >> 16;
        *or_r = (((c00 >> 16) & 0xFFu) * w00 + ((c10 >> 16) & 0xFFu) * w10 +
                 ((c01 >> 16) & 0xFFu) * w01 + ((c11 >> 16) & 0xFFu) * w11) >> 16;
        *or_g = (((c00 >>  8) & 0xFFu) * w00 + ((c10 >>  8) & 0xFFu) * w10 +
                 ((c01 >>  8) & 0xFFu) * w01 + ((c11 >>  8) & 0xFFu) * w11) >> 16;
        *or_b = (( c00        & 0xFFu) * w00 + ( c10        & 0xFFu) * w10 +
                 ( c01        & 0xFFu) * w01 + ( c11        & 0xFFu) * w11) >> 16;
        if (ck_hit && tv->ck_enable && !ml->s3tc_argb) {
            uint32_t raw = (tv->bpp == 16u)
                ? (uint32_t)(((const uint16_t *)(ml->bits + iy0 * ml->pitch))[ix0])
                : (((const uint32_t *)(ml->bits + iy0 * ml->pitch))[ix0]);
            *ck_hit = (raw >= tv->ck_low && raw <= tv->ck_high) ? 1u : 0u;
        }
    } else {
        int32_t ix = (int32_t)fu;
        int32_t iy = (int32_t)fv;
        if (fu < (float)ix) ix--;
        if (fv < (float)iy) iy--;
        ix = wrap_coord(ix, w, addr_u);
        iy = wrap_coord(iy, h, addr_v);
        if (ck_hit && tv->ck_enable && !ml->s3tc_argb) {
            uint32_t raw = (tv->bpp == 16u)
                ? (uint32_t)(((const uint16_t *)(ml->bits + iy * ml->pitch))[ix])
                : (((const uint32_t *)(ml->bits + iy * ml->pitch))[ix]);
            *ck_hit = (raw >= tv->ck_low && raw <= tv->ck_high) ? 1u : 0u;
        }
        uint32_t c = read_mip_texel_argb(tv, ml, ix, iy);
        *or_a = (c >> 24) & 0xFFu;
        *or_r = (c >> 16) & 0xFFu;
        *or_g = (c >>  8) & 0xFFu;
        *or_b =  c        & 0xFFu;
    }
}

static inline void sample_texture_lod(const HX_D3D7_TEX_VIEW *tv,
                                      float u, float v, float lod,
                                      uint32_t addr_u, uint32_t addr_v,
                                      uint32_t mag_f, uint32_t min_f, uint32_t mip_f,
                                      uint32_t max_mip_level, float lod_bias,
                                      uint32_t *or_r, uint32_t *or_g, uint32_t *or_b, uint32_t *or_a,
                                      uint32_t *ck_hit) {
    uint32_t cnt = (tv->mip_count > 0u) ? tv->mip_count : 1u;
    uint32_t min_l = (max_mip_level >= cnt) ? (cnt - 1u) : max_mip_level;
    uint32_t max_l = cnt - 1u;
    uint32_t is_linear = (lod <= 0.0f)
        ? ((mag_f == HX_D3DTFG_LINEAR) ? 1u : 0u)
        : ((min_f == HX_D3DTFN_LINEAR) ? 1u : 0u);

    if (cnt <= 1u || mip_f == HX_D3DTFP_NONE) {
        sample_mip_level(tv, min_l, u, v, addr_u, addr_v, is_linear,
                         or_r, or_g, or_b, or_a, ck_hit);
        return;
    }

    float flod = lod + lod_bias;
    if (flod < (float)min_l) flod = (float)min_l;
    if (flod > (float)max_l) flod = (float)max_l;

    if (mip_f == HX_D3DTFP_POINT) {
        uint32_t lvl = (uint32_t)hx_d3d_clampi((int32_t)(flod + 0.5f), (int32_t)min_l, (int32_t)max_l);
        sample_mip_level(tv, lvl, u, v, addr_u, addr_v, is_linear,
                         or_r, or_g, or_b, or_a, ck_hit);
        return;
    }

    /* HX_D3DTFP_LINEAR: trilinear blend between l0 and l1 */
    uint32_t l0 = (uint32_t)hx_d3d_clampi((int32_t)flod, (int32_t)min_l, (int32_t)max_l);
    uint32_t l1 = (l0 + 1u <= max_l) ? (l0 + 1u) : max_l;
    uint32_t frac = (uint32_t)hx_d3d_clampi((int32_t)((flod - (float)l0) * 256.0f + 0.5f), 0, 256);

    if (l0 == l1 || frac == 0u) {
        sample_mip_level(tv, l0, u, v, addr_u, addr_v, is_linear,
                         or_r, or_g, or_b, or_a, ck_hit);
        return;
    }

    uint32_t r0, g0, b0, a0, r1, g1, b1, a1;
    uint32_t ck0 = 0u, ck1 = 0u;
    sample_mip_level(tv, l0, u, v, addr_u, addr_v, is_linear,
                     &r0, &g0, &b0, &a0, ck_hit ? &ck0 : HX_NULL);
    sample_mip_level(tv, l1, u, v, addr_u, addr_v, is_linear,
                     &r1, &g1, &b1, &a1, ck_hit ? &ck1 : HX_NULL);
    uint32_t inv = 256u - frac;
    *or_r = (r0 * inv + r1 * frac + 128u) >> 8;
    *or_g = (g0 * inv + g1 * frac + 128u) >> 8;
    *or_b = (b0 * inv + b1 * frac + 128u) >> 8;
    *or_a = (a0 * inv + a1 * frac + 128u) >> 8;
    if (ck_hit) *ck_hit = (frac < 128u) ? ck0 : ck1;
}

static inline void select_tss_arg(uint32_t arg,
                                  uint32_t dr, uint32_t dg, uint32_t db, uint32_t da,
                                  uint32_t cr, uint32_t cg, uint32_t cb, uint32_t ca,
                                  uint32_t tr, uint32_t tg, uint32_t tb, uint32_t ta,
                                  uint32_t fr, uint32_t fg, uint32_t fb, uint32_t fa,
                                  uint32_t sr, uint32_t sg, uint32_t sb,
                                  uint32_t *or_r, uint32_t *or_g, uint32_t *or_b, uint32_t *or_a) {
    uint32_t r = 255u, g = 255u, b = 255u, a = 255u;
    switch (arg & HX_D3DTA_SELECTMASK) {
        case HX_D3DTA_DIFFUSE:  r = dr; g = dg; b = db; a = da; break;
        case HX_D3DTA_CURRENT:  r = cr; g = cg; b = cb; a = ca; break;
        case HX_D3DTA_TEXTURE:  r = tr; g = tg; b = tb; a = ta; break;
        case HX_D3DTA_TFACTOR:  r = fr; g = fg; b = fb; a = fa; break;
        case HX_D3DTA_SPECULAR: r = sr; g = sg; b = sb; a = 255u; break;
        default: break;
    }
    if (arg & HX_D3DTA_ALPHAREPLICATE) { r = a; g = a; b = a; }
    if (arg & HX_D3DTA_COMPLEMENT) {
        r = 255u - r; g = 255u - g; b = 255u - b; a = 255u - a;
    }
    *or_r = r; *or_g = g; *or_b = b; *or_a = a;
}

static inline uint32_t apply_tss_op_ch(uint32_t op, uint32_t a1, uint32_t a2,
                                       uint32_t da, uint32_t ta, uint32_t fa, uint32_t ca) {
    uint32_t res = a1;
    switch (op) {
        case HX_D3DTOP_SELECTARG1: res = a1; break;
        case HX_D3DTOP_SELECTARG2: res = a2; break;
        case HX_D3DTOP_MODULATE:   res = (a1 * a2) / 255u; break;
        case HX_D3DTOP_MODULATE2X: res = ((a1 * a2) * 2u) / 255u; break;
        case HX_D3DTOP_MODULATE4X: res = ((a1 * a2) * 4u) / 255u; break;
        case HX_D3DTOP_ADD:        res = a1 + a2; break;
        case HX_D3DTOP_ADDSIGNED: {
            int32_t v = (int32_t)a1 + (int32_t)a2 - 128;
            res = (v < 0) ? 0u : (uint32_t)v;
            break;
        }
        case HX_D3DTOP_SUBTRACT:   res = (a1 > a2) ? (a1 - a2) : 0u; break;
        case HX_D3DTOP_BLENDDIFFUSEALPHA:
            res = (a1 * da + a2 * (255u - da)) / 255u; break;
        case HX_D3DTOP_BLENDTEXTUREALPHA:
            res = (a1 * ta + a2 * (255u - ta)) / 255u; break;
        case HX_D3DTOP_BLENDFACTORALPHA:
            res = (a1 * fa + a2 * (255u - fa)) / 255u; break;
        case HX_D3DTOP_BLENDCURRENTALPHA:
            res = (a1 * ca + a2 * (255u - ca)) / 255u; break;
        default: res = a1; break;
    }
    return (res > 255u) ? 255u : res;
}

static inline uint32_t cmp_u32(uint32_t func, uint32_t src, uint32_t dst) {
    switch (func) {
        case HX_D3DCMP_NEVER:        return 0u;
        case HX_D3DCMP_LESS:         return (src <  dst) ? 1u : 0u;
        case HX_D3DCMP_EQUAL:        return (src == dst) ? 1u : 0u;
        case HX_D3DCMP_LESSEQUAL:    return (src <= dst) ? 1u : 0u;
        case HX_D3DCMP_GREATER:      return (src >  dst) ? 1u : 0u;
        case HX_D3DCMP_NOTEQUAL:     return (src != dst) ? 1u : 0u;
        case HX_D3DCMP_GREATEREQUAL: return (src >= dst) ? 1u : 0u;
        default:                     return 1u;
    }
}

static inline uint32_t blend_factor(uint32_t mode, uint32_t sc, uint32_t sa, uint32_t dc, uint32_t da) {
    switch (mode) {
        case HX_D3DBLEND_ZERO:         return 0u;
        case HX_D3DBLEND_ONE:          return 255u;
        case HX_D3DBLEND_SRCCOLOR:     return sc;
        case HX_D3DBLEND_INVSRCCOLOR:  return 255u - sc;
        case HX_D3DBLEND_SRCALPHA:     return sa;
        case HX_D3DBLEND_INVSRCALPHA:  return 255u - sa;
        case HX_D3DBLEND_DESTALPHA:    return da;
        case HX_D3DBLEND_INVDESTALPHA: return 255u - da;
        case HX_D3DBLEND_DESTCOLOR:    return dc;
        case HX_D3DBLEND_INVDESTCOLOR: return 255u - dc;
        default:                       return 255u;
    }
}

static inline uint8_t apply_stencil_op(uint32_t op, uint8_t cur, uint8_t ref) {
    switch (op) {
        case HX_D3DSTENCILOP_ZERO:    return 0u;
        case HX_D3DSTENCILOP_REPLACE: return ref;
        case HX_D3DSTENCILOP_INCRSAT: return (cur < 255u) ? (uint8_t)(cur + 1u) : 255u;
        case HX_D3DSTENCILOP_DECRSAT: return (cur > 0u)   ? (uint8_t)(cur - 1u) : 0u;
        case HX_D3DSTENCILOP_INVERT:  return (uint8_t)(~cur);
        case HX_D3DSTENCILOP_INCR:    return (uint8_t)(cur + 1u);
        case HX_D3DSTENCILOP_DECR:    return (uint8_t)(cur - 1u);
        case HX_D3DSTENCILOP_KEEP:
        default:                      return cur;
    }
}

static inline void write_stencil_masked(uint32_t *zp, uint8_t new_s, uint8_t wmask) {
    uint8_t cur = (uint8_t)((*zp) >> 24);
    uint8_t res = (uint8_t)((cur & (uint8_t)(~wmask)) | (new_s & wmask));
    *zp = (*zp & 0x00FFFFFFu) | ((uint32_t)res << 24);
}

static inline void write_pixel(HX_D3D7_DEVICE *dev, int32_t x, int32_t y,
                               uint32_t r, uint32_t g, uint32_t b, uint32_t a,
                               float z) {
    if (x < (int32_t)dev->vp.dwX || x >= (int32_t)(dev->vp.dwX + dev->vp.dwWidth) ||
        y < (int32_t)dev->vp.dwY || y >= (int32_t)(dev->vp.dwY + dev->vp.dwHeight) ||
        x < 0 || x >= (int32_t)dev->rt.width || y < 0 || y >= (int32_t)dev->rt.height) {
        return;
    }

    /* Alpha test */
    if (dev->rs[HX_D3DRS_ALPHATESTENABLE]) {
        uint32_t aref = dev->rs[HX_D3DRS_ALPHAREF] & 0xFFu;
        if (!cmp_u32(dev->rs[HX_D3DRS_ALPHAFUNC], a, aref)) {
            dev->stats.pixels_afail++;
            return;
        }
    }

    /* Stencil test (32-bit Z24S8 only; DX7 order: (ref & mask) <func> (buf & mask)) */
    uint32_t has_sten = (dev->rs[HX_D3DRS_STENCILENABLE] != 0u &&
                         dev->rt.zb_bits && dev->rt.zb_bpp == 32u) ? 1u : 0u;
    uint32_t *zp32 = HX_NULL;
    uint8_t sbuf = 0u, sref = 0u, swmask = 0xFFu;
    if (has_sten) {
        zp32   = (uint32_t *)(dev->rt.zb_bits + y * dev->rt.zb_pitch) + x;
        sbuf   = (uint8_t)((*zp32) >> 24);
        sref   = (uint8_t)(dev->rs[HX_D3DRS_STENCILREF] & 0xFFu);
        uint32_t smask = dev->rs[HX_D3DRS_STENCILMASK] & 0xFFu;
        swmask = (uint8_t)(dev->rs[HX_D3DRS_STENCILWRITEMASK] & 0xFFu);
        if (!cmp_u32(dev->rs[HX_D3DRS_STENCILFUNC], (uint32_t)sref & smask, (uint32_t)sbuf & smask)) {
            uint8_t ns = apply_stencil_op(dev->rs[HX_D3DRS_STENCILFAIL], sbuf, sref);
            write_stencil_masked(zp32, ns, swmask);
            dev->stats.pixels_zfail++;
            return;
        }
    }

    /* Z-buffer test */
    uint32_t z_val = 0u;
    uint32_t has_zb = (dev->rt.zb_bits && dev->rs[HX_D3DRS_ZENABLE] != HX_D3DZB_FALSE) ? 1u : 0u;
    if (has_zb) {
        float zc = hx_d3d_clampf(z, 0.0f, 1.0f);
        if (dev->rt.zb_bpp == 16u) {
            z_val = (uint32_t)(zc * 65535.0f + 0.5f);
            uint16_t *zp = (uint16_t *)(dev->rt.zb_bits + y * dev->rt.zb_pitch) + x;
            if (!cmp_u32(dev->rs[HX_D3DRS_ZFUNC], z_val, (uint32_t)*zp)) {
                dev->stats.pixels_zfail++;
                return;
            }
        } else {
            z_val = (uint32_t)(zc * 16777215.0f);
            if (z_val > 0x00FFFFFFu) z_val = 0x00FFFFFFu;
            uint32_t *zp = (uint32_t *)(dev->rt.zb_bits + y * dev->rt.zb_pitch) + x;
            if (!cmp_u32(dev->rs[HX_D3DRS_ZFUNC], z_val, (*zp) & 0x00FFFFFFu)) {
                if (has_sten) {
                    uint8_t ns = apply_stencil_op(dev->rs[HX_D3DRS_STENCILZFAIL], sbuf, sref);
                    write_stencil_masked(zp32, ns, swmask);
                }
                dev->stats.pixels_zfail++;
                return;
            }
        }
    }

    if (has_sten) {
        uint8_t ns = apply_stencil_op(dev->rs[HX_D3DRS_STENCILPASS], sbuf, sref);
        write_stencil_masked(zp32, ns, swmask);
    }

    if (!dev->rt.rt_bits) return;
    uint8_t *row = dev->rt.rt_bits + y * dev->rt.rt_pitch;

    /* Alpha blending */
    if (dev->rs[HX_D3DRS_ALPHABLENDENABLE]) {
        uint32_t dr, dg, db;
        if (dev->rt.rt_bpp == 16u) {
            uint16_t dp = ((uint16_t *)row)[x];
            dr = (uint32_t)((dp >> 11) & 0x1Fu); dr = (dr << 3) | (dr >> 2);
            dg = (uint32_t)((dp >>  5) & 0x3Fu); dg = (dg << 2) | (dg >> 4);
            db = (uint32_t)( dp        & 0x1Fu); db = (db << 3) | (db >> 2);
        } else {
            uint32_t dp = ((uint32_t *)row)[x];
            dr = (dp >> 16) & 0xFFu;
            dg = (dp >>  8) & 0xFFu;
            db =  dp        & 0xFFu;
        }
        uint32_t sb = dev->rs[HX_D3DRS_SRCBLEND];
        uint32_t dbm = dev->rs[HX_D3DRS_DESTBLEND];
        r = (r * blend_factor(sb, r, a, dr, 255u) + dr * blend_factor(dbm, r, a, dr, 255u)) / 255u;
        g = (g * blend_factor(sb, g, a, dg, 255u) + dg * blend_factor(dbm, g, a, dg, 255u)) / 255u;
        b = (b * blend_factor(sb, b, a, db, 255u) + db * blend_factor(dbm, b, a, db, 255u)) / 255u;
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
    }

    if (dev->rt.rt_bpp == 16u) {
        ((uint16_t *)row)[x] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    } else if (dev->rt.rt_bpp == 32u) {
        ((uint32_t *)row)[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }

    if (has_zb && dev->rs[HX_D3DRS_ZWRITEENABLE]) {
        if (dev->rt.zb_bpp == 16u) {
            ((uint16_t *)(dev->rt.zb_bits + y * dev->rt.zb_pitch))[x] = (uint16_t)z_val;
        } else {
            uint32_t *zp = (uint32_t *)(dev->rt.zb_bits + y * dev->rt.zb_pitch) + x;
            *zp = (*zp & 0xFF000000u) | (z_val & 0x00FFFFFFu);
        }
    }

    dev->stats.pixels_drawn++;
}

static inline void shade_and_write(HX_D3D7_DEVICE *dev, int32_t x, int32_t y,
                                   float z, float fog_f,
                                   float dr_f, float dg_f, float db_f, float da_f,
                                   float sr_f, float sg_f, float sb_f,
                                   float u0, float v0, float lod0,
                                   float u1, float v1, float lod1) {
    uint32_t dr = (uint32_t)hx_d3d_clampi((int32_t)(dr_f * 255.0f + 0.5f), 0, 255);
    uint32_t dg = (uint32_t)hx_d3d_clampi((int32_t)(dg_f * 255.0f + 0.5f), 0, 255);
    uint32_t db = (uint32_t)hx_d3d_clampi((int32_t)(db_f * 255.0f + 0.5f), 0, 255);
    uint32_t da = (uint32_t)hx_d3d_clampi((int32_t)(da_f * 255.0f + 0.5f), 0, 255);
    uint32_t sr = (uint32_t)hx_d3d_clampi((int32_t)(sr_f * 255.0f + 0.5f), 0, 255);
    uint32_t sg = (uint32_t)hx_d3d_clampi((int32_t)(sg_f * 255.0f + 0.5f), 0, 255);
    uint32_t sb = (uint32_t)hx_d3d_clampi((int32_t)(sb_f * 255.0f + 0.5f), 0, 255);

    uint32_t cr = dr, cg = dg, cb = db, ca = da;
    uint32_t tf = dev->rs[HX_D3DRS_TEXTUREFACTOR];
    uint32_t fa = (tf >> 24) & 0xFFu;
    uint32_t fr = (tf >> 16) & 0xFFu;
    uint32_t fg = (tf >>  8) & 0xFFu;
    uint32_t fb =  tf        & 0xFFu;

    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        uint32_t cop = dev->tss[s][HX_D3DTSS_COLOROP];
        if (cop == HX_D3DTOP_DISABLE) break;
        uint32_t aop = dev->tss[s][HX_D3DTSS_ALPHAOP];

        uint32_t tr = 255u, tg = 255u, tb = 255u, ta = 255u;
        const HX_D3D7_TEX_VIEW *tv = &dev->tex_view[s];
        if (tv->locked && tv->bits) {
            uint32_t tci = dev->tss[s][HX_D3DTSS_TEXCOORDINDEX] & 0x7u;
            float su = (tci == 1u) ? u1 : u0;
            float sv = (tci == 1u) ? v1 : v0;
            float slod = (tci == 1u) ? lod1 : lod0;
            uint32_t ck_hit = 0u;
            sample_texture_lod(tv, su, sv, slod,
                               dev->tss[s][HX_D3DTSS_ADDRESSU],
                               dev->tss[s][HX_D3DTSS_ADDRESSV],
                               dev->tss[s][HX_D3DTSS_MAGFILTER],
                               dev->tss[s][HX_D3DTSS_MINFILTER],
                               dev->tss[s][HX_D3DTSS_MIPFILTER],
                               dev->tss[s][HX_D3DTSS_MAXMIPLEVEL],
                               hx_d3d_u32_to_f(dev->tss[s][HX_D3DTSS_MIPMAPLODBIAS]),
                               &tr, &tg, &tb, &ta,
                               dev->rs[HX_D3DRS_COLORKEYENABLE] ? &ck_hit : HX_NULL);
            if (ck_hit) return;
        }

        uint32_t a1r, a1g, a1b, a1a, a2r, a2g, a2b, a2a;
        select_tss_arg(dev->tss[s][HX_D3DTSS_COLORARG1],
                       dr, dg, db, da, cr, cg, cb, ca, tr, tg, tb, ta, fr, fg, fb, fa, sr, sg, sb,
                       &a1r, &a1g, &a1b, &a1a);
        select_tss_arg(dev->tss[s][HX_D3DTSS_COLORARG2],
                       dr, dg, db, da, cr, cg, cb, ca, tr, tg, tb, ta, fr, fg, fb, fa, sr, sg, sb,
                       &a2r, &a2g, &a2b, &a2a);
        uint32_t nr = apply_tss_op_ch(cop, a1r, a2r, da, ta, fa, ca);
        uint32_t ng = apply_tss_op_ch(cop, a1g, a2g, da, ta, fa, ca);
        uint32_t nb = apply_tss_op_ch(cop, a1b, a2b, da, ta, fa, ca);

        uint32_t na = ca;
        if (aop != HX_D3DTOP_DISABLE) {
            uint32_t aa1r, aa1g, aa1b, aa1a, aa2r, aa2g, aa2b, aa2a;
            select_tss_arg(dev->tss[s][HX_D3DTSS_ALPHAARG1],
                           dr, dg, db, da, cr, cg, cb, ca, tr, tg, tb, ta, fr, fg, fb, fa, sr, sg, sb,
                           &aa1r, &aa1g, &aa1b, &aa1a);
            select_tss_arg(dev->tss[s][HX_D3DTSS_ALPHAARG2],
                           dr, dg, db, da, cr, cg, cb, ca, tr, tg, tb, ta, fr, fg, fb, fa, sr, sg, sb,
                           &aa2r, &aa2g, &aa2b, &aa2a);
            na = apply_tss_op_ch(aop, aa1a, aa2a, da, ta, fa, ca);
        }
        cr = nr; cg = ng; cb = nb; ca = na;
    }

    if (dev->rs[HX_D3DRS_SPECULARENABLE]) {
        cr += sr; if (cr > 255u) cr = 255u;
        cg += sg; if (cg > 255u) cg = 255u;
        cb += sb; if (cb > 255u) cb = 255u;
    }

    if (dev->rs[HX_D3DRS_FOGENABLE]) {
        uint32_t fc = dev->rs[HX_D3DRS_FOGCOLOR];
        uint32_t fog_r = (fc >> 16) & 0xFFu;
        uint32_t fog_g = (fc >>  8) & 0xFFu;
        uint32_t fog_b =  fc        & 0xFFu;
        uint32_t ff = (uint32_t)hx_d3d_clampi((int32_t)(fog_f * 255.0f + 0.5f), 0, 255);
        uint32_t inv_ff = 255u - ff;
        cr = (cr * ff + fog_r * inv_ff) / 255u;
        cg = (cg * ff + fog_g * inv_ff) / 255u;
        cb = (cb * ff + fog_b * inv_ff) / 255u;
    }

    write_pixel(dev, x, y, cr, cg, cb, ca, z);
}

/* ============================================================================
 * Backend Operations
 * ============================================================================ */
static uint32_t HX_STDCALL sw_begin_scene(HX_D3D7_DEVICE *dev) {
    (void)dev;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL sw_end_scene(HX_D3D7_DEVICE *dev) {
    (void)dev;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL sw_clear(HX_D3D7_DEVICE *dev,
                                    uint32_t count,
                                    const HX_D3DRECT *rects,
                                    uint32_t flags,
                                    HX_D3DCOLOR color,
                                    float z,
                                    uint32_t stencil) {
    HX_D3DRECT full;
    full.x1 = (int32_t)dev->vp.dwX;
    full.y1 = (int32_t)dev->vp.dwY;
    full.x2 = (int32_t)(dev->vp.dwX + dev->vp.dwWidth);
    full.y2 = (int32_t)(dev->vp.dwY + dev->vp.dwHeight);

    const HX_D3DRECT *list = (count > 0u && rects) ? rects : &full;
    uint32_t n = (count > 0u && rects) ? count : 1u;

    uint16_t c16 = (uint16_t)((((color >> 19) & 0x1Fu) << 11) |
                              (((color >> 10) & 0x3Fu) <<  5) |
                              (( color >>  3) & 0x1Fu));
    uint32_t c32 = color | 0xFF000000u;
    float zc = hx_d3d_clampf(z, 0.0f, 1.0f);
    uint16_t z16 = (uint16_t)(zc * 65535.0f + 0.5f);
    uint32_t z24 = (uint32_t)(zc * 16777215.0f);
    if (z24 > 0x00FFFFFFu) z24 = 0x00FFFFFFu;
    uint32_t s8  = (stencil & 0xFFu) << 24;
    uint32_t clr_z = (flags & HX_D3DCLEAR_ZBUFFER) ? 1u : 0u;
    uint32_t clr_s = (flags & HX_D3DCLEAR_STENCIL) ? 1u : 0u;

    for (uint32_t i = 0u; i < n; i++) {
        int32_t x1 = hx_d3d_clampi(list[i].x1, 0, (int32_t)dev->rt.width);
        int32_t y1 = hx_d3d_clampi(list[i].y1, 0, (int32_t)dev->rt.height);
        int32_t x2 = hx_d3d_clampi(list[i].x2, 0, (int32_t)dev->rt.width);
        int32_t y2 = hx_d3d_clampi(list[i].y2, 0, (int32_t)dev->rt.height);
        if (x2 <= x1 || y2 <= y1) continue;

        if ((flags & HX_D3DCLEAR_TARGET) && dev->rt.rt_bits) {
            for (int32_t y = y1; y < y2; y++) {
                uint8_t *row = dev->rt.rt_bits + y * dev->rt.rt_pitch;
                if (dev->rt.rt_bpp == 16u) {
                    uint16_t *p = (uint16_t *)row;
                    for (int32_t x = x1; x < x2; x++) p[x] = c16;
                } else if (dev->rt.rt_bpp == 32u) {
                    uint32_t *p = (uint32_t *)row;
                    for (int32_t x = x1; x < x2; x++) p[x] = c32;
                }
            }
        }

        if ((clr_z || clr_s) && dev->rt.zb_bits) {
            for (int32_t y = y1; y < y2; y++) {
                uint8_t *row = dev->rt.zb_bits + y * dev->rt.zb_pitch;
                if (dev->rt.zb_bpp == 16u) {
                    if (clr_z) {
                        uint16_t *p = (uint16_t *)row;
                        for (int32_t x = x1; x < x2; x++) p[x] = z16;
                    }
                } else if (dev->rt.zb_bpp == 32u) {
                    uint32_t *p = (uint32_t *)row;
                    if (clr_z && clr_s) {
                        uint32_t zs = s8 | (z24 & 0x00FFFFFFu);
                        for (int32_t x = x1; x < x2; x++) p[x] = zs;
                    } else if (clr_z) {
                        for (int32_t x = x1; x < x2; x++) p[x] = (p[x] & 0xFF000000u) | (z24 & 0x00FFFFFFu);
                    } else {
                        for (int32_t x = x1; x < x2; x++) p[x] = (p[x] & 0x00FFFFFFu) | s8;
                    }
                }
            }
        }
    }
    return HX_D3D_OK;
}

static void HX_STDCALL sw_draw_point(HX_D3D7_DEVICE *dev, const HX_D3D7_SVERT *v0) {
    shade_and_write(dev, (int32_t)(v0->sx + 0.5f), (int32_t)(v0->sy + 0.5f),
                    v0->sz, v0->fog,
                    v0->r, v0->g, v0->b, v0->a,
                    v0->sr, v0->sg, v0->sb,
                    v0->u0, v0->v0, 0.0f, v0->u1, v0->v1, 0.0f);
}

static void HX_STDCALL sw_draw_line(HX_D3D7_DEVICE *dev,
                                    const HX_D3D7_SVERT *v0,
                                    const HX_D3D7_SVERT *v1) {
    float dx = v1->sx - v0->sx;
    float dy = v1->sy - v0->sy;
    float steps = (hx_d3d_fabsf(dx) > hx_d3d_fabsf(dy)) ? hx_d3d_fabsf(dx) : hx_d3d_fabsf(dy);
    int32_t n = (int32_t)steps;
    if (n <= 0) { sw_draw_point(dev, v0); return; }
    if (n > 4096) n = 4096;
    float inv = 1.0f / (float)n;
    for (int32_t i = 0; i <= n; i++) {
        float t = (float)i * inv;
        float it = 1.0f - t;
        shade_and_write(dev,
                        (int32_t)(v0->sx * it + v1->sx * t + 0.5f),
                        (int32_t)(v0->sy * it + v1->sy * t + 0.5f),
                        v0->sz * it + v1->sz * t,
                        v0->fog * it + v1->fog * t,
                        v0->r * it + v1->r * t,
                        v0->g * it + v1->g * t,
                        v0->b * it + v1->b * t,
                        v0->a * it + v1->a * t,
                        v0->sr * it + v1->sr * t,
                        v0->sg * it + v1->sg * t,
                        v0->sb * it + v1->sb * t,
                        v0->u0 * it + v1->u0 * t,
                        v0->v0 * it + v1->v0 * t, 0.0f,
                        v0->u1 * it + v1->u1 * t,
                        v0->v1 * it + v1->v1 * t, 0.0f);
    }
}

HX_NO_SSE static void sw_yield_tick(void) {
    static uint32_t g_sw_yield_ctr = 0u;
    if ((++g_sw_yield_ctr & 3u) == 0u) {
        (void)SwitchToThread();
    }
}

static void HX_STDCALL sw_draw_tri(HX_D3D7_DEVICE *dev,
                                   const HX_D3D7_SVERT *v0,
                                   const HX_D3D7_SVERT *v1,
                                   const HX_D3D7_SVERT *v2) {
    sw_yield_tick();
    uint32_t fill = dev->rs[HX_D3DRS_FILLMODE];
    if (fill == HX_D3DFILL_POINT) {
        sw_draw_point(dev, v0);
        sw_draw_point(dev, v1);
        sw_draw_point(dev, v2);
        return;
    }
    if (fill == HX_D3DFILL_WIREFRAME) {
        sw_draw_line(dev, v0, v1);
        sw_draw_line(dev, v1, v2);
        sw_draw_line(dev, v2, v0);
        return;
    }

    float min_xf = v0->sx; if (v1->sx < min_xf) min_xf = v1->sx; if (v2->sx < min_xf) min_xf = v2->sx;
    float max_xf = v0->sx; if (v1->sx > max_xf) max_xf = v1->sx; if (v2->sx > max_xf) max_xf = v2->sx;
    float min_yf = v0->sy; if (v1->sy < min_yf) min_yf = v1->sy; if (v2->sy < min_yf) min_yf = v2->sy;
    float max_yf = v0->sy; if (v1->sy > max_yf) max_yf = v1->sy; if (v2->sy > max_yf) max_yf = v2->sy;

    int32_t vp_x1 = (int32_t)dev->vp.dwX;
    int32_t vp_y1 = (int32_t)dev->vp.dwY;
    int32_t vp_x2 = (int32_t)(dev->vp.dwX + dev->vp.dwWidth);
    int32_t vp_y2 = (int32_t)(dev->vp.dwY + dev->vp.dwHeight);
    if (vp_x1 < 0) vp_x1 = 0;
    if (vp_y1 < 0) vp_y1 = 0;
    if (vp_x2 > (int32_t)dev->rt.width)  vp_x2 = (int32_t)dev->rt.width;
    if (vp_y2 > (int32_t)dev->rt.height) vp_y2 = (int32_t)dev->rt.height;

    int32_t x0 = hx_d3d_clampi((int32_t)min_xf,     vp_x1, vp_x2 - 1);
    int32_t x1 = hx_d3d_clampi((int32_t)max_xf + 1, vp_x1, vp_x2 - 1);
    int32_t y0 = hx_d3d_clampi((int32_t)min_yf,     vp_y1, vp_y2 - 1);
    int32_t y1 = hx_d3d_clampi((int32_t)max_yf + 1, vp_y1, vp_y2 - 1);
    if (x0 > x1 || y0 > y1) return;

    /* Edge functions (caller guarantees positive signed area) */
    float dx12 = v2->sx - v1->sx, dy12 = v2->sy - v1->sy;
    float dx20 = v0->sx - v2->sx, dy20 = v0->sy - v2->sy;
    float dx01 = v1->sx - v0->sx, dy01 = v1->sy - v0->sy;
    float area = dx01 * (v2->sy - v0->sy) - dy01 * (v2->sx - v0->sx);
    if (area <= 1e-4f) return;
    float inv_area = 1.0f / area;

    /* Top-left fill rule bias */
    uint32_t tl0 = (dy12 < 0.0f || (dy12 == 0.0f && dx12 > 0.0f)) ? 1u : 0u;
    uint32_t tl1 = (dy20 < 0.0f || (dy20 == 0.0f && dx20 > 0.0f)) ? 1u : 0u;
    uint32_t tl2 = (dy01 < 0.0f || (dy01 == 0.0f && dx01 > 0.0f)) ? 1u : 0u;

    uint32_t is_flat = (dev->rs[HX_D3DRS_SHADEMODE] == HX_D3DSHADE_FLAT) ? 1u : 0u;
    uint32_t has_tex = (dev->tex_view[0].locked && dev->tex_view[0].bits) ||
                       (dev->tex_view[1].locked && dev->tex_view[1].bits);

    float w0 = v0->rhw, w1 = v1->rhw, w2 = v2->rhw;
    float u0w0 = v0->u0 * w0, v0w0 = v0->v0 * w0;
    float u0w1 = v1->u0 * w1, v0w1 = v1->v0 * w1;
    float u0w2 = v2->u0 * w2, v0w2 = v2->v0 * w2;
    float u1w0 = v0->u1 * w0, v1w0 = v0->v1 * w0;
    float u1w1 = v1->u1 * w1, v1w1 = v1->v1 * w1;
    float u1w2 = v2->u1 * w2, v1w2 = v2->v1 * w2;

    float diw_dx = 0.0f, diw_dy = 0.0f;
    float du0w_dx = 0.0f, du0w_dy = 0.0f, dv0w_dx = 0.0f, dv0w_dy = 0.0f;
    float du1w_dx = 0.0f, du1w_dy = 0.0f, dv1w_dx = 0.0f, dv1w_dy = 0.0f;
    uint32_t need_lod0 = 0u, need_lod1 = 0u;
    float tw0 = 1.0f, th0 = 1.0f, tw1 = 1.0f, th1 = 1.0f;

    if (has_tex) {
        float db0_dx = -dy12 * inv_area;
        float db1_dx = -dy20 * inv_area;
        float db2_dx = -dy01 * inv_area;
        float db0_dy =  dx12 * inv_area;
        float db1_dy =  dx20 * inv_area;
        float db2_dy =  dx01 * inv_area;
        diw_dx = db0_dx * w0 + db1_dx * w1 + db2_dx * w2;
        diw_dy = db0_dy * w0 + db1_dy * w1 + db2_dy * w2;

        if (dev->tex_view[0].locked && dev->tex_view[0].bits &&
            ((dev->tex_view[0].mip_count > 1u && dev->tss[0][HX_D3DTSS_MIPFILTER] != HX_D3DTFP_NONE) ||
             dev->tss[0][HX_D3DTSS_MINFILTER] != dev->tss[0][HX_D3DTSS_MAGFILTER])) {
            need_lod0 = 1u;
            tw0 = (float)dev->tex_view[0].width;
            th0 = (float)dev->tex_view[0].height;
            du0w_dx = db0_dx * u0w0 + db1_dx * u0w1 + db2_dx * u0w2;
            du0w_dy = db0_dy * u0w0 + db1_dy * u0w1 + db2_dy * u0w2;
            dv0w_dx = db0_dx * v0w0 + db1_dx * v0w1 + db2_dx * v0w2;
            dv0w_dy = db0_dy * v0w0 + db1_dy * v0w1 + db2_dy * v0w2;
        }
        if (dev->tex_view[1].locked && dev->tex_view[1].bits &&
            ((dev->tex_view[1].mip_count > 1u && dev->tss[1][HX_D3DTSS_MIPFILTER] != HX_D3DTFP_NONE) ||
             dev->tss[1][HX_D3DTSS_MINFILTER] != dev->tss[1][HX_D3DTSS_MAGFILTER])) {
            need_lod1 = 1u;
            tw1 = (float)dev->tex_view[1].width;
            th1 = (float)dev->tex_view[1].height;
            du1w_dx = db0_dx * u1w0 + db1_dx * u1w1 + db2_dx * u1w2;
            du1w_dy = db0_dy * u1w0 + db1_dy * u1w1 + db2_dy * u1w2;
            dv1w_dx = db0_dx * v1w0 + db1_dx * v1w1 + db2_dx * v1w2;
            dv1w_dy = db0_dy * v1w0 + db1_dy * v1w1 + db2_dy * v1w2;
        }
    }

    float sx0 = (float)x0 + 0.5f;
    float sy0 = (float)y0 + 0.5f;

    float row_e0 = dx12 * (sy0 - v1->sy) - dy12 * (sx0 - v1->sx);
    float row_e1 = dx20 * (sy0 - v2->sy) - dy20 * (sx0 - v2->sx);
    float row_e2 = dx01 * (sy0 - v0->sy) - dy01 * (sx0 - v0->sx);

    for (int32_t y = y0; y <= y1; y++) {
        float e0 = row_e0;
        float e1 = row_e1;
        float e2 = row_e2;

        for (int32_t x = x0; x <= x1; x++) {
            uint32_t in0 = tl0 ? (e0 >= 0.0f) : (e0 > 0.0f);
            uint32_t in1 = tl1 ? (e1 >= 0.0f) : (e1 > 0.0f);
            uint32_t in2 = tl2 ? (e2 >= 0.0f) : (e2 > 0.0f);

            if (in0 && in1 && in2) {
                float b0 = e0 * inv_area;
                float b1 = e1 * inv_area;
                float b2 = e2 * inv_area;

                float z = b0 * v0->sz + b1 * v1->sz + b2 * v2->sz;
                float fog_f = b0 * v0->fog + b1 * v1->fog + b2 * v2->fog;

                float dr, dg, db, da, sr, sg, sb;
                if (is_flat) {
                    dr = v0->r; dg = v0->g; db = v0->b; da = v0->a;
                    sr = v0->sr; sg = v0->sg; sb = v0->sb;
                } else {
                    dr = b0 * v0->r  + b1 * v1->r  + b2 * v2->r;
                    dg = b0 * v0->g  + b1 * v1->g  + b2 * v2->g;
                    db = b0 * v0->b  + b1 * v1->b  + b2 * v2->b;
                    da = b0 * v0->a  + b1 * v1->a  + b2 * v2->a;
                    sr = b0 * v0->sr + b1 * v1->sr + b2 * v2->sr;
                    sg = b0 * v0->sg + b1 * v1->sg + b2 * v2->sg;
                    sb = b0 * v0->sb + b1 * v1->sb + b2 * v2->sb;
                }

                float tu0 = 0.0f, tv0 = 0.0f, tu1 = 0.0f, tv1 = 0.0f;
                float lod0 = 0.0f, lod1 = 0.0f;
                if (has_tex) {
                    float iw = b0 * w0 + b1 * w1 + b2 * w2;
                    float pw = (hx_d3d_fabsf(iw) > 1e-7f) ? (1.0f / iw) : 1.0f;
                    tu0 = (b0 * u0w0 + b1 * u0w1 + b2 * u0w2) * pw;
                    tv0 = (b0 * v0w0 + b1 * v0w1 + b2 * v0w2) * pw;
                    tu1 = (b0 * u1w0 + b1 * u1w1 + b2 * u1w2) * pw;
                    tv1 = (b0 * v1w0 + b1 * v1w1 + b2 * v1w2) * pw;
                    if (need_lod0) {
                        float dudx = (du0w_dx - tu0 * diw_dx) * pw * tw0;
                        float dvdx = (dv0w_dx - tv0 * diw_dx) * pw * th0;
                        float dudy = (du0w_dy - tu0 * diw_dy) * pw * tw0;
                        float dvdy = (dv0w_dy - tv0 * diw_dy) * pw * th0;
                        float rx2 = dudx * dudx + dvdx * dvdx;
                        float ry2 = dudy * dudy + dvdy * dvdy;
                        lod0 = 0.5f * sw_fast_log2f((rx2 > ry2) ? rx2 : ry2);
                    }
                    if (need_lod1) {
                        float dudx = (du1w_dx - tu1 * diw_dx) * pw * tw1;
                        float dvdx = (dv1w_dx - tv1 * diw_dx) * pw * th1;
                        float dudy = (du1w_dy - tu1 * diw_dy) * pw * tw1;
                        float dvdy = (dv1w_dy - tv1 * diw_dy) * pw * th1;
                        float rx2 = dudx * dudx + dvdx * dvdx;
                        float ry2 = dudy * dudy + dvdy * dvdy;
                        lod1 = 0.5f * sw_fast_log2f((rx2 > ry2) ? rx2 : ry2);
                    }
                }

                shade_and_write(dev, x, y, z, fog_f, dr, dg, db, da, sr, sg, sb,
                                tu0, tv0, lod0, tu1, tv1, lod1);
            }

            e0 -= dy12;
            e1 -= dy20;
            e2 -= dy01;
        }

        row_e0 += dx12;
        row_e1 += dx20;
        row_e2 += dx01;
    }
}

static void HX_STDCALL sw_destroy(HX_D3D7_DEVICE *dev) {
    (void)dev;
}

const HX_D3D7_BACKEND_OPS g_hx_d3d7_sw_backend = {
    HX_D3D7_BACKEND_SW_RGB,
    HX_NULL,
    sw_begin_scene,
    sw_end_scene,
    sw_clear,
    sw_draw_tri,
    sw_draw_line,
    sw_draw_point,
    HX_NULL,
    HX_NULL,
    sw_destroy
};
