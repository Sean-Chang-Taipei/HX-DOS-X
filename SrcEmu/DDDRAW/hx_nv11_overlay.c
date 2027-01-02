/*
 * HX-DOS-X Milestone 3 Phase 3D: NVIDIA GeForce2 MX (NV11) PVIDEO Hardware
 * YUV Overlay & BT.601 Color-Space Conversion Engine
 *
 * Register offsets and programming sequence verified against MIT-licensed
 * xf86-video-nv (src/nv_video.c:183-216, 480-555).
 *
 * Supports FourCC:
 *   - YUY2 (packed 4:2:2 Y0 U0 Y1 V0)
 *   - UYVY (packed 4:2:2 U0 Y0 V0 Y1)
 *   - YV12 (planar 4:2:0 Y + V + U)
 *   - I420 (planar 4:2:0 Y + U + V)
 *
 * Strictly freestanding, zero CRT/libgcc, zero SSE2 instructions.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/ddraw_blt.h"
#include "hxdosx/nv11_2d.h"
#include "hxdosx/nv11_overlay.h"

/* NV11 PVIDEO register DWORD offsets relative to BAR0 (PMC base) */
#define PVIDEO_BUFFER      (0x8700u / 4u)
#define PVIDEO_STOP        (0x8704u / 4u)
#define PVIDEO_BASE_0      (0x8900u / 4u)
#define PVIDEO_LUMINANCE_0 (0x8910u / 4u)
#define PVIDEO_LUMINANCE_1 (0x8914u / 4u)
#define PVIDEO_CHROMIN_0   (0x8918u / 4u)
#define PVIDEO_CHROMIN_1   (0x891Cu / 4u)
#define PVIDEO_SIZE_IN_0   (0x8928u / 4u)
#define PVIDEO_POINT_IN_0  (0x8930u / 4u)
#define PVIDEO_DS_DX_0     (0x8938u / 4u)
#define PVIDEO_DT_DY_0     (0x8940u / 4u)
#define PVIDEO_POINT_OUT_0 (0x8948u / 4u)
#define PVIDEO_SIZE_OUT_0  (0x8950u / 4u)
#define PVIDEO_FORMAT_0    (0x8958u / 4u)
#define PVIDEO_COLOR_KEY   (0x8B00u / 4u)

static const uint32_t g_fourcc_list[4] = {
    HX_FOURCC_YUY2,
    HX_FOURCC_UYVY,
    HX_FOURCC_YV12,
    HX_FOURCC_I420
};

static HX_NV11_OVL_STATS g_ovl_stats;
static uint32_t          g_ovl_reset_done = 0u;
static uint32_t          g_ovl_buf = 0u;

/* Double-buffered YUY2 VRAM staging pair for sysmem or planar YV12/I420 overlays */
static uint8_t          *g_stage_buf[2]   = { HX_NULL, HX_NULL };
static uint32_t          g_stage_bytes[2] = { 0u, 0u };
static uint32_t          g_stage_pitch    = 0u;

/* --------------------------------------------------------------------------
 * FourCC Discovery
 * -------------------------------------------------------------------------- */

HX_STDCALL HX_NO_SSE uint32_t hx_ddraw_is_supported_fourcc(uint32_t fourcc) {
    uint32_t i;
    for (i = 0u; i < 4u; i++) {
        if (g_fourcc_list[i] == fourcc) {
            return 1u;
        }
    }
    return 0u;
}

HX_STDCALL HX_NO_SSE uint32_t hx_ddraw_get_fourcc_codes(uint32_t *lpNumCodes, uint32_t *lpCodes) {
    uint32_t i, cap;
    if (!lpNumCodes) {
        return HX_DDERR_INVALIDPARAMS;
    }
    if (!lpCodes) {
        *lpNumCodes = 4u;
        return HX_DD_OK;
    }
    cap = *lpNumCodes;
    if (cap > 4u) {
        cap = 4u;
    }
    for (i = 0u; i < cap; i++) {
        lpCodes[i] = g_fourcc_list[i];
    }
    *lpNumCodes = 4u;
    return HX_DD_OK;
}

/* --------------------------------------------------------------------------
 * Katmai MMX/SSE1 & 386 Planar 4:2:0 (YV12 / I420) -> Packed YUY2 Packer
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void pack_420_row_x86(uint8_t *dst,
                                       const uint8_t *py,
                                       const uint8_t *pu,
                                       const uint8_t *pv,
                                       uint32_t width) {
    uint32_t pairs = width >> 1;
    uint32_t i;
    for (i = 0u; i < pairs; i++) {
        dst[i * 4u + 0u] = py[i * 2u + 0u];
        dst[i * 4u + 1u] = pu[i];
        dst[i * 4u + 2u] = py[i * 2u + 1u];
        dst[i * 4u + 3u] = pv[i];
    }
}

/*
 * Pure Pentium III Katmai MMX + SSE1 prefetchnta/movntq hot loop (ZERO SSE2).
 * Processes 16 pixels (32 bytes = 1 full Katmai WC cache line) per iteration
 * using mm0..mm7, plus an 8-pixel and scalar tail.
 * Caller MUST invoke pack_420_finish_mmx() once after all rows finish.
 */
