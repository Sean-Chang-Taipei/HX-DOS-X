/*
 * HX-DOS-X Milestone 3 Phase 3A: Katmai SSE1 + 386 DirectDraw Blitter
 *
 * Linked into DDDRAW.DLL when HX_ENABLE_DDRAW_ACCEL=ON.
 * Provides:
 *   - Runtime dispatch between Katmai SSE1 (prefetchnta + movntps + sfence)
 *     and pure 386 fallback controlled by CPUID (FXSR+SSE), DKRNL32 (DKF_NOSSE=512),
 *     and HX_VIDEO ("386" / "nosse" vs "sse1" / "vesa" / "auto" / "nv11").
 *   - Contiguous & strided rect copy with full same-surface overlap handling.
 *   - DDBLT_COLORFILL (8/16/24/32bpp).
 *   - SrcColorKey / DstColorKey / Override (single key & range) for 8/16/32bpp.
 *   - IDirectDrawClipper multi-rect clipping.
 *   - Nearest-neighbor stretch using 16.16 fixed-point via hx_udiv64_32().
 *   - Format conversion 16bpp (RGB565) <-> 32bpp (XRGB8888).
 *   - IDirectDraw4/7 GetDeviceIdentifier() helper.
 *
 * Strictly freestanding, zero CRT/libgcc, zero SSE2 instructions.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/ddraw_blt.h"
#include "hxdosx/nv11_2d.h"
#include "hxdosx/nv11_overlay.h"

extern uint32_t HX_STDCALL GetEnvironmentVariableA(const char *lpName,
                                                   char *lpBuffer,
                                                   uint32_t nSize);

#define HX_DDRAW_STREAM_THRESH 16384u
#define HX_DKF_NOSSE           512u
#define HX_DDID_SIZE           1064u

static uint32_t g_ddraw_use_sse1   = 0u;
static uint32_t g_ddraw_blt_inited = 0u;

/* --------------------------------------------------------------------------
 * Freestanding string & env parsing helpers (HX_NO_SSE)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE char to_lower_ascii(char c) {
    if (c >= 'A' && c <= 'Z') {
        return (char)(c + ('a' - 'A'));
    }
    return c;
}

static HX_NO_SSE int32_t str_ieq(const char *a, const char *b) {
    while (*a && *b) {
        if (to_lower_ascii(*a) != to_lower_ascii(*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static HX_NO_SSE void str_copy_fixed(char *dst, const char *src, uint32_t max_len) {
    uint32_t i = 0u;
    if (max_len == 0u) {
        return;
    }
    while (i + 1u < max_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static HX_NO_SSE uint32_t parse_u32_dec(const char *s) {
    uint32_t val = 0u;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        val = val * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return val;
}

HX_STDCALL HX_NO_SSE void hx_ddraw_blt_init(void) {
    uint32_t has_sse1 = 0u;
    uint32_t dkf_nosse = 0u;
    uint32_t force_386 = 0u;
    uint32_t allow_nv11 = 1u;
    char buf[32];
    uint32_t n;

    if (hx_has_cpuid()) {
        uint32_t eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
        hx_cpuid(0u, &eax, &ebx, &ecx, &edx);
        if (eax >= 1u) {
            hx_cpuid(1u, &eax, &ebx, &ecx, &edx);
            /* Require both FXSR (bit 24) and SSE (bit 25). */
            if ((edx & ((1u << 24) | (1u << 25))) == ((1u << 24) | (1u << 25))) {
                has_sse1 = 1u;
            }
        }
    }

    buf[0] = '\0';
    n = GetEnvironmentVariableA("DKRNL32", buf, (uint32_t)sizeof(buf));
    if (n > 0u && n < (uint32_t)sizeof(buf)) {
        if ((parse_u32_dec(buf) & HX_DKF_NOSSE) != 0u) {
            dkf_nosse = 1u;
        }
    }

    buf[0] = '\0';
    n = GetEnvironmentVariableA("HX_VIDEO", buf, (uint32_t)sizeof(buf));
    if (n > 0u && n < (uint32_t)sizeof(buf)) {
        if (str_ieq(buf, "386") || str_ieq(buf, "nosse")) {
            force_386  = 1u;
            allow_nv11 = 0u;
        } else if (str_ieq(buf, "vesa") || str_ieq(buf, "sse1")) {
            allow_nv11 = 0u;
        }
    }

    g_ddraw_use_sse1 = (has_sse1 && !dkf_nosse && !force_386) ? 1u : 0u;
    g_ddraw_blt_inited = 1u;
    hx_nv11_init(allow_nv11);
}

HX_STDCALL HX_NO_SSE uint32_t hx_ddraw_sse1_enabled(void) {
    if (!g_ddraw_blt_inited) {
        hx_ddraw_blt_init();
    }
    return g_ddraw_use_sse1;
}

HX_STDCALL HX_NO_SSE uint32_t hx_ddraw_get_device_id(void *lpDDID, uint32_t dwFlags) {
    uint8_t *p = (uint8_t *)lpDDID;
    HX_NV11_STATS st;
    uint32_t i;

    if (!p) {
        return HX_DDERR_INVALIDPARAMS;
    }
    if (!g_ddraw_blt_inited) {
        hx_ddraw_blt_init();
    }

    if (dwFlags == HX_DDID_NV11_STATS_FLAG) {
        hx_nv11_get_stats((HX_NV11_STATS *)lpDDID);
        return HX_DD_OK;
    }
    if (dwFlags == HX_DDID_NV11_OVL_STATS_FLAG) {
        hx_nv11_get_ovl_stats((HX_NV11_OVL_STATS *)lpDDID);
        return HX_DD_OK;
    }

    hx_nv11_get_stats(&st);

    /* sizeof(DDDEVICEIDENTIFIER) = 512 + 512 + 8 + 16 + 16 = 1064 bytes */
    for (i = 0u; i < HX_DDID_SIZE; i++) {
        p[i] = 0u;
    }

    str_copy_fixed((char *)(p + 0u), "dddraw.dll", 512u);
    if (st.active) {
        str_copy_fixed((char *)(p + 512u), "HX-DOS-X DirectDraw (NVIDIA NV11 2D HW)", 512u);
    } else if (g_ddraw_use_sse1) {
        str_copy_fixed((char *)(p + 512u), "HX-DOS-X DirectDraw (VESA/SSE1)", 512u);
    } else {
        str_copy_fixed((char *)(p + 512u), "HX-DOS-X DirectDraw (VESA/386)", 512u);
    }

    /* liDriverVersion at +1024: 3.20.0.1 */
    *(uint32_t *)(p + 1024u) = 0x00000001u;
    *(uint32_t *)(p + 1028u) = 0x00030014u;
    if (st.hw_present) {
        *(uint32_t *)(p + 1032u) = st.vendor_id;
        *(uint32_t *)(p + 1036u) = st.device_id;
        *(uint32_t *)(p + 1044u) = st.revision;
    }

    return HX_DD_OK;
}

