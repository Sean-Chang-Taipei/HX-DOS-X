/*
 * HX-DOS-X Milestone 1.5: Katmai SSE1 Tiered Memory Operations (DKRNL32.DLL)
 *
 * Replaces SrcEmu/DKRNL32/FillMem.ASM when HX_ENABLE_SSE_MEMOPS=ON.
 * Uses one-time runtime dispatch in .BASE$IB (after PROCFEAT.ASM's .BASE$IA):
 *   - Non-FXSR / DKF_NOSSE: pure 386 rep movsd / rep stosd
 *   - FXSR + SSE1 enabled:
 *       <  64 B          : rep movsd / rep stosd
 *       64 B .. 16383 B  : cache-friendly SSE1 (movups/movaps)
 *       >= 16384 B       : streaming SSE1 (prefetchnta + movntps + sfence)
 *
 * Strictly freestanding, zero CRT/libgcc dependencies, zero SSE2, and never
 * touches x87/MMX registers (no EMMS overhead).
 */

#include "hxdosx/types.h"
#include "hxdosx/timing.h"
#include "hxdosx/memops.h"

/* External ASM globals from SrcEmu/DKRNL32/Init.ASM and PROCFEAT.ASM. */
extern uint32_t g_dwFlags;
extern uint8_t  g_bFXSRPresent;

#define HX_SSE_SMALL_THRESH  64u
#define HX_SSE_STREAM_THRESH 16384u

typedef void * (HX_CDECL *hx_move_fn_t)(void *dest, const void *src, uint32_t count);
typedef void   (HX_CDECL *hx_fill_fn_t)(void *dest, uint32_t count, uint8_t val);

static HX_CDECL HX_NO_SSE void *hx_move_x86(void *dest, const void *src, uint32_t count) {
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;

    if (count == 0u || d == s) {
        return dest;
    }

    /* Overlap check: copy backwards if dest falls inside (src, src + count). */
    if ((uint32_t)(d - s) < count) {
        const uint8_t *sb = s + count - 1u;
        uint8_t *db = d + count - 1u;
        uint32_t tail = count & 3u;
        uint32_t dwords = count >> 2;
        __asm__ volatile(
            "std\n\t"
            "rep movsb\n\t"
            "subl $3, %%esi\n\t"
            "subl $3, %%edi\n\t"
            "movl %3, %%ecx\n\t"
            "rep movsd\n\t"
            "cld"
            : "+D"(db), "+S"(sb), "+c"(tail)
            : "r"(dwords)
            : "memory", "cc"
        );
        return dest;
    }

    uint32_t dwords = count >> 2;
    uint32_t tail = count & 3u;
    __asm__ volatile(
        "cld\n\t"
        "rep movsd\n\t"
        "movl %3, %%ecx\n\t"
        "rep movsb"
        : "+D"(d), "+S"(s), "+c"(dwords)
        : "r"(tail)
        : "memory", "cc"
    );
    return dest;
}

static HX_CDECL HX_NO_SSE void hx_fill_x86(void *dest, uint32_t count, uint8_t val) {
    if (count == 0u) {
        return;
    }
    uint8_t *d = (uint8_t *)dest;
    uint32_t fill32 = (uint32_t)val * 0x01010101u;
    uint32_t dwords = count >> 2;
    uint32_t tail = count & 3u;
    __asm__ volatile(
        "cld\n\t"
        "rep stosl\n\t"
        "movl %3, %%ecx\n\t"
        "rep stosb"
        : "+D"(d), "+c"(dwords)
        : "a"(fill32), "r"(tail)
        : "memory", "cc"
    );
}

