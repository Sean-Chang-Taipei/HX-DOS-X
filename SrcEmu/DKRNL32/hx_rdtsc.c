/*
 * HX-DOS-X Milestone 1: C-based Calibrated RDTSC High-Precision Timing Engine
 *
 * Replaces SrcEmu/DKRNL32/QPerfCnt.ASM when HX_ENABLE_RDTSC=ON and hooks
 * DKRNL32's .BASE$IB initializer table (right after TIMERHLP.ASM's .BASE$IA)
 * to accelerate:
 *   - QueryPerformanceCounter / QueryPerformanceFrequency
 *   - GetTickCount / GetTickCount64 (via g_dwGetTimerValuems)
 *   - WINMM timeGetTime (delegates to GetTickCount)
 *
 * Strictly freestanding, zero CRT/libgcc dependencies, Katmai-safe (no SSE2),
 * and IRQ-safe (HX_NO_SSE on timer/calibration paths).
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"

/* External ASM globals from SrcEmu/DKRNL32/Init.ASM and TIMERHLP.ASM. */
extern uint32_t  g_dwFlags;
extern uintptr_t g_dwGetTimerValue;
extern uintptr_t g_dwGetTimerValuems;

#define HX_CPUID_FEAT_TSC  (1u << 4)
#define HX_PIT_HZ          1193182ULL
#define HX_PIT_LEGACY_HZ   1193180LL
#define HX_PIT_CAL_TICKS   29830u
#define HX_PIT_CAL_HALF    14915u
#define HX_CAL_POLL_LIMIT  20000000u
#define HX_TSC_MIN_HZ      1000000ULL
#define HX_TSC_MAX_HZ      10000000000ULL

static uint64_t  s_tsc_hz              = 0;
static uint64_t  s_tsc_origin          = 0;
static uint64_t  s_tick_base_tsc       = 0;
static uint64_t  s_tick_base_ms        = 0;
static uint32_t  s_tsc_per_ms          = 0;
static uintptr_t s_legacy_get_timer_ms = 0;
static uint8_t   s_rdtsc_active        = 0;

/*
 * Calibrates TSC frequency against PIT Channel 2 (25.000 ms one-shot gate).
 * Runs with speaker disabled (bit 1 of port 0x61 = 0). Returns 0 on failure.
 */
static HX_NO_SSE uint64_t hx_calibrate_tsc_pit(void) {
    uint8_t p61_orig = hx_inb(0x61u);
    uint8_t p61_dis  = (uint8_t)(p61_orig & 0xFCu);

    /* Disable Ch2 gate + speaker, program Mode 0 lobyte/hibyte binary. */
    hx_outb(0x61u, p61_dis);
    hx_io_wait();
    hx_outb(0x43u, 0xB0u);
    hx_io_wait();
    hx_outb(0x42u, (uint8_t)(HX_PIT_CAL_TICKS & 0xFFu));
    hx_io_wait();
    hx_outb(0x42u, (uint8_t)(HX_PIT_CAL_TICKS >> 8));
    hx_io_wait();

    /* Enable Ch2 gate (keep speaker off), then capture serialized RDTSC. */
    hx_outb(0x61u, (uint8_t)(p61_dis | 0x01u));
    uint64_t t0 = hx_rdtsc_serialized();

    uint32_t guard = HX_CAL_POLL_LIMIT;
    while (((hx_inb(0x61u) & 0x20u) == 0u) && (--guard != 0u)) {
        HX_COMPILER_BARRIER();
    }

    uint64_t t1 = hx_rdtsc_serialized();

    /* Restore original port 0x61 state. */
    hx_outb(0x61u, p61_orig);

    if (guard == 0u || t1 <= t0) {
        return 0ULL;
    }

    uint64_t delta = t1 - t0;
    uint64_t hz = hx_udiv64_32(delta * HX_PIT_HZ + HX_PIT_CAL_HALF, HX_PIT_CAL_TICKS);
    if (hz < HX_TSC_MIN_HZ || hz > HX_TSC_MAX_HZ) {
        return 0ULL;
    }
    return hz;
}

/*
 * Legacy PIT QueryPerformanceCounter fallback matching QPerfCnt.ASM semantics.
 */