/* --------------------------------------------------------------------------
 * Low-level 386 & Katmai SSE1 Copy / Fill Primitives
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void blt_copy_row_x86(uint8_t *dst, const uint8_t *src, uint32_t bytes) {
    uint32_t dwords = bytes >> 2;
    uint32_t tail = bytes & 3u;
    if (bytes == 0u) {
        return;
    }
    __asm__ volatile(
        "cld\n\t"
        "rep movsd\n\t"
        "movl %3, %%ecx\n\t"
        "rep movsb"
        : "+D"(dst), "+S"(src), "+c"(dwords)
        : "r"(tail)
        : "memory", "cc"
    );
}

static HX_NO_SSE void blt_copy_row_rev_x86(uint8_t *dst, const uint8_t *src, uint32_t bytes) {
    if (bytes == 0u) {
        return;
    }
    dst += bytes - 1u;
    src += bytes - 1u;
    __asm__ volatile(
        "std\n\t"
        "rep movsb\n\t"
        "cld"
        : "+D"(dst), "+S"(src), "+c"(bytes)
        :
        : "memory", "cc"
    );
}

static HX_TARGET_SSE1 void blt_sfence(void) {
    __asm__ volatile("sfence" ::: "memory");
}

static HX_TARGET_SSE1 void blt_copy_row_sse1(uint8_t *dst,
                                             const uint8_t *src,
                                             uint32_t bytes,
                                             uint32_t use_nt) {
    uint32_t lead;
    uint32_t blocks;
    uint32_t rem;

    if (bytes < 64u) {
        blt_copy_row_x86(dst, src, bytes);
        return;
    }

    lead = (16u - ((uint32_t)(uintptr_t)dst & 15u)) & 15u;
    if (lead != 0u) {
        uint32_t c = lead;
        __asm__ volatile(
            "cld\n\t"
            "rep movsb"
            : "+D"(dst), "+S"(src), "+c"(c)
            :
            : "memory", "cc"
        );
        bytes -= lead;
    }

    blocks = bytes >> 6;
    rem = bytes & 63u;

    if (blocks != 0u) {
        if (use_nt != 0u) {
            if (((uint32_t)(uintptr_t)src & 15u) == 0u) {
                __asm__ volatile(
                    "1:\n\t"
                    "prefetchnta 256(%1)\n\t"
                    "movaps   0(%1), %%xmm0\n\t"
                    "movaps  16(%1), %%xmm1\n\t"
                    "movaps  32(%1), %%xmm2\n\t"
                    "movaps  48(%1), %%xmm3\n\t"
                    "movntps %%xmm0,  0(%0)\n\t"
                    "movntps %%xmm1, 16(%0)\n\t"
                    "movntps %%xmm2, 32(%0)\n\t"
                    "movntps %%xmm3, 48(%0)\n\t"
                    "addl $64, %1\n\t"
                    "addl $64, %0\n\t"
                    "decl %2\n\t"
                    "jnz 1b"
                    : "+D"(dst), "+S"(src), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            } else {
                __asm__ volatile(
                    "1:\n\t"
                    "prefetchnta 256(%1)\n\t"
                    "movups   0(%1), %%xmm0\n\t"
                    "movups  16(%1), %%xmm1\n\t"
                    "movups  32(%1), %%xmm2\n\t"
                    "movups  48(%1), %%xmm3\n\t"
                    "movntps %%xmm0,  0(%0)\n\t"
                    "movntps %%xmm1, 16(%0)\n\t"
                    "movntps %%xmm2, 32(%0)\n\t"
                    "movntps %%xmm3, 48(%0)\n\t"
                    "addl $64, %1\n\t"
                    "addl $64, %0\n\t"
                    "decl %2\n\t"
                    "jnz 1b"
                    : "+D"(dst), "+S"(src), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            }
        } else {
            if (((uint32_t)(uintptr_t)src & 15u) == 0u) {
                __asm__ volatile(
                    "1:\n\t"
                    "movaps  0(%1), %%xmm0\n\t"
                    "movaps 16(%1), %%xmm1\n\t"
                    "movaps 32(%1), %%xmm2\n\t"
                    "movaps 48(%1), %%xmm3\n\t"
                    "movaps %%xmm0,  0(%0)\n\t"
                    "movaps %%xmm1, 16(%0)\n\t"
                    "movaps %%xmm2, 32(%0)\n\t"
                    "movaps %%xmm3, 48(%0)\n\t"
                    "addl $64, %1\n\t"
                    "addl $64, %0\n\t"
                    "decl %2\n\t"
                    "jnz 1b"
                    : "+D"(dst), "+S"(src), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            } else {
                __asm__ volatile(
                    "1:\n\t"
                    "movups  0(%1), %%xmm0\n\t"
                    "movups 16(%1), %%xmm1\n\t"
                    "movups 32(%1), %%xmm2\n\t"
                    "movups 48(%1), %%xmm3\n\t"
                    "movaps %%xmm0,  0(%0)\n\t"
                    "movaps %%xmm1, 16(%0)\n\t"
                    "movaps %%xmm2, 32(%0)\n\t"
                    "movaps %%xmm3, 48(%0)\n\t"
                    "addl $64, %1\n\t"
                    "addl $64, %0\n\t"
                    "decl %2\n\t"
                    "jnz 1b"
                    : "+D"(dst), "+S"(src), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            }
        }
    }

    if (rem != 0u) {
        blt_copy_row_x86(dst, src, rem);
    }
}

static HX_NO_SSE void blt_fill_row_x86(uint8_t *dst,
                                       uint32_t pixels,
                                       uint32_t bpp,
                                       uint32_t color) {
    if (pixels == 0u) {
        return;
    }
    if (bpp == 8u) {
        uint32_t fill32 = (color & 0xFFu) * 0x01010101u;
        uint32_t dwords = pixels >> 2;
        uint32_t tail = pixels & 3u;
        __asm__ volatile(
            "cld\n\t"
            "rep stosl\n\t"
            "movl %3, %%ecx\n\t"
            "rep stosb"
            : "+D"(dst), "+c"(dwords)
            : "a"(fill32), "r"(tail)
            : "memory", "cc"
        );
    } else if (bpp == 16u) {
        uint16_t c16 = (uint16_t)(color & 0xFFFFu);
        uint32_t fill32 = (uint32_t)c16 | ((uint32_t)c16 << 16);
        if (((uintptr_t)dst & 3u) != 0u) {
            *(uint16_t *)dst = c16;
            dst += 2u;
            pixels--;
        }
        if (pixels >= 2u) {
            uint32_t dwords = pixels >> 1;
            __asm__ volatile(
                "cld\n\t"
                "rep stosl"
                : "+D"(dst), "+c"(dwords)
                : "a"(fill32)
                : "memory", "cc"
            );
        }
        if ((pixels & 1u) != 0u) {
            *(uint16_t *)dst = c16;
        }
    } else if (bpp == 24u) {
        uint8_t b0 = (uint8_t)(color & 0xFFu);
        uint8_t b1 = (uint8_t)((color >> 8) & 0xFFu);
        uint8_t b2 = (uint8_t)((color >> 16) & 0xFFu);
        uint32_t i;
        for (i = 0u; i < pixels; i++) {
            dst[0] = b0;
            dst[1] = b1;
            dst[2] = b2;
            dst += 3u;
        }
    } else if (bpp == 32u) {
        __asm__ volatile(
            "cld\n\t"
            "rep stosl"
            : "+D"(dst), "+c"(pixels)
            : "a"(color)
            : "memory", "cc"
        );
    }
}

static HX_TARGET_SSE1 void blt_fill_row_sse1(uint8_t *dst,
                                             uint32_t pixels,
                                             uint32_t bpp,
                                             uint32_t color,
                                             uint32_t use_nt) {
    uint32_t bpp_bytes = bpp >> 3;
    uint32_t bytes = pixels * bpp_bytes;
    uint32_t pat[4] __attribute__((aligned(16)));
    uint32_t val32;
    uint32_t blocks;
    uint32_t rem_bytes;

    if (bpp == 24u || bytes < 64u) {
        blt_fill_row_x86(dst, pixels, bpp, color);
        return;
    }

    if (bpp == 8u) {
        val32 = (color & 0xFFu) * 0x01010101u;
        while (bytes > 0u && ((uintptr_t)dst & 15u) != 0u) {
            *dst++ = (uint8_t)(color & 0xFFu);
            bytes--;
        }
    } else if (bpp == 16u) {
        uint16_t c16 = (uint16_t)(color & 0xFFFFu);
        if (((uintptr_t)dst & 1u) != 0u) {
            blt_fill_row_x86(dst, pixels, bpp, color);
            return;
        }
        val32 = (uint32_t)c16 | ((uint32_t)c16 << 16);
        while (bytes >= 2u && ((uintptr_t)dst & 15u) != 0u) {
            *(uint16_t *)dst = c16;
            dst += 2u;
            bytes -= 2u;
        }
    } else {
        if (((uintptr_t)dst & 3u) != 0u) {
            blt_fill_row_x86(dst, pixels, bpp, color);
            return;
        }
        val32 = color;
        while (bytes >= 4u && ((uintptr_t)dst & 15u) != 0u) {
            *(uint32_t *)dst = val32;
            dst += 4u;
            bytes -= 4u;
        }
    }

    pat[0] = val32;
    pat[1] = val32;
    pat[2] = val32;
    pat[3] = val32;

    blocks = bytes >> 6;
    rem_bytes = bytes & 63u;

    if (blocks != 0u) {
        if (use_nt != 0u) {
            __asm__ volatile(
                "movaps (%2), %%xmm0\n\t"
                "1:\n\t"
                "movntps %%xmm0,  0(%0)\n\t"
                "movntps %%xmm0, 16(%0)\n\t"
                "movntps %%xmm0, 32(%0)\n\t"
                "movntps %%xmm0, 48(%0)\n\t"
                "addl $64, %0\n\t"
                "decl %1\n\t"
                "jnz 1b"
                : "+D"(dst), "+c"(blocks)
                : "r"(pat)
                : "memory", "cc", "xmm0"
            );
        } else {
            __asm__ volatile(
                "movaps (%2), %%xmm0\n\t"
                "1:\n\t"
                "movaps %%xmm0,  0(%0)\n\t"
                "movaps %%xmm0, 16(%0)\n\t"
                "movaps %%xmm0, 32(%0)\n\t"
                "movaps %%xmm0, 48(%0)\n\t"
                "addl $64, %0\n\t"
                "decl %1\n\t"
                "jnz 1b"
                : "+D"(dst), "+c"(blocks)
                : "r"(pat)
                : "memory", "cc", "xmm0"
            );
        }
    }

    if (rem_bytes != 0u) {
        uint32_t rem_pixels = (bpp == 8u) ? rem_bytes : ((bpp == 16u) ? (rem_bytes >> 1) : (rem_bytes >> 2));
        blt_fill_row_x86(dst, rem_pixels, bpp, color);
    }
}

/* --------------------------------------------------------------------------
 * Pixel format conversion helpers (RGB565 <-> XRGB8888)
 * -------------------------------------------------------------------------- */