static HX_TARGET_SSE1 void pack_420_finish_mmx(uint32_t use_nt) {
    if (use_nt) {
        __asm__ volatile("sfence\n\temms" ::: "memory");
    } else {
        __asm__ volatile("emms" ::: "memory");
    }
}

static HX_TARGET_SSE1 void pack_420_row_mmx(uint8_t *dst,
                                            const uint8_t *py,
                                            const uint8_t *pu,
                                            const uint8_t *pv,
                                            uint32_t width,
                                            uint32_t use_nt) {
    uint32_t done = 0u;
    uint32_t blocks16 = width >> 4;
    uint32_t rem8 = (width >> 3) & 1u;
    uint32_t tail_px = width & 7u;

    if (blocks16 > 0u) {
        uint8_t *d = dst;
        const uint8_t *y = py;
        const uint8_t *u = pu;
        const uint8_t *v = pv;
        uint32_t n = blocks16;

        if (use_nt) {
            __asm__ volatile(
                "1:\n\t"
                "prefetchnta 64(%1)\n\t"
                "movq (%1), %%mm0\n\t"       /* Y0..Y7 */
                "movq 8(%1), %%mm4\n\t"      /* Y8..Y15 */
                "movd (%2), %%mm1\n\t"       /* U0..U3 */
                "movd (%3), %%mm2\n\t"       /* V0..V3 */
                "movd 4(%2), %%mm5\n\t"      /* U4..U7 */
                "movd 4(%3), %%mm6\n\t"      /* V4..V7 */
                "punpcklbw %%mm2, %%mm1\n\t" /* U0 V0 .. U3 V3 */
                "punpcklbw %%mm6, %%mm5\n\t" /* U4 V4 .. U7 V7 */
                "movq %%mm0, %%mm3\n\t"
                "movq %%mm4, %%mm7\n\t"
                "punpcklbw %%mm1, %%mm3\n\t" /* Y0..Y3 interleaved */
                "punpckhbw %%mm1, %%mm0\n\t" /* Y4..Y7 interleaved */
                "punpcklbw %%mm5, %%mm7\n\t" /* Y8..Y11 interleaved */
                "punpckhbw %%mm5, %%mm4\n\t" /* Y12..Y15 interleaved */
                "movntq %%mm3, (%0)\n\t"
                "movntq %%mm0, 8(%0)\n\t"
                "movntq %%mm7, 16(%0)\n\t"
                "movntq %%mm4, 24(%0)\n\t"
                "addl $32, %0\n\t"
                "addl $16, %1\n\t"
                "addl $8, %2\n\t"
                "addl $8, %3\n\t"
                "decl %4\n\t"
                "jnz 1b\n\t"
                : "+r"(d), "+r"(y), "+r"(u), "+r"(v), "+r"(n)
                :
                : "mm0", "mm1", "mm2", "mm3", "mm4", "mm5", "mm6", "mm7", "cc", "memory"
            );
        } else {
            __asm__ volatile(
                "1:\n\t"
                "movq (%1), %%mm0\n\t"
                "movq 8(%1), %%mm4\n\t"
                "movd (%2), %%mm1\n\t"
                "movd (%3), %%mm2\n\t"
                "movd 4(%2), %%mm5\n\t"
                "movd 4(%3), %%mm6\n\t"
                "punpcklbw %%mm2, %%mm1\n\t"
                "punpcklbw %%mm6, %%mm5\n\t"
                "movq %%mm0, %%mm3\n\t"
                "movq %%mm4, %%mm7\n\t"
                "punpcklbw %%mm1, %%mm3\n\t"
                "punpckhbw %%mm1, %%mm0\n\t"
                "punpcklbw %%mm5, %%mm7\n\t"
                "punpckhbw %%mm5, %%mm4\n\t"
                "movq %%mm3, (%0)\n\t"
                "movq %%mm0, 8(%0)\n\t"
                "movq %%mm7, 16(%0)\n\t"
                "movq %%mm4, 24(%0)\n\t"
                "addl $32, %0\n\t"
                "addl $16, %1\n\t"
                "addl $8, %2\n\t"
                "addl $8, %3\n\t"
                "decl %4\n\t"
                "jnz 1b\n\t"
                : "+r"(d), "+r"(y), "+r"(u), "+r"(v), "+r"(n)
                :
                : "mm0", "mm1", "mm2", "mm3", "mm4", "mm5", "mm6", "mm7", "cc", "memory"
            );
        }
        done = blocks16 << 4;
    }

    if (rem8) {
        uint8_t *d = dst + done * 2u;
        const uint8_t *y = py + done;
        const uint8_t *u = pu + (done >> 1);
        const uint8_t *v = pv + (done >> 1);
        if (use_nt) {
            __asm__ volatile(
                "movq (%1), %%mm0\n\t"
                "movd (%2), %%mm1\n\t"
                "movd (%3), %%mm2\n\t"
                "punpcklbw %%mm2, %%mm1\n\t"
                "movq %%mm0, %%mm3\n\t"
                "punpcklbw %%mm1, %%mm3\n\t"
                "punpckhbw %%mm1, %%mm0\n\t"
                "movntq %%mm3, (%0)\n\t"
                "movntq %%mm0, 8(%0)\n\t"
                :
                : "r"(d), "r"(y), "r"(u), "r"(v)
                : "mm0", "mm1", "mm2", "mm3", "memory"
            );
        } else {
            __asm__ volatile(
                "movq (%1), %%mm0\n\t"
                "movd (%2), %%mm1\n\t"
                "movd (%3), %%mm2\n\t"
                "punpcklbw %%mm2, %%mm1\n\t"
                "movq %%mm0, %%mm3\n\t"
                "punpcklbw %%mm1, %%mm3\n\t"
                "punpckhbw %%mm1, %%mm0\n\t"
                "movq %%mm3, (%0)\n\t"
                "movq %%mm0, 8(%0)\n\t"
                :
                : "r"(d), "r"(y), "r"(u), "r"(v)
                : "mm0", "mm1", "mm2", "mm3", "memory"
            );
        }
        done += 8u;
    }

    if (tail_px >= 2u) {
        pack_420_row_x86(dst + done * 2u, py + done, pu + (done >> 1), pv + (done >> 1), tail_px);
    }
}