static HX_NO_SSE uint64_t hx_legacy_pit_qpc(void) {
    uint32_t ax_val, dx_val;
    __asm__ volatile(
        "call *%2\n\t"
        : "=a"(ax_val), "=d"(dx_val)
        : "r"(g_dwGetTimerValue)
        : "ecx", "cc", "memory"
    );
    uint32_t low32  = ((dx_val & 0xFFFFu) << 16) | (ax_val & 0xFFFFu);
    uint32_t high32 = dx_val >> 16;
    return ((uint64_t)high32 << 32) | (uint64_t)low32;
}

/*
 * IRQ-safe RDTSC millisecond timer hooked into g_dwGetTimerValuems.
 * Must preserve callee-saved registers and never touch XMM/FPU state.
 */
static HX_CDECL HX_NO_SSE uint64_t hx_rdtsc_get_timer_ms(void) {
    uint64_t now = hx_rdtsc();
    uint64_t delta = (now >= s_tick_base_tsc) ? (now - s_tick_base_tsc) : 0ULL;
    return s_tick_base_ms + hx_udiv64_32(delta, s_tsc_per_ms);
}

/*
 * DKRNL32 .BASE$IB initializer (runs after TIMERHLP.ASM's .BASE$IA Init).
 */
static void HX_STDCALL HX_NO_SSE hx_rdtsc_init(void) {
    if ((g_dwFlags & HX_DKF_NORDTSC) != 0u) {
        return;
    }
    if (!hx_has_cpuid()) {
        return;
    }

    uint32_t max_leaf = 0;
    hx_cpuid(0u, &max_leaf, HX_NULL, HX_NULL, HX_NULL);
    if (max_leaf < 1u) {
        return;
    }

    uint32_t feat_edx = 0;
    hx_cpuid(1u, HX_NULL, HX_NULL, HX_NULL, &feat_edx);
    if ((feat_edx & HX_CPUID_FEAT_TSC) == 0u) {
        return;
    }

    uint64_t hz = hx_calibrate_tsc_pit();
    if (hz == 0ULL) {
        return;
    }

    uint32_t per_ms = (uint32_t)hx_udiv64_32(hz + 500ULL, 1000u);
    if (per_ms == 0u) {
        per_ms = 1u;
    }

    s_tsc_hz     = hz;
    s_tsc_per_ms = per_ms;
    s_tsc_origin = hx_rdtsc();
    HX_COMPILER_BARRIER();
    s_rdtsc_active = 1u;

    if ((g_dwFlags & HX_DKF_USERTC) == 0u) {
        s_legacy_get_timer_ms = g_dwGetTimerValuems;
        s_tick_base_ms = ((uint64_t (HX_CDECL *)(void))s_legacy_get_timer_ms)();
        s_tick_base_tsc = hx_rdtsc();
        HX_COMPILER_BARRIER();
        g_dwGetTimerValuems = (uintptr_t)&hx_rdtsc_get_timer_ms;
    }
}

typedef void (HX_STDCALL *hx_init_fn_t)(void);
HX_SECTION(".BASE$IB") HX_USED
static hx_init_fn_t s_hx_rdtsc_init_slot = hx_rdtsc_init;

/*
 * Win32 QueryPerformanceCounter (@4 stdcall).
 */
HX_BOOL HX_STDCALL HX_NO_SSE QueryPerformanceCounter(HX_LARGE_INTEGER *lpPerformanceCount) {
    uint64_t val = s_rdtsc_active ? (hx_rdtsc() - s_tsc_origin) : hx_legacy_pit_qpc();
    if (lpPerformanceCount != HX_NULL) {
        lpPerformanceCount->QuadPart = (int64_t)val;
    }
    return HX_TRUE;
}

/*
 * Win32 QueryPerformanceFrequency (@4 stdcall).
 */
HX_BOOL HX_STDCALL HX_NO_SSE QueryPerformanceFrequency(HX_LARGE_INTEGER *lpFrequency) {
    if (lpFrequency == HX_NULL) {
        return HX_FALSE;
    }
    lpFrequency->QuadPart = s_rdtsc_active ? (int64_t)s_tsc_hz : HX_PIT_LEGACY_HZ;
    return HX_TRUE;
}

uint64_t HX_CDECL HX_NO_SSE hx_rdtsc_get_hz(void) {
    return s_rdtsc_active ? s_tsc_hz : (uint64_t)HX_PIT_LEGACY_HZ;
}

uint32_t HX_CDECL HX_NO_SSE hx_rdtsc_is_active(void) {
    return (uint32_t)s_rdtsc_active;
}
