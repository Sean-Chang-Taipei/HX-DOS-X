#ifndef HXDOSX_TIMING_H
#define HXDOSX_TIMING_H

#include "types.h"

/* DKRNL32 g_dwFlags timing & SIMD bits (aligned with SrcEmu/DKRNL32/DKRNL32.INC). */
#define HX_DKF_USERTC  0x0010u
#define HX_DKF_NORDTSC 0x0100u
#define HX_DKF_NOSSE   0x0200u

/* Exported Win32 performance counter APIs implemented in C (hx_rdtsc.c). */
HX_BOOL HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *lpPerformanceCount);
HX_BOOL HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *lpFrequency);

/* Internal calibrated RDTSC query helpers exposed for diagnostics / sub-modules. */
uint64_t HX_CDECL hx_rdtsc_get_hz(void);
uint32_t HX_CDECL hx_rdtsc_is_active(void);

#endif /* HXDOSX_TIMING_H */