HX_STDCALL HX_NO_SSE void hx_yuv_pack_420_to_yuy2(uint8_t *dst_yuy2,
                                                  uint32_t dst_pitch,
                                                  const uint8_t *src_y,
                                                  const uint8_t *src_u,
                                                  const uint8_t *src_v,
                                                  uint32_t y_pitch,
                                                  uint32_t uv_pitch,
                                                  uint32_t width,
                                                  uint32_t height,
                                                  uint32_t force_386) {
    uint32_t use_mmx = (!force_386 && hx_ddraw_sse1_enabled()) ? 1u : 0u;
    uint32_t r;

    if (!dst_yuy2 || !src_y || !src_u || !src_v || width < 2u || height == 0u) {
        return;
    }

    g_ovl_stats.sse1_pack_active = use_mmx;

    for (r = 0u; r < height; r++) {
        const uint8_t *py = src_y + r * y_pitch;
        const uint8_t *pu = src_u + (r >> 1) * uv_pitch;
        const uint8_t *pv = src_v + (r >> 1) * uv_pitch;
        uint8_t *pd = dst_yuy2 + r * dst_pitch;

        if (use_mmx) {
            pack_420_row_mmx(pd, py, pu, pv, width, 1u);
        } else {
            pack_420_row_x86(pd, py, pu, pv, width);
        }
    }
    if (use_mmx) {
        pack_420_finish_mmx(1u);
    }
}

static HX_NO_SSE void yuv_get_420_planes(const HX_DD_SURFACE_INFO *src,
                                         const uint8_t **out_y,
                                         const uint8_t **out_u,
                                         const uint8_t **out_v,
                                         uint32_t *out_uv_pitch) {
    const uint8_t *base = (const uint8_t *)src->lpSurface;
    uint32_t y_size = src->lPitch * src->dwHeight;
    uint32_t uv_pitch = src->lPitch >> 1;
    uint32_t uv_size = uv_pitch * (src->dwHeight >> 1);

    *out_y = base;
    *out_uv_pitch = uv_pitch;
    if (src->dwFourCC == HX_FOURCC_YV12) {
        /* YV12 layout: Y, V, U */
        *out_v = base + y_size;
        *out_u = base + y_size + uv_size;
    } else {
        /* I420 layout: Y, U, V */
        *out_u = base + y_size;
        *out_v = base + y_size + uv_size;
    }
}