static HX_CDECL HX_TARGET_SSE1 void *hx_move_sse1(void *dest, const void *src, uint32_t count) {
    uint8_t *d = (uint8_t *)dest;
    const uint8_t *s = (const uint8_t *)src;

    if (count == 0u || d == s) {
        return dest;
    }
    if ((uint32_t)(d - s) < count || count < HX_SSE_SMALL_THRESH) {
        return hx_move_x86(dest, src, count);
    }

    uint32_t stream = (count >= HX_SSE_STREAM_THRESH) ? 1u : 0u;

    /* Align destination up to a 16-byte boundary. */
    uint32_t lead = (16u - ((uint32_t)d & 15u)) & 15u;
    if (lead != 0u) {
        uint32_t c = lead;
        __asm__ volatile(
            "cld\n\t"
            "rep movsb"
            : "+D"(d), "+S"(s), "+c"(c)
            :
            : "memory", "cc"
        );
        count -= lead;
    }

    uint32_t blocks = count >> 6;
    uint32_t rem = count & 63u;

    if (blocks != 0u) {
        if (stream != 0u) {
            if (((uint32_t)s & 15u) == 0u) {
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
                    "jnz 1b\n\t"
                    "sfence"
                    : "+D"(d), "+S"(s), "+c"(blocks)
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
                    "jnz 1b\n\t"
                    "sfence"
                    : "+D"(d), "+S"(s), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            }
        } else {
            if (((uint32_t)s & 15u) == 0u) {
                __asm__ volatile(
                    "1:\n\t"
                    "movaps   0(%1), %%xmm0\n\t"
                    "movaps  16(%1), %%xmm1\n\t"
                    "movaps  32(%1), %%xmm2\n\t"
                    "movaps  48(%1), %%xmm3\n\t"
                    "movaps %%xmm0,  0(%0)\n\t"
                    "movaps %%xmm1, 16(%0)\n\t"
                    "movaps %%xmm2, 32(%0)\n\t"
                    "movaps %%xmm3, 48(%0)\n\t"
                    "addl $64, %1\n\t"
                    "addl $64, %0\n\t"
                    "decl %2\n\t"
                    "jnz 1b"
                    : "+D"(d), "+S"(s), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            } else {
                __asm__ volatile(
                    "1:\n\t"
                    "movups   0(%1), %%xmm0\n\t"
                    "movups  16(%1), %%xmm1\n\t"
                    "movups  32(%1), %%xmm2\n\t"
                    "movups  48(%1), %%xmm3\n\t"
                    "movaps %%xmm0,  0(%0)\n\t"
                    "movaps %%xmm1, 16(%0)\n\t"
                    "movaps %%xmm2, 32(%0)\n\t"
                    "movaps %%xmm3, 48(%0)\n\t"
                    "addl $64, %1\n\t"
                    "addl $64, %0\n\t"
                    "decl %2\n\t"
                    "jnz 1b"
                    : "+D"(d), "+S"(s), "+c"(blocks)
                    :
                    : "memory", "cc", "xmm0", "xmm1", "xmm2", "xmm3"
                );
            }
        }
    }

    if (rem != 0u) {
        hx_move_x86(d, s, rem);
    }
    return dest;
}

static HX_CDECL HX_TARGET_SSE1 void hx_fill_sse1(void *dest, uint32_t count, uint8_t val) {
    if (count < HX_SSE_SMALL_THRESH) {
        hx_fill_x86(dest, count, val);
        return;
    }

    uint8_t *d = (uint8_t *)dest;
    uint32_t stream = (count >= HX_SSE_STREAM_THRESH) ? 1u : 0u;

    /* Align destination up to a 16-byte boundary. */
    uint32_t lead = (16u - ((uint32_t)d & 15u)) & 15u;
    if (lead != 0u) {
        uint32_t c = lead;
        __asm__ volatile(
            "cld\n\t"
            "rep stosb"
            : "+D"(d), "+c"(c)
            : "a"((uint32_t)val)
            : "memory", "cc"
        );
        count -= lead;
    }

    uint32_t blocks = count >> 6;
    uint32_t rem = count & 63u;
    uint32_t fill32 = (uint32_t)val * 0x01010101u;

    if (blocks != 0u) {
        if (stream != 0u) {
            __asm__ volatile(
                "movss %2, %%xmm0\n\t"
                "shufps $0x00, %%xmm0, %%xmm0\n\t"
                "1:\n\t"
                "movntps %%xmm0,  0(%0)\n\t"
                "movntps %%xmm0, 16(%0)\n\t"
                "movntps %%xmm0, 32(%0)\n\t"
                "movntps %%xmm0, 48(%0)\n\t"
                "addl $64, %0\n\t"
                "decl %1\n\t"
                "jnz 1b\n\t"
                "sfence"
                : "+D"(d), "+c"(blocks)
                : "m"(fill32)
                : "memory", "cc", "xmm0"
            );
        } else {
            __asm__ volatile(
                "movss %2, %%xmm0\n\t"
                "shufps $0x00, %%xmm0, %%xmm0\n\t"
                "1:\n\t"
                "movaps %%xmm0,  0(%0)\n\t"
                "movaps %%xmm0, 16(%0)\n\t"
                "movaps %%xmm0, 32(%0)\n\t"
                "movaps %%xmm0, 48(%0)\n\t"
                "addl $64, %0\n\t"
                "decl %1\n\t"
                "jnz 1b"
                : "+D"(d), "+c"(blocks)
                : "m"(fill32)
                : "memory", "cc", "xmm0"
            );
        }
    }

    if (rem != 0u) {
        hx_fill_x86(d, rem, val);
    }
}

static hx_move_fn_t s_move_fn     = hx_move_x86;
static hx_fill_fn_t s_fill_fn     = hx_fill_x86;
static uint8_t      s_sse1_active = 0u;

/*
 * DKRNL32 .BASE$IB initializer (runs after PROCFEAT.ASM's .BASE$IA Install).
 */
static void HX_STDCALL HX_NO_SSE hx_memops_init(void) {
    if ((g_dwFlags & HX_DKF_NOSSE) != 0u) {
        return;
    }
    if (g_bFXSRPresent == 0u) {
        return;
    }
    s_move_fn     = hx_move_sse1;
    s_fill_fn     = hx_fill_sse1;
    s_sse1_active = 1u;
}

typedef void (HX_STDCALL *hx_init_fn_t)(void);
HX_SECTION(".BASE$IB") HX_USED
static hx_init_fn_t s_hx_memops_init_slot = hx_memops_init;

void HX_STDCALL HX_NO_SSE RtlFillMemory(void *buffer, uint32_t count, uint32_t cChar) {
    s_fill_fn(buffer, count, (uint8_t)cChar);
}

void HX_STDCALL HX_NO_SSE RtlZeroMemory(void *buffer, uint32_t count) {
    s_fill_fn(buffer, count, 0u);
}

void * HX_STDCALL HX_NO_SSE RtlMoveMemory(void *dest, const void *src, uint32_t count) {
    return s_move_fn(dest, src, count);
}

uint32_t HX_CDECL HX_NO_SSE hx_memops_sse1_active(void) {
    return (uint32_t)s_sse1_active;
}