static inline uint32_t rgb565_to_xrgb8888(uint16_t p) {
    uint32_t r = (uint32_t)((p >> 11) & 0x1Fu);
    uint32_t g = (uint32_t)((p >> 5) & 0x3Fu);
    uint32_t b = (uint32_t)(p & 0x1Fu);
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return (r << 16) | (g << 8) | b;
}

static inline uint16_t xrgb8888_to_rgb565(uint32_t p) {
    uint32_t r = (p >> 19) & 0x1Fu;
    uint32_t g = (p >> 10) & 0x3Fu;
    uint32_t b = (p >> 3) & 0x1Fu;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* --------------------------------------------------------------------------
 * 1:1 Same-BPP ColorKey Loops (386 + SSE1 Prefetch variant)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void blt_ck_row_8(uint8_t *dst,
                                   const uint8_t *src,
                                   uint32_t w,
                                   uint32_t use_sck, uint32_t sck_lo, uint32_t sck_hi,
                                   uint32_t use_dck, uint32_t dck_lo, uint32_t dck_hi) {
    uint32_t x;
    if (use_sck && !use_dck && sck_lo == sck_hi) {
        uint8_t key = (uint8_t)sck_lo;
        for (x = 0u; x < w; x++) {
            uint8_t p = src[x];
            if (p != key) {
                dst[x] = p;
            }
        }
        return;
    }
    for (x = 0u; x < w; x++) {
        uint8_t p = src[x];
        if (use_sck && p >= (uint8_t)sck_lo && p <= (uint8_t)sck_hi) {
            continue;
        }
        if (use_dck) {
            uint8_t dp = dst[x];
            if (dp < (uint8_t)dck_lo || dp > (uint8_t)dck_hi) {
                continue;
            }
        }
        dst[x] = p;
    }
}

static HX_NO_SSE void blt_ck_row_16(uint16_t *dst,
                                    const uint16_t *src,
                                    uint32_t w,
                                    uint32_t use_sck, uint32_t sck_lo, uint32_t sck_hi,
                                    uint32_t use_dck, uint32_t dck_lo, uint32_t dck_hi) {
    uint32_t x;
    if (use_sck && !use_dck && sck_lo == sck_hi) {
        uint16_t key = (uint16_t)sck_lo;
        for (x = 0u; x < w; x++) {
            uint16_t p = src[x];
            if (p != key) {
                dst[x] = p;
            }
        }
        return;
    }
    for (x = 0u; x < w; x++) {
        uint16_t p = src[x];
        if (use_sck && p >= (uint16_t)sck_lo && p <= (uint16_t)sck_hi) {
            continue;
        }
        if (use_dck) {
            uint16_t dp = dst[x];
            if (dp < (uint16_t)dck_lo || dp > (uint16_t)dck_hi) {
                continue;
            }
        }
        dst[x] = p;
    }
}

static HX_NO_SSE void blt_ck_row_32(uint32_t *dst,
                                    const uint32_t *src,
                                    uint32_t w,
                                    uint32_t use_sck, uint32_t sck_lo, uint32_t sck_hi,
                                    uint32_t use_dck, uint32_t dck_lo, uint32_t dck_hi) {
    uint32_t x;
    if (use_sck && !use_dck && sck_lo == sck_hi) {
        uint32_t key = sck_lo;
        for (x = 0u; x < w; x++) {
            uint32_t p = src[x];
            if (p != key) {
                dst[x] = p;
            }
        }
        return;
    }
    for (x = 0u; x < w; x++) {
        uint32_t p = src[x];
        if (use_sck && p >= sck_lo && p <= sck_hi) {
            continue;
        }
        if (use_dck) {
            uint32_t dp = dst[x];
            if (dp < dck_lo || dp > dck_hi) {
                continue;
            }
        }
        dst[x] = p;
    }
}

static HX_TARGET_SSE1 void blt_prefetch_row(const uint8_t *src, uint32_t bytes) {
    uint32_t off = 0u;
    while (off < bytes) {
        __asm__ volatile("prefetchnta (%0)" :: "r"(src + off));
        off += 32u;
    }
}

/* --------------------------------------------------------------------------
 * Katmai MMX / SSE1 SrcColorKey Block Helpers (ZERO SSE2, single emms/block)
 * -------------------------------------------------------------------------- */

static HX_TARGET_SSE1 void blt_ck_block_mmx_sys8(uint8_t *dst, uint32_t dpitch,
                                                 const uint8_t *src, uint32_t spitch,
                                                 uint32_t w, uint32_t h, uint8_t key) {
    uint32_t k32 = (uint32_t)key * 0x01010101u;
    uint32_t k64[2] __attribute__((aligned(8)));
    uint32_t y;
    k64[0] = k32;
    k64[1] = k32;
    for (y = 0u; y < h; y++) {
        uint8_t *dp = dst;
        const uint8_t *sp = src;
        uint32_t q = w >> 3;
        uint32_t rem = w & 7u;
        if (q != 0u) {
            __asm__ volatile(
                "movq (%3), %%mm7\n\t"
                "1:\n\t"
                "movq (%1), %%mm0\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpeqb %%mm7, %%mm1\n\t"
                "movq (%0), %%mm2\n\t"
                "pand %%mm1, %%mm2\n\t"
                "pandn %%mm0, %%mm1\n\t"
                "por %%mm2, %%mm1\n\t"
                "movq %%mm1, (%0)\n\t"
                "addl $8, %0\n\t"
                "addl $8, %1\n\t"
                "decl %2\n\t"
                "jnz 1b"
                : "+r"(dp), "+r"(sp), "+r"(q)
                : "r"(k64)
                : "memory", "cc", "mm0", "mm1", "mm2", "mm7"
            );
        }
        while (rem-- != 0u) {
            uint8_t p = *sp++;
            if (p != key) {
                *dp = p;
            }
            dp++;
        }
        dst += dpitch;
        src += spitch;
    }
    __asm__ volatile("emms" ::: "memory");
}

static HX_TARGET_SSE1 void blt_ck_block_mmx_sys16(uint8_t *dst, uint32_t dpitch,
                                                  const uint8_t *src, uint32_t spitch,
                                                  uint32_t w, uint32_t h, uint16_t key) {
    uint32_t k32 = (uint32_t)key | ((uint32_t)key << 16);
    uint32_t k64[2] __attribute__((aligned(8)));
    uint32_t y;
    k64[0] = k32;
    k64[1] = k32;
    for (y = 0u; y < h; y++) {
        uint8_t *dp = dst;
        const uint8_t *sp = src;
        uint32_t q = w >> 2;
        uint32_t rem = w & 3u;
        if (q != 0u) {
            __asm__ volatile(
                "movq (%3), %%mm7\n\t"
                "1:\n\t"
                "movq (%1), %%mm0\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpeqw %%mm7, %%mm1\n\t"
                "movq (%0), %%mm2\n\t"
                "pand %%mm1, %%mm2\n\t"
                "pandn %%mm0, %%mm1\n\t"
                "por %%mm2, %%mm1\n\t"
                "movq %%mm1, (%0)\n\t"
                "addl $8, %0\n\t"
                "addl $8, %1\n\t"
                "decl %2\n\t"
                "jnz 1b"
                : "+r"(dp), "+r"(sp), "+r"(q)
                : "r"(k64)
                : "memory", "cc", "mm0", "mm1", "mm2", "mm7"
            );
        }
        while (rem-- != 0u) {
            uint16_t p = *(const uint16_t *)sp;
            if (p != key) {
                *(uint16_t *)dp = p;
            }
            sp += 2u;
            dp += 2u;
        }
        dst += dpitch;
        src += spitch;
    }
    __asm__ volatile("emms" ::: "memory");
}

static HX_TARGET_SSE1 void blt_ck_block_mmx_sys32(uint8_t *dst, uint32_t dpitch,
                                                  const uint8_t *src, uint32_t spitch,
                                                  uint32_t w, uint32_t h, uint32_t key) {
    uint32_t k64[2] __attribute__((aligned(8)));
    uint32_t y;
    k64[0] = key;
    k64[1] = key;
    for (y = 0u; y < h; y++) {
        uint8_t *dp = dst;
        const uint8_t *sp = src;
        uint32_t q = w >> 1;
        uint32_t rem = w & 1u;
        if (q != 0u) {
            __asm__ volatile(
                "movq (%3), %%mm7\n\t"
                "1:\n\t"
                "movq (%1), %%mm0\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpeqd %%mm7, %%mm1\n\t"
                "movq (%0), %%mm2\n\t"
                "pand %%mm1, %%mm2\n\t"
                "pandn %%mm0, %%mm1\n\t"
                "por %%mm2, %%mm1\n\t"
                "movq %%mm1, (%0)\n\t"
                "addl $8, %0\n\t"
                "addl $8, %1\n\t"
                "decl %2\n\t"
                "jnz 1b"
                : "+r"(dp), "+r"(sp), "+r"(q)
                : "r"(k64)
                : "memory", "cc", "mm0", "mm1", "mm2", "mm7"
            );
        }
        if (rem != 0u) {
            uint32_t p = *(const uint32_t *)sp;
            if (p != key) {
                *(uint32_t *)dp = p;
            }
        }
        dst += dpitch;
        src += spitch;
    }
    __asm__ volatile("emms" ::: "memory");
}

static HX_TARGET_SSE1 void blt_ck_block_mmx_vram8(uint8_t *dst, uint32_t dpitch,
                                                  const uint8_t *src, uint32_t spitch,
                                                  uint32_t w, uint32_t h, uint8_t key) {
    uint32_t k32 = (uint32_t)key * 0x01010101u;
    uint32_t k64[2] __attribute__((aligned(8)));
    uint32_t y;
    k64[0] = k32;
    k64[1] = k32;
    for (y = 0u; y < h; y++) {
        uint8_t *dp = dst;
        const uint8_t *sp = src;
        uint32_t q = w >> 3;
        uint32_t rem = w & 7u;
        if (y + 1u < h && w >= 64u) {
            blt_prefetch_row(src + spitch, w);
        }
        while (q-- != 0u) {
            uint32_t mask;
            __asm__ volatile(
                "movq (%2), %%mm7\n\t"
                "movq (%1), %%mm0\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpeqb %%mm7, %%mm1\n\t"
                "pmovmskb %%mm1, %0\n\t"
                "testl %0, %0\n\t"
                "jnz 1f\n\t"
                "movq %%mm0, (%3)\n\t"
                "1:"
                : "=r"(mask)
                : "r"(sp), "r"(k64), "r"(dp)
                : "memory", "cc", "mm0", "mm1", "mm7"
            );
            if (mask != 0u && mask != 0xFFu) {
                if ((mask & 0x01u) == 0u) dp[0] = sp[0];
                if ((mask & 0x02u) == 0u) dp[1] = sp[1];
                if ((mask & 0x04u) == 0u) dp[2] = sp[2];
                if ((mask & 0x08u) == 0u) dp[3] = sp[3];
                if ((mask & 0x10u) == 0u) dp[4] = sp[4];
                if ((mask & 0x20u) == 0u) dp[5] = sp[5];
                if ((mask & 0x40u) == 0u) dp[6] = sp[6];
                if ((mask & 0x80u) == 0u) dp[7] = sp[7];
            }
            dp += 8u;
            sp += 8u;
        }
        while (rem-- != 0u) {
            uint8_t p = *sp++;
            if (p != key) {
                *dp = p;
            }
            dp++;
        }
        dst += dpitch;
        src += spitch;
    }
    __asm__ volatile("emms" ::: "memory");
}

static HX_TARGET_SSE1 void blt_ck_block_mmx_vram16(uint8_t *dst, uint32_t dpitch,
                                                   const uint8_t *src, uint32_t spitch,
                                                   uint32_t w, uint32_t h, uint16_t key) {
    uint32_t k32 = (uint32_t)key | ((uint32_t)key << 16);
    uint32_t k64[2] __attribute__((aligned(8)));
    uint32_t y;
    k64[0] = k32;
    k64[1] = k32;
    for (y = 0u; y < h; y++) {
        uint16_t *dp = (uint16_t *)dst;
        const uint16_t *sp = (const uint16_t *)src;
        uint32_t q = w >> 2;
        uint32_t rem = w & 3u;
        if (y + 1u < h && (w << 1) >= 64u) {
            blt_prefetch_row(src + spitch, w << 1);
        }
        while (q-- != 0u) {
            uint32_t mask;
            __asm__ volatile(
                "movq (%2), %%mm7\n\t"
                "movq (%1), %%mm0\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpeqw %%mm7, %%mm1\n\t"
                "pmovmskb %%mm1, %0\n\t"
                "testl %0, %0\n\t"
                "jnz 1f\n\t"
                "movq %%mm0, (%3)\n\t"
                "1:"
                : "=r"(mask)
                : "r"(sp), "r"(k64), "r"(dp)
                : "memory", "cc", "mm0", "mm1", "mm7"
            );
            if (mask != 0u && mask != 0xFFu) {
                if ((mask & 0x01u) == 0u) dp[0] = sp[0];
                if ((mask & 0x04u) == 0u) dp[1] = sp[1];
                if ((mask & 0x10u) == 0u) dp[2] = sp[2];
                if ((mask & 0x40u) == 0u) dp[3] = sp[3];
            }
            dp += 4u;
            sp += 4u;
        }
        while (rem-- != 0u) {
            uint16_t p = *sp++;
            if (p != key) {
                *dp = p;
            }
            dp++;
        }
        dst += dpitch;
        src += spitch;
    }
    __asm__ volatile("emms" ::: "memory");
}

static HX_TARGET_SSE1 void blt_ck_block_mmx_vram32(uint8_t *dst, uint32_t dpitch,
                                                   const uint8_t *src, uint32_t spitch,
                                                   uint32_t w, uint32_t h, uint32_t key) {
    uint32_t k64[2] __attribute__((aligned(8)));
    uint32_t y;
    k64[0] = key;
    k64[1] = key;
    for (y = 0u; y < h; y++) {
        uint32_t *dp = (uint32_t *)dst;
        const uint32_t *sp = (const uint32_t *)src;
        uint32_t q = w >> 1;
        uint32_t rem = w & 1u;
        if (y + 1u < h && (w << 2) >= 64u) {
            blt_prefetch_row(src + spitch, w << 2);
        }
        while (q-- != 0u) {
            uint32_t mask;
            __asm__ volatile(
                "movq (%2), %%mm7\n\t"
                "movq (%1), %%mm0\n\t"
                "movq %%mm0, %%mm1\n\t"
                "pcmpeqd %%mm7, %%mm1\n\t"
                "pmovmskb %%mm1, %0\n\t"
                "testl %0, %0\n\t"
                "jnz 1f\n\t"
                "movq %%mm0, (%3)\n\t"
                "1:"
                : "=r"(mask)
                : "r"(sp), "r"(k64), "r"(dp)
                : "memory", "cc", "mm0", "mm1", "mm7"
            );
            if (mask != 0u && mask != 0xFFu) {
                if ((mask & 0x0Fu) == 0u) dp[0] = sp[0];
                if ((mask & 0xF0u) == 0u) dp[1] = sp[1];
            }
            dp += 2u;
            sp += 2u;
        }
        if (rem != 0u) {
            uint32_t p = *sp;
            if (p != key) {
                *dp = p;
            }
        }
        dst += dpitch;
        src += spitch;
    }
    __asm__ volatile("emms" ::: "memory");
}

/* --------------------------------------------------------------------------
 * Main Blit Dispatcher
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t blt_exec_colorfill(const HX_DD_BLT_PARAMS *p,
                                             const HX_DD_RECT *drect,
                                             uint32_t clip_count) {
    const HX_DD_SURFACE_INFO *dst = p->dst;
    uint32_t bpp = dst->dwBpp;
    uint32_t bpp_bytes = bpp >> 3;
    uint32_t use_sse1 = (g_ddraw_use_sse1 && bpp != 24u) ? 1u : 0u;
    uint32_t dst_is_vram = ((dst->dwCaps & HX_DDSCAPS_VIDEOMEMORY) != 0u) ? 1u : 0u;
    uint32_t used_nt = 0u;
    uint32_t ci;

    for (ci = 0u; ci < clip_count; ci++) {
        HX_DD_RECT clip;
        int32_t cx0, cy0, cx1, cy1;
        uint32_t w, h, row_bytes, total_bytes, use_nt;
        uint8_t *dp;

        if (p->clipCount > 0u && p->clipRects != HX_NULL) {
            clip = p->clipRects[ci];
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

        w = (uint32_t)(cx1 - cx0);
        h = (uint32_t)(cy1 - cy0);
        row_bytes = w * bpp_bytes;
        total_bytes = row_bytes * h;
        use_nt = (dst_is_vram || total_bytes >= HX_DDRAW_STREAM_THRESH) ? 1u : 0u;
        dp = (uint8_t *)dst->lpSurface + (uint32_t)cy0 * dst->lPitch + (uint32_t)cx0 * bpp_bytes;

        if (row_bytes == dst->lPitch && w == dst->dwWidth) {
            uint32_t total_pixels = w * h;
            if (use_sse1) {
                blt_fill_row_sse1(dp, total_pixels, bpp, p->dwFillColor, use_nt);
                if (use_nt && total_bytes >= 64u) {
                    used_nt = 1u;
                }
            } else {
                blt_fill_row_x86(dp, total_pixels, bpp, p->dwFillColor);
            }
        } else {
            uint32_t y;
            for (y = 0u; y < h; y++) {
                if (use_sse1) {
                    blt_fill_row_sse1(dp, w, bpp, p->dwFillColor, use_nt);
                    if (use_nt && row_bytes >= 64u) {
                        used_nt = 1u;
                    }
                } else {
                    blt_fill_row_x86(dp, w, bpp, p->dwFillColor);
                }
                dp += dst->lPitch;
            }
        }
    }

    if (used_nt) {
        blt_sfence();
    }
    return HX_DD_OK;
}

static HX_NO_SSE uint32_t blt_exec_src(const HX_DD_BLT_PARAMS *p,
                                       const HX_DD_RECT *drect,
                                       uint32_t clip_count) {
    const HX_DD_SURFACE_INFO *dst = p->dst;
    const HX_DD_SURFACE_INFO *src = p->src;
    HX_DD_RECT srect;
    int32_t src_w, src_h, dst_w, dst_h;
    uint32_t sbpp = src->dwBpp;
    uint32_t dbpp = dst->dwBpp;
    uint32_t sbpp_bytes = sbpp >> 3;
    uint32_t dbpp_bytes = dbpp >> 3;
    uint32_t use_sck = 0u, sck_lo = 0u, sck_hi = 0u;
    uint32_t use_dck = 0u, dck_lo = 0u, dck_hi = 0u;
    uint32_t is_stretch, is_conv;
    uint32_t step_x = 0u, step_y = 0u;
    uint32_t dst_is_vram = ((dst->dwCaps & HX_DDSCAPS_VIDEOMEMORY) != 0u) ? 1u : 0u;
    uint32_t used_nt = 0u;
    uint32_t same_surf = (src->lpSurface == dst->lpSurface) ? 1u : 0u;
    uint32_t ci;

    if ((sbpp != 8u && sbpp != 16u && sbpp != 24u && sbpp != 32u) ||
        (dbpp != 8u && dbpp != 16u && dbpp != 24u && dbpp != 32u)) {
        return HX_DDERR_GENERIC;
    }

    if (p->srcRect != HX_NULL) {
        srect = *p->srcRect;
    } else {
        srect.left = 0;
        srect.top = 0;
        srect.right = (int32_t)src->dwWidth;
        srect.bottom = (int32_t)src->dwHeight;
    }

    src_w = srect.right - srect.left;
    src_h = srect.bottom - srect.top;
    dst_w = drect->right - drect->left;
    dst_h = drect->bottom - drect->top;
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        return HX_DD_OK;
    }

    /* Validate source rect bounds for non-stretch clamping */
    if (srect.left < 0) srect.left = 0;
    if (srect.top < 0) srect.top = 0;
    if (srect.right > (int32_t)src->dwWidth) srect.right = (int32_t)src->dwWidth;
    if (srect.bottom > (int32_t)src->dwHeight) srect.bottom = (int32_t)src->dwHeight;
    src_w = srect.right - srect.left;
    src_h = srect.bottom - srect.top;
    if (src_w <= 0 || src_h <= 0) {
        return HX_DD_OK;
    }

    if ((p->dwFlags & HX_DDBLT_KEYSRCOVERRIDE) != 0u) {
        use_sck = 1u;
        sck_lo = p->dwOvrSrcCkLow;
        sck_hi = p->dwOvrSrcCkHigh;
    } else if ((p->dwFlags & HX_DDBLT_KEYSRC) != 0u) {
        use_sck = 1u;
        sck_lo = src->dwSrcCkLow;
        sck_hi = src->dwSrcCkHigh;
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

    is_stretch = (dst_w != src_w || dst_h != src_h) ? 1u : 0u;
    is_conv = (sbpp != dbpp) ? 1u : 0u;

    if (is_stretch) {
        step_x = hx_udiv64_32(((uint64_t)(uint32_t)src_w << 16), (uint32_t)dst_w);
        step_y = hx_udiv64_32(((uint64_t)(uint32_t)src_h << 16), (uint32_t)dst_h);
    }

    if (is_conv && !((sbpp == 16u && dbpp == 32u) || (sbpp == 32u && dbpp == 16u))) {
        return HX_DDERR_UNSUPPORTED;
    }

    for (ci = 0u; ci < clip_count; ci++) {
        HX_DD_RECT clip;
        int32_t cx0, cy0, cx1, cy1;
        uint32_t w, h;

        if (p->clipCount > 0u && p->clipRects != HX_NULL) {
            clip = p->clipRects[ci];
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

        w = (uint32_t)(cx1 - cx0);
        h = (uint32_t)(cy1 - cy0);

        /* Sub-path B1: Fast 1:1 same-bpp opaque copy */
        if (!is_stretch && !is_conv && !use_sck && !use_dck) {
            int32_t sx0 = srect.left + (cx0 - drect->left);
            int32_t sy0 = srect.top + (cy0 - drect->top);
            int32_t sx1 = sx0 + (int32_t)w;
            int32_t sy1 = sy0 + (int32_t)h;
            uint32_t row_bytes, total_bytes, use_nt;
            uint8_t *dp;
            const uint8_t *sp;

            if (sx0 < 0) { cx0 -= sx0; sx0 = 0; }
            if (sy0 < 0) { cy0 -= sy0; sy0 = 0; }
            if (sx1 > (int32_t)src->dwWidth) { cx1 -= (sx1 - (int32_t)src->dwWidth); sx1 = (int32_t)src->dwWidth; }
            if (sy1 > (int32_t)src->dwHeight) { cy1 -= (sy1 - (int32_t)src->dwHeight); sy1 = (int32_t)src->dwHeight; }
            if (cx1 <= cx0 || cy1 <= cy0) {
                continue;
            }
            w = (uint32_t)(cx1 - cx0);
            h = (uint32_t)(cy1 - cy0);
            row_bytes = w * dbpp_bytes;
            total_bytes = row_bytes * h;
            use_nt = (dst_is_vram || total_bytes >= HX_DDRAW_STREAM_THRESH) ? 1u : 0u;

            if (same_surf && (cy0 > sy0 || (cy0 == sy0 && cx0 > sx0))) {
                uint32_t y;
                int32_t dy_step = (cy0 > sy0) ? -(int32_t)dst->lPitch : (int32_t)dst->lPitch;
                int32_t sy_step = (cy0 > sy0) ? -(int32_t)src->lPitch : (int32_t)src->lPitch;
                uint32_t start_y = (cy0 > sy0) ? (h - 1u) : 0u;

                dp = (uint8_t *)dst->lpSurface + (uint32_t)(cy0 + (int32_t)start_y) * dst->lPitch + (uint32_t)cx0 * dbpp_bytes;
                sp = (const uint8_t *)src->lpSurface + (uint32_t)(sy0 + (int32_t)start_y) * src->lPitch + (uint32_t)sx0 * sbpp_bytes;

                if (cy0 == sy0 && cx0 > sx0) {
                    for (y = 0u; y < h; y++) {
                        blt_copy_row_rev_x86(dp, sp, row_bytes);
                        dp += dy_step;
                        sp += sy_step;
                    }
                } else {
                    for (y = 0u; y < h; y++) {
                        if (g_ddraw_use_sse1 && !same_surf) {
                            blt_copy_row_sse1(dp, sp, row_bytes, use_nt);
                        } else {
                            blt_copy_row_x86(dp, sp, row_bytes);
                        }
                        dp += dy_step;
                        sp += sy_step;
                    }
                }
            } else {
                dp = (uint8_t *)dst->lpSurface + (uint32_t)cy0 * dst->lPitch + (uint32_t)cx0 * dbpp_bytes;
                sp = (const uint8_t *)src->lpSurface + (uint32_t)sy0 * src->lPitch + (uint32_t)sx0 * sbpp_bytes;

                if (row_bytes == src->lPitch && row_bytes == dst->lPitch) {
                    if (g_ddraw_use_sse1) {
                        blt_copy_row_sse1(dp, sp, total_bytes, use_nt);
                        if (use_nt && total_bytes >= 64u) {
                            used_nt = 1u;
                        }
                    } else {
                        blt_copy_row_x86(dp, sp, total_bytes);
                    }
                } else {
                    uint32_t y;
                    for (y = 0u; y < h; y++) {
                        if (g_ddraw_use_sse1) {
                            blt_copy_row_sse1(dp, sp, row_bytes, use_nt);
                            if (use_nt && row_bytes >= 64u) {
                                used_nt = 1u;
                            }
                        } else {
                            blt_copy_row_x86(dp, sp, row_bytes);
                        }
                        dp += dst->lPitch;
                        sp += src->lPitch;
                    }
                }
            }
            continue;
        }

        /* Sub-path B2: 1:1 same-bpp ColorKey (8/16/32bpp) */
        if (!is_stretch && !is_conv && (use_sck || use_dck) && sbpp != 24u) {
            int32_t sx0 = srect.left + (cx0 - drect->left);
            int32_t sy0 = srect.top + (cy0 - drect->top);
            int32_t sx1 = sx0 + (int32_t)w;
            int32_t sy1 = sy0 + (int32_t)h;
            uint32_t row_bytes, y;
            uint8_t *dp;
            const uint8_t *sp;

            if (sx0 < 0) { cx0 -= sx0; sx0 = 0; }
            if (sy0 < 0) { cy0 -= sy0; sy0 = 0; }
            if (sx1 > (int32_t)src->dwWidth) { cx1 -= (sx1 - (int32_t)src->dwWidth); sx1 = (int32_t)src->dwWidth; }
            if (sy1 > (int32_t)src->dwHeight) { cy1 -= (sy1 - (int32_t)src->dwHeight); sy1 = (int32_t)src->dwHeight; }
            if (cx1 <= cx0 || cy1 <= cy0) {
                continue;
            }
            w = (uint32_t)(cx1 - cx0);
            h = (uint32_t)(cy1 - cy0);
            row_bytes = w * dbpp_bytes;

            uint32_t src_is_vram = ((src->dwCaps & HX_DDSCAPS_VIDEOMEMORY) != 0u) ? 1u : 0u;
            dp = (uint8_t *)dst->lpSurface + (uint32_t)cy0 * dst->lPitch + (uint32_t)cx0 * dbpp_bytes;
            sp = (const uint8_t *)src->lpSurface + (uint32_t)sy0 * src->lPitch + (uint32_t)sx0 * sbpp_bytes;

            if (g_ddraw_use_sse1 && use_sck && !use_dck && sck_lo == sck_hi && !src_is_vram && !same_surf) {
                if (!dst_is_vram) {
                    if (sbpp == 8u) {
                        blt_ck_block_mmx_sys8(dp, dst->lPitch, sp, src->lPitch, w, h, (uint8_t)sck_lo);
                    } else if (sbpp == 16u) {
                        blt_ck_block_mmx_sys16(dp, dst->lPitch, sp, src->lPitch, w, h, (uint16_t)sck_lo);
                    } else {
                        blt_ck_block_mmx_sys32(dp, dst->lPitch, sp, src->lPitch, w, h, sck_lo);
                    }
                    continue;
                } else {
                    if (sbpp == 8u) {
                        blt_ck_block_mmx_vram8(dp, dst->lPitch, sp, src->lPitch, w, h, (uint8_t)sck_lo);
                    } else if (sbpp == 16u) {
                        blt_ck_block_mmx_vram16(dp, dst->lPitch, sp, src->lPitch, w, h, (uint16_t)sck_lo);
                    } else {
                        blt_ck_block_mmx_vram32(dp, dst->lPitch, sp, src->lPitch, w, h, sck_lo);
                    }
                    continue;
                }
            }

            for (y = 0u; y < h; y++) {
                if (g_ddraw_use_sse1 && y + 1u < h && row_bytes >= 64u) {
                    blt_prefetch_row(sp + src->lPitch, row_bytes);
                }
                if (sbpp == 8u) {
                    blt_ck_row_8(dp, sp, w, use_sck, sck_lo, sck_hi, use_dck, dck_lo, dck_hi);
                } else if (sbpp == 16u) {
                    blt_ck_row_16((uint16_t *)dp, (const uint16_t *)sp, w,
                                  use_sck, sck_lo, sck_hi, use_dck, dck_lo, dck_hi);
                } else {
                    blt_ck_row_32((uint32_t *)dp, (const uint32_t *)sp, w,
                                  use_sck, sck_lo, sck_hi, use_dck, dck_lo, dck_hi);
                }
                dp += dst->lPitch;
                sp += src->lPitch;
            }
            continue;
        }

        /* Sub-path B3 & B4: Stretch and/or 16<->32bpp format conversion (optional ColorKey) */
        {
            uint32_t y, x;
            uint32_t v_base = is_stretch ? ((uint32_t)(cy0 - drect->top) * step_y) : 0u;
            uint32_t u_base = is_stretch ? ((uint32_t)(cx0 - drect->left) * step_x) : 0u;
            int32_t sx_max = srect.right - 1;
            int32_t sy_max = srect.bottom - 1;

            for (y = 0u; y < h; y++) {
                int32_t sy;
                uint32_t u;
                const uint8_t *srow;
                uint8_t *drow;

                if (is_stretch) {
                    sy = srect.top + (int32_t)((v_base + y * step_y) >> 16);
                    if (sy > sy_max) sy = sy_max;
                } else {
                    sy = srect.top + (cy0 - drect->top) + (int32_t)y;
                    if (sy < 0 || sy >= (int32_t)src->dwHeight) continue;
                }

                srow = (const uint8_t *)src->lpSurface + (uint32_t)sy * src->lPitch;
                drow = (uint8_t *)dst->lpSurface + (uint32_t)(cy0 + (int32_t)y) * dst->lPitch + (uint32_t)cx0 * dbpp_bytes;
                u = u_base;

                for (x = 0u; x < w; x++) {
                    int32_t sx;
                    uint32_t spx, dpx;

                    if (is_stretch) {
                        sx = srect.left + (int32_t)(u >> 16);
                        if (sx > sx_max) sx = sx_max;
                        u += step_x;
                    } else {
                        sx = srect.left + (cx0 - drect->left) + (int32_t)x;
                        if (sx < 0 || sx >= (int32_t)src->dwWidth) continue;
                    }

                    if (sbpp == 8u) {
                        spx = (uint32_t)srow[sx];
                    } else if (sbpp == 16u) {
                        spx = (uint32_t)((const uint16_t *)srow)[sx];
                    } else if (sbpp == 24u) {
                        const uint8_t *sp3 = srow + sx * 3;
                        spx = (uint32_t)sp3[0] | ((uint32_t)sp3[1] << 8) | ((uint32_t)sp3[2] << 16);
                    } else {
                        spx = ((const uint32_t *)srow)[sx];
                    }

                    if (use_sck && spx >= sck_lo && spx <= sck_hi) {
                        continue;
                    }

                    if (use_dck) {
                        uint32_t cur_d;
                        if (dbpp == 8u) {
                            cur_d = (uint32_t)drow[x];
                        } else if (dbpp == 16u) {
                            cur_d = (uint32_t)((uint16_t *)drow)[x];
                        } else if (dbpp == 24u) {
                            uint8_t *dp3 = drow + x * 3;
                            cur_d = (uint32_t)dp3[0] | ((uint32_t)dp3[1] << 8) | ((uint32_t)dp3[2] << 16);
                        } else {
                            cur_d = ((uint32_t *)drow)[x];
                        }
                        if (cur_d < dck_lo || cur_d > dck_hi) {
                            continue;
                        }
                    }

                    if (!is_conv) {
                        dpx = spx;
                    } else if (sbpp == 16u && dbpp == 32u) {
                        dpx = rgb565_to_xrgb8888((uint16_t)spx);
                    } else {
                        dpx = (uint32_t)xrgb8888_to_rgb565(spx);
                    }

                    if (dbpp == 8u) {
                        drow[x] = (uint8_t)dpx;
                    } else if (dbpp == 16u) {
                        ((uint16_t *)drow)[x] = (uint16_t)dpx;
                    } else if (dbpp == 24u) {
                        uint8_t *dp3 = drow + x * 3;
                        dp3[0] = (uint8_t)(dpx & 0xFFu);
                        dp3[1] = (uint8_t)((dpx >> 8) & 0xFFu);
                        dp3[2] = (uint8_t)((dpx >> 16) & 0xFFu);
                    } else {
                        ((uint32_t *)drow)[x] = dpx;
                    }
                }
            }
        }
    }

    if (used_nt) {
        blt_sfence();
    }
    return HX_DD_OK;
}

HX_STDCALL HX_NO_SSE uint32_t hx_ddraw_blt_exec(const HX_DD_BLT_PARAMS *p) {
    HX_DD_RECT drect;
    uint32_t clip_count;

    if (!g_ddraw_blt_inited) {
        hx_ddraw_blt_init();
    }
    if (!p || !p->dst || !p->dst->lpSurface) {
        return HX_DDERR_INVALIDPARAMS;
    }
    if (p->dst->dwBpp != 8u && p->dst->dwBpp != 16u &&
        p->dst->dwBpp != 24u && p->dst->dwBpp != 32u) {
        return HX_DDERR_GENERIC;
    }

    if (p->dstRect != HX_NULL) {
        drect = *p->dstRect;
    } else {
        drect.left = 0;
        drect.top = 0;
        drect.right = (int32_t)p->dst->dwWidth;
        drect.bottom = (int32_t)p->dst->dwHeight;
    }

    if (drect.right <= drect.left || drect.bottom <= drect.top) {
        return HX_DD_OK;
    }

    clip_count = (p->clipCount > 0u && p->clipRects != HX_NULL) ? p->clipCount : 1u;

    if (hx_nv11_is_active()) {
        if (hx_nv11_try_blt(p)) {
            return HX_DD_OK;
        }
        if (((p->dst->dwCaps & HX_DDSCAPS_VIDEOMEMORY) != 0u) ||
            (p->src && ((p->src->dwCaps & HX_DDSCAPS_VIDEOMEMORY) != 0u))) {
            hx_nv11_sync();
        }
    }

    if ((p->dwFlags & HX_DDBLT_COLORFILL) != 0u) {
        return blt_exec_colorfill(p, &drect, clip_count);
    }

    if (!p->src || !p->src->lpSurface) {
        return HX_DDERR_INVALIDPARAMS;
    }

    if (p->src->dwFourCC != 0u) {
        return hx_ddraw_yuv_blt(p);
    }

    return blt_exec_src(p, &drect, clip_count);
}