static HX_NO_SSE void copy_packed_yuv(uint8_t *dst, uint32_t dst_pitch,
                                      const uint8_t *src, uint32_t src_pitch,
                                      uint32_t width, uint32_t height) {
    uint32_t row_bytes = width * 2u;
    uint32_t r;
    for (r = 0u; r < height; r++) {
        const uint32_t *s32 = (const uint32_t *)(src + r * src_pitch);
        uint32_t *d32 = (uint32_t *)(dst + r * dst_pitch);
        uint32_t dw = row_bytes >> 2;
        uint32_t rem = row_bytes & 3u;
        uint32_t i;
        for (i = 0u; i < dw; i++) {
            d32[i] = s32[i];
        }
        if (rem != 0u) {
            const uint8_t *sb = (const uint8_t *)(s32 + dw);
            uint8_t *db = (uint8_t *)(d32 + dw);
            for (i = 0u; i < rem; i++) {
                db[i] = sb[i];
            }
        }
    }
}

/* --------------------------------------------------------------------------
 * Integer BT.601 Studio-Swing YUV -> RGB565 / XRGB8888 Software Converter
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t clamp_u8(int32_t v) {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint32_t)v;
}

static HX_NO_SSE uint32_t yuv_to_rgb_px(uint8_t yv, uint8_t uv, uint8_t vv, uint32_t bpp) {
    int32_t c = (int32_t)yv - 16;
    int32_t d = (int32_t)uv - 128;
    int32_t e = (int32_t)vv - 128;
    uint32_t r = clamp_u8((298 * c + 409 * e + 128) >> 8);
    uint32_t g = clamp_u8((298 * c - 100 * d - 208 * e + 128) >> 8);
    uint32_t b = clamp_u8((298 * c + 516 * d + 128) >> 8);

    if (bpp == 16u) {
        return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    }
    return (r << 16) | (g << 8) | b;
}

static HX_NO_SSE void sample_yuv_pixel(const HX_DD_SURFACE_INFO *src,
                                       const uint8_t *py_base,
                                       const uint8_t *pu_base,
                                       const uint8_t *pv_base,
                                       uint32_t uv_pitch,
                                       int32_t sx,
                                       int32_t sy,
                                       uint8_t *out_y,
                                       uint8_t *out_u,
                                       uint8_t *out_v) {
    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx >= (int32_t)src->dwWidth) sx = (int32_t)src->dwWidth - 1;
    if (sy >= (int32_t)src->dwHeight) sy = (int32_t)src->dwHeight - 1;

    if (src->dwFourCC == HX_FOURCC_YUY2) {
        const uint8_t *row = (const uint8_t *)src->lpSurface + (uint32_t)sy * src->lPitch;
        uint32_t pair = ((uint32_t)sx >> 1) << 2;
        *out_y = row[pair + (((uint32_t)sx & 1u) ? 2u : 0u)];
        *out_u = row[pair + 1u];
        *out_v = row[pair + 3u];
    } else if (src->dwFourCC == HX_FOURCC_UYVY) {
        const uint8_t *row = (const uint8_t *)src->lpSurface + (uint32_t)sy * src->lPitch;
        uint32_t pair = ((uint32_t)sx >> 1) << 2;
        *out_u = row[pair + 0u];
        *out_y = row[pair + (((uint32_t)sx & 1u) ? 3u : 1u)];
        *out_v = row[pair + 2u];
    } else {
        uint32_t cx = (uint32_t)sx >> 1;
        uint32_t cy = (uint32_t)sy >> 1;
        *out_y = py_base[(uint32_t)sy * src->lPitch + (uint32_t)sx];
        *out_u = pu_base[cy * uv_pitch + cx];
        *out_v = pv_base[cy * uv_pitch + cx];
    }
}

static HX_NO_SSE uint32_t yuv_blt_sw(const HX_DD_SURFACE_INFO *dst,
                                     const HX_DD_SURFACE_INFO *src,
                                     const HX_DD_RECT *drect,
                                     const HX_DD_RECT *srect,
                                     uint32_t use_dck,
                                     uint32_t dck_lo,
                                     uint32_t dck_hi,
                                     const HX_DD_RECT *clip_rects,
                                     uint32_t clip_count) {
    int32_t src_w = srect->right - srect->left;
    int32_t src_h = srect->bottom - srect->top;
    int32_t dst_w = drect->right - drect->left;
    int32_t dst_h = drect->bottom - drect->top;
    uint32_t step_x, step_y, ci;
    const uint8_t *py = HX_NULL, *pu = HX_NULL, *pv = HX_NULL;
    uint32_t uv_pitch = 0u;
    uint32_t nclips = (clip_count > 0u && clip_rects != HX_NULL) ? clip_count : 1u;

    if (dst->dwBpp != 16u && dst->dwBpp != 32u) {
        return HX_DDERR_UNSUPPORTED;
    }
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        return HX_DD_OK;
    }

    if (src->dwFourCC == HX_FOURCC_YV12 || src->dwFourCC == HX_FOURCC_I420) {
        yuv_get_420_planes(src, &py, &pu, &pv, &uv_pitch);
    }

    step_x = hx_udiv64_32(((uint64_t)(uint32_t)src_w << 16), (uint32_t)dst_w);
    step_y = hx_udiv64_32(((uint64_t)(uint32_t)src_h << 16), (uint32_t)dst_h);

    for (ci = 0u; ci < nclips; ci++) {
        HX_DD_RECT clip;
        int32_t cx0, cy0, cx1, cy1, y, x;
        if (clip_count > 0u && clip_rects != HX_NULL) {
            clip = clip_rects[ci];
            if (clip.left < 0) clip.left = 0;
            if (clip.top < 0) clip.top = 0;
            if (clip.right > (int32_t)dst->dwWidth) clip.right = (int32_t)dst->dwWidth;
            if (clip.bottom > (int32_t)dst->dwHeight) clip.bottom = (int32_t)dst->dwHeight;
        } else {
            clip.left = 0;
            clip.top = 0;
            clip.right = (int32_t)dst->dwWidth;
            clip.bottom = (int32_t)dst->dwHeight;
        }

        cx0 = (drect->left > clip.left) ? drect->left : clip.left;
        cy0 = (drect->top > clip.top) ? drect->top : clip.top;
        cx1 = (drect->right < clip.right) ? drect->right : clip.right;
        cy1 = (drect->bottom < clip.bottom) ? drect->bottom : clip.bottom;
        if (cx1 <= cx0 || cy1 <= cy0) {
            continue;
        }

        for (y = cy0; y < cy1; y++) {
            uint32_t v_acc = (uint32_t)(y - drect->top) * step_y;
            int32_t sy = srect->top + (int32_t)(v_acc >> 16);
            uint32_t u_acc = (uint32_t)(cx0 - drect->left) * step_x;
            uint8_t *drow = (uint8_t *)dst->lpSurface + (uint32_t)y * dst->lPitch;

            for (x = cx0; x < cx1; x++) {
                int32_t sx = srect->left + (int32_t)(u_acc >> 16);
                uint8_t yv = 16u, uv = 128u, vv = 128u;
                u_acc += step_x;

                if (use_dck) {
                    uint32_t dpx = (dst->dwBpp == 16u)
                        ? (uint32_t)((const uint16_t *)drow)[x]
                        : ((const uint32_t *)drow)[x];
                    if (dpx < dck_lo || dpx > dck_hi) {
                        continue;
                    }
                }

                sample_yuv_pixel(src, py, pu, pv, uv_pitch, sx, sy, &yv, &uv, &vv);
                if (dst->dwBpp == 16u) {
                    ((uint16_t *)drow)[x] = (uint16_t)yuv_to_rgb_px(yv, uv, vv, 16u);
                } else {
                    ((uint32_t *)drow)[x] = yuv_to_rgb_px(yv, uv, vv, 32u);
                }
            }
        }
    }

    return HX_DD_OK;
}

/* --------------------------------------------------------------------------
 * Double-Buffered NV11 VRAM Staging Allocator
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void free_stage_buffers(void) {
    uint32_t i;
    for (i = 0u; i < 2u; i++) {
        if (g_stage_buf[i] != HX_NULL) {
            hx_nv11_vram_free(g_stage_buf[i]);
            g_stage_buf[i] = HX_NULL;
            g_stage_bytes[i] = 0u;
        }
    }
    g_stage_pitch = 0u;
}

static HX_NO_SSE uint32_t ensure_stage_buffers(uint32_t width, uint32_t height, uint32_t *out_pitch) {
    uint32_t pitch = (width * 2u + 63u) & ~63u;
    uint32_t need = pitch * height;
    uint32_t i;

    if (pitch == 0u || height == 0u) {
        return 0u;
    }
    if (g_stage_buf[0] != HX_NULL && g_stage_buf[1] != HX_NULL &&
        g_stage_bytes[0] >= need && g_stage_bytes[1] >= need) {
        *out_pitch = g_stage_pitch;
        return 1u;
    }

    free_stage_buffers();
    for (i = 0u; i < 2u; i++) {
        g_stage_buf[i] = (uint8_t *)hx_nv11_vram_alloc(need);
        if (!g_stage_buf[i]) {
            free_stage_buffers();
            return 0u;
        }
        g_stage_bytes[i] = need;
    }
    g_stage_pitch = pitch;
    *out_pitch = pitch;
    return 1u;
}

/* --------------------------------------------------------------------------
 * Public FourCC YUV -> RGB Blit Entrypoint
 * -------------------------------------------------------------------------- */

HX_STDCALL HX_NO_SSE void hx_nv11_note_ovl_yuv_blit(void) {
    g_ovl_stats.ovl_yuv_blits++;
}

HX_STDCALL HX_NO_SSE uint32_t hx_ddraw_yuv_blt(const HX_DD_BLT_PARAMS *p) {
    const HX_DD_SURFACE_INFO *dst;
    const HX_DD_SURFACE_INFO *src;
    HX_DD_RECT drect, srect;
    uint32_t use_dck = 0u, dck_lo = 0u, dck_hi = 0u;

    if (!p || !p->dst || !p->src || !p->dst->lpSurface || !p->src->lpSurface) {
        return HX_DDERR_INVALIDPARAMS;
    }
    dst = p->dst;
    src = p->src;
    if (!hx_ddraw_is_supported_fourcc(src->dwFourCC)) {
        return HX_DDERR_UNSUPPORTED;
    }

    if (p->dstRect != HX_NULL) {
        drect = *p->dstRect;
    } else {
        drect.left = 0;
        drect.top = 0;
        drect.right = (int32_t)dst->dwWidth;
        drect.bottom = (int32_t)dst->dwHeight;
    }
    if (p->srcRect != HX_NULL) {
        srect = *p->srcRect;
    } else {
        srect.left = 0;
        srect.top = 0;
        srect.right = (int32_t)src->dwWidth;
        srect.bottom = (int32_t)src->dwHeight;
    }

    if ((p->dwFlags & HX_DDBLT_KEYDESTOVERRIDE) != 0u) {
        use_dck = 1u;
        dck_lo = p->dwOvrDstCkLow;
        dck_hi = p->dwOvrDstCkHigh;
    } else if ((p->dwFlags & HX_DDBLT_KEYDEST) != 0u) {
        use_dck = 1u;
        dck_lo = dst->dwDstCkLow;
        dck_hi = dst->dwDstCkHigh;
    }

    /* On NV11 HW, pack planar YV12/I420 into YUY2 VRAM staging & dispatch ScaledImage (0x77) */
    if (hx_nv11_is_active() && !use_dck &&
        (src->dwFourCC == HX_FOURCC_YV12 || src->dwFourCC == HX_FOURCC_I420) &&
        (dst->dwBpp == 16u || dst->dwBpp == 32u)) {
        uint32_t st_pitch = 0u;
        if (ensure_stage_buffers(src->dwWidth, src->dwHeight, &st_pitch)) {
            const uint8_t *py, *pu, *pv;
            uint32_t uv_pitch = 0u;
            HX_DD_SURFACE_INFO staged;
            HX_DD_BLT_PARAMS bp;

            yuv_get_420_planes(src, &py, &pu, &pv, &uv_pitch);
            hx_yuv_pack_420_to_yuy2(g_stage_buf[0], st_pitch, py, pu, pv,
                                    src->lPitch, uv_pitch, src->dwWidth, src->dwHeight, 0u);

            staged = *src;
            staged.lpSurface = g_stage_buf[0];
            staged.lPitch    = st_pitch;
            staged.dwBpp     = 16u;
            staged.dwCaps    = HX_DDSCAPS_VIDEOMEMORY;
            staged.dwFourCC  = HX_FOURCC_YUY2;

            bp = *p;
            bp.src = &staged;
            if (hx_nv11_try_blt(&bp)) {
                return HX_DD_OK;
            }
        }
    }

    {
        uint32_t rc = yuv_blt_sw(dst, src, &drect, &srect,
                                 use_dck, dck_lo, dck_hi,
                                 p->clipRects, p->clipCount);
        if (rc == HX_DD_OK) {
            g_ovl_stats.ovl_yuv_blits++;
        }
        return rc;
    }
}

/* --------------------------------------------------------------------------
 * NV11 PVIDEO Hardware Overlay Programming & Lifecycle
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void nv11_pvideo_reset(volatile uint32_t *pmc, uint32_t ck) {
    /* Neutral BT.601 defaults matching nv_video.c:183-216 (brightness=0, contrast=4096, sat=4096) */
    pmc[PVIDEO_LUMINANCE_0] = 0x00001000u;
    pmc[PVIDEO_LUMINANCE_1] = 0x00001000u;
    pmc[PVIDEO_CHROMIN_0]   = 0x00001000u;
    pmc[PVIDEO_CHROMIN_1]   = 0x00001000u;
    pmc[PVIDEO_COLOR_KEY]   = ck;
    g_ovl_stats.pvideo_ck_reg = ck;
    g_ovl_reset_done = 1u;
}

HX_STDCALL HX_NO_SSE void hx_nv11_overlay_hide(void) {
    volatile uint32_t *pmc = hx_nv11_get_pmc();
    if (pmc && hx_nv11_is_active()) {
        pmc[PVIDEO_STOP] = 1u;
        HX_COMPILER_BARRIER();
        g_ovl_stats.pvideo_stop_reg = 1u;
    } else {
        g_ovl_stats.pvideo_stop_reg = 1u;
    }
    g_ovl_stats.ovl_visible = 0u;
}

HX_STDCALL HX_NO_SSE void hx_nv11_overlay_on_mode_restore(void) {
    hx_nv11_overlay_hide();
    free_stage_buffers();
    g_ovl_reset_done = 0u;
}

static HX_NO_SSE void normalize_rects(const HX_DD_OVERLAY_PARAMS *p,
                                      HX_DD_RECT *out_src,
                                      HX_DD_RECT *out_dst) {
    if (p->srcRect != HX_NULL) {
        *out_src = *p->srcRect;
    } else {
        out_src->left = 0;
        out_src->top = 0;
        out_src->right = (int32_t)p->src->dwWidth;
        out_src->bottom = (int32_t)p->src->dwHeight;
    }
    if (out_dst != HX_NULL) {
        if (p->dstRect != HX_NULL) {
            *out_dst = *p->dstRect;
        } else {
            out_dst->left = 0;
            out_dst->top = 0;
            out_dst->right = (int32_t)p->dst->dwWidth;
            out_dst->bottom = (int32_t)p->dst->dwHeight;
        }
    }
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_overlay_update(const HX_DD_OVERLAY_PARAMS *p) {
    volatile uint32_t *pmc;
    HX_DD_RECT srect, drect;
    int32_t src_w, src_h, dst_w, dst_h;
    uint32_t fourcc;

    g_ovl_stats.ovl_supported = 1u;
    if (!p || !p->src || !p->src->lpSurface) {
        return HX_DDERR_INVALIDPARAMS;
    }

    if ((p->dwFlags & HX_DDOVER_HIDE) != 0u) {
        hx_nv11_overlay_hide();
        return HX_DD_OK;
    }

    if (!p->dst || !p->dst->lpSurface) {
        return HX_DDERR_INVALIDPARAMS;
    }

    fourcc = p->src->dwFourCC;
    if (!hx_ddraw_is_supported_fourcc(fourcc)) {
        return HX_DDERR_UNSUPPORTED;
    }

    normalize_rects(p, &srect, &drect);
    if (srect.left < 0) srect.left = 0;
    if (srect.top < 0) srect.top = 0;
    if (srect.right > (int32_t)p->src->dwWidth) srect.right = (int32_t)p->src->dwWidth;
    if (srect.bottom > (int32_t)p->src->dwHeight) srect.bottom = (int32_t)p->src->dwHeight;
    if (drect.left < 0) drect.left = 0;
    if (drect.top < 0) drect.top = 0;
    if (drect.right > (int32_t)p->dst->dwWidth) drect.right = (int32_t)p->dst->dwWidth;
    if (drect.bottom > (int32_t)p->dst->dwHeight) drect.bottom = (int32_t)p->dst->dwHeight;

    src_w = srect.right - srect.left;
    src_h = srect.bottom - srect.top;
    dst_w = drect.right - drect.left;
    dst_h = drect.bottom - drect.top;
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        return HX_DD_OK;
    }

    g_ovl_stats.last_fourcc = fourcc;
    g_ovl_stats.last_dst_x  = (uint32_t)drect.left;
    g_ovl_stats.last_dst_y  = (uint32_t)drect.top;
    g_ovl_stats.last_dst_w  = (uint32_t)dst_w;
    g_ovl_stats.last_dst_h  = (uint32_t)dst_h;
    if (p->isFlip) {
        g_ovl_stats.ovl_flips++;
    } else {
        g_ovl_stats.ovl_ops++;
    }

    pmc = hx_nv11_get_pmc();
    if (hx_nv11_is_active() && pmc != HX_NULL && hx_nv11_get_display_bpp() != 8u) {
        uint32_t b = g_ovl_buf ^ 1u;
        uint32_t vram_off = 0u;
        uint32_t hw_pitch = p->src->lPitch;
        uint32_t hw_fourcc = fourcc;
        uint32_t direct_ok = 0u;
        uint32_t dsdx, dtdy, pitch_flags;

        if ((fourcc == HX_FOURCC_YUY2 || fourcc == HX_FOURCC_UYVY) &&
            (hw_pitch & 63u) == 0u &&
            hx_nv11_ptr_to_offset(p->src->lpSurface, &vram_off)) {
            direct_ok = 1u;
        }

        if (!direct_ok) {
            if (!ensure_stage_buffers(p->src->dwWidth, p->src->dwHeight, &hw_pitch)) {
                g_ovl_stats.faulted = 1u;
                return HX_DDERR_GENERIC;
            }
            if (fourcc == HX_FOURCC_YV12 || fourcc == HX_FOURCC_I420) {
                const uint8_t *py, *pu, *pv;
                uint32_t uv_pitch = 0u;
                yuv_get_420_planes(p->src, &py, &pu, &pv, &uv_pitch);
                hx_yuv_pack_420_to_yuy2(g_stage_buf[b], hw_pitch, py, pu, pv,
                                        p->src->lPitch, uv_pitch,
                                        p->src->dwWidth, p->src->dwHeight, 0u);
                hw_fourcc = HX_FOURCC_YUY2;
            } else {
                copy_packed_yuv(g_stage_buf[b], hw_pitch,
                                (const uint8_t *)p->src->lpSurface, p->src->lPitch,
                                p->src->dwWidth, p->src->dwHeight);
                hw_fourcc = fourcc;
            }
            if (!hx_nv11_ptr_to_offset(g_stage_buf[b], &vram_off)) {
                g_ovl_stats.faulted = 1u;
                return HX_DDERR_GENERIC;
            }
        }

        if (!g_ovl_reset_done) {
            nv11_pvideo_reset(pmc, p->dwDestCk);
        } else if (p->useDestCk) {
            pmc[PVIDEO_COLOR_KEY] = p->dwDestCk;
            g_ovl_stats.pvideo_ck_reg = p->dwDestCk;
        }

        dsdx = hx_udiv64_32((uint64_t)(uint32_t)src_w << 20, (uint32_t)dst_w);
        dtdy = hx_udiv64_32((uint64_t)(uint32_t)src_h << 20, (uint32_t)dst_h);

        pitch_flags = hw_pitch;
        if (p->useDestCk) {
            pitch_flags |= (1u << 20);
        }
        if (hw_fourcc != HX_FOURCC_UYVY) {
            pitch_flags |= (1u << 16);
        }

        pmc[PVIDEO_BASE_0 + b]      = vram_off;
        pmc[PVIDEO_SIZE_IN_0 + b]   = (p->src->dwHeight << 16) | (p->src->dwWidth & 0xFFFFu);
        pmc[PVIDEO_POINT_IN_0 + b]  = (((uint32_t)srect.top << 20) & 0xFFFF0000u) |
                                      (((uint32_t)srect.left << 4) & 0xFFFFu);
        pmc[PVIDEO_DS_DX_0 + b]     = dsdx;
        pmc[PVIDEO_DT_DY_0 + b]     = dtdy;
        pmc[PVIDEO_POINT_OUT_0 + b] = (((uint32_t)drect.top << 16) & 0xFFFF0000u) |
                                      ((uint32_t)drect.left & 0xFFFFu);
        pmc[PVIDEO_SIZE_OUT_0 + b]  = (((uint32_t)dst_h << 16) & 0xFFFF0000u) |
                                      ((uint32_t)dst_w & 0xFFFFu);
        pmc[PVIDEO_FORMAT_0 + b]    = pitch_flags;
        pmc[PVIDEO_STOP]            = 0u;
        pmc[PVIDEO_BUFFER]          = 1u << (b << 2);
        HX_COMPILER_BARRIER();

        g_ovl_buf = b;
        g_ovl_stats.ovl_hw_active   = 1u;
        g_ovl_stats.ovl_visible     = 1u;
        g_ovl_stats.pvideo_stop_reg = 0u;
        g_ovl_stats.pvideo_buf_reg  = 1u << (b << 2);
        return HX_DD_OK;
    }

    /* Software fallback (QEMU / HX_VIDEO=vesa / HX_VIDEO=386 / 8bpp mode) */
    g_ovl_stats.ovl_hw_active   = 0u;
    g_ovl_stats.ovl_visible     = 1u;
    g_ovl_stats.pvideo_stop_reg = 0u;
    return yuv_blt_sw(p->dst, p->src, &drect, &srect,
                      p->useDestCk, p->dwDestCk, p->dwDestCk,
                      HX_NULL, 0u);
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_overlay_set_pos(const HX_DD_OVERLAY_PARAMS *p) {
    if (!p || !p->src || !p->dst) {
        return HX_DDERR_INVALIDPARAMS;
    }
    return hx_nv11_overlay_update(p);
}

HX_STDCALL HX_NO_SSE void hx_nv11_get_ovl_stats(HX_NV11_OVL_STATS *out) {
    uint32_t i;
    uint8_t *d = (uint8_t *)out;
    const uint8_t *s = (const uint8_t *)&g_ovl_stats;
    if (!out) {
        return;
    }
    g_ovl_stats.ovl_supported = 1u;
    for (i = 0u; i < (uint32_t)sizeof(HX_NV11_OVL_STATS); i++) {
        d[i] = s[i];
    }
}
