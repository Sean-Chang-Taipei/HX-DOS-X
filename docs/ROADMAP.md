# HX-DOS-X Hardware-Targeted Optimization Roadmap

**HX-DOS-X** is a specialized fork derived from **HX-DOS-CMake (v2.24)** that progressively replaces and accelerates high-level Win32 emulation DLLs using freestanding C11 (`Clang` + `LLD`) mixed with upstream `UASM64` assembly.

---

## 1. Target Hardware Profile

| Component | Specification |
| :--- | :--- |
| **CPU** | Intel Pentium III 500MHz (Katmai — MMX + **SSE1 only, NO SSE2**) |
| **Memory** | 384MB SDRAM |
| **2D / AGP GPU** | NVIDIA GeForce2 MX 64MB AGP |
| **3D GPU** | 3dfx Voodoo2 12MB |
| **Audio** | Gravis Ultrasound MAX (GF1 / CS4231) |
| **Storage** | 8GB CompactFlash IDE |

---

## 2. C/ASM Mixed-Build & ISA Rules

All C modules linked into HX Win32 emulation DLLs must be compiled via `hx_add_c_objects()` in [`cmake/HxMixedBuild.cmake`](../cmake/HxMixedBuild.cmake) using:

```text
-m32 -march=pentium3 -msse -mno-sse2
-O2 -std=c11 -ffreestanding -fno-builtin -fno-stack-protector
-fno-exceptions -fno-asynchronous-unwind-tables -fno-unwind-tables
-mno-stack-arg-probe -mstackrealign
```

Key architectural invariants:
1. **Strict Katmai SSE1 Ceiling**: `-mno-sse2` is mandatory. Never emit `lfence`/`mfence` or SSE2 double/integer vector instructions (`*pd`, `*sd`, `movdqa`, `pxor`, etc.). Use `cpuid` leaf 0 for serialization (`hx_rdtsc_serialized()`).
2. **Zero CRT / Zero `libgcc`**: DLLs link with `-nostdlib`. Avoid 64-bit `/` or `%` operators that pull in `__udivdi3`/`__umoddi3`; use `hx_udiv64_32()` from [`Include/hxdosx/x86_io.h`](../Include/hxdosx/x86_io.h).
3. **Stack Realignment (`-mstackrealign`)**: Legacy Win32 and ASM callers only guarantee 4-byte stack alignment; `-mstackrealign` prevents `#GP` faults on 16-byte aligned SSE1 `movaps` spills.
4. **IRQ-Safe Paths (`HX_NO_SSE`)**: Functions invoked from interrupt/timer context or prior to SSE state stabilization must be annotated with `HX_NO_SSE` (`__attribute__((target("no-sse")))`).

---

## 3. Milestones

### Milestone 0 — Project Foundation & Mixed-Build Infrastructure *(Complete)*
- Seed clean out-of-source CMake build from `HX-DOS-CMake (v2.24)`.
- Add freestanding headers [`Include/hxdosx/types.h`](../Include/hxdosx/types.h), [`Include/hxdosx/x86_io.h`](../Include/hxdosx/x86_io.h), and [`Include/hxdosx/timing.h`](../Include/hxdosx/timing.h).
- Add [`cmake/HxMixedBuild.cmake`](../cmake/HxMixedBuild.cmake) (`hx_add_c_objects`).
- Enable `CR4.OSFXSR` (bit 9) + `CR4.OSXMMEXCPT` (bit 10) and clear `CR0.EM` in `HDPMI` when `CPUID` reports `FXSR` + `SSE` (`?ENABLESSE=1`), preserving full backwards compatibility on pre-SSE CPUs.

### Milestone 1 — C-Based Calibrated RDTSC Timing Engine (`DKRNL32.DLL`) *(Complete)*
- Replace `SrcEmu/DKRNL32/QPerfCnt.ASM` with [`SrcEmu/DKRNL32/hx_rdtsc.c`](../SrcEmu/DKRNL32/hx_rdtsc.c) (toggleable via `-DHX_ENABLE_RDTSC=ON/OFF`).
- Calibrate CPU TSC frequency at DLL attach (`.BASE$IB`) against PIT Channel 2 (`25 ms` one-shot gate, speaker muted).
- Implement `QueryPerformanceCounter` & `QueryPerformanceFrequency` in C with automatic legacy PIT fallback (`DKF_NORDTSC` or non-RDTSC CPUs).
- Hook `g_dwGetTimerValuems` (when `DKF_USERTC` is clear) to accelerate `GetTickCount`, `GetTickCount64`, and `WINMM.DLL`'s `timeGetTime` using `hx_rdtsc_get_timer_ms` (`HX_NO_SSE`).

### Milestone 1.5 — `DKRNL32` `FXSAVE`/`FXRSTOR` Context & Katmai SSE1 Memory Ops *(Complete)*
- Preserve full x87 + MMX + XMM0–XMM7 + MXCSR across preemptive thread switches using a 16-byte-aligned 512-byte FXSAVE area inside each thread's existing 4KB TIB page (`THREAD`/`CONTEXT` ABI untouched; toggleable via `-DHX_ENABLE_FXSR=ON/OFF` and runtime `DKF_NOSSE` = `512`).
- Replace `SrcEmu/DKRNL32/FillMem.ASM` with [`SrcEmu/DKRNL32/hx_memops.c`](../SrcEmu/DKRNL32/hx_memops.c) (toggleable via `-DHX_ENABLE_SSE_MEMOPS=ON/OFF`), providing one-time runtime-dispatched tiered `RtlMoveMemory` / `RtlFillMemory` / `RtlZeroMemory`: `rep movsd`/`rep stosd` (<64B), cache-friendly `movups`/`movaps` (64B–16KB), and non-temporal `prefetchnta` + `movntps` + `sfence` (>=16KB).
- Hot SSE1 functions are annotated with `HX_TARGET_SSE1` so the codebase remains merge-friendly with `HX-DOS-CMake` whether built with PIII-dedicated flags or a generic `-march=i486` baseline.

### Milestone 2 — Gravis Ultrasound MAX Native `DSOUND.DLL` Backend *(Planned)*
- Introduce C hardware-accelerated mixer / GF1 DRAM upload and DMA/IRQ playback backend in `SrcEmu/DSOUND/` targeting Gravis Ultrasound MAX (keeping `WINMM`/`SB16` fallback).
- Use SSE1 vectorized PCM mixing/resampling where safe and non-IRQ.

### Milestone 3 — NVIDIA GeForce2 MX Linear Framebuffer & SSE1 Blitter (`DDRAW.DLL` / `VESA32.DLL`) *(Planned)*
- Accelerate `DDRAW.DLL` surface locking, color-conversion, and `Blt`/`BltFast` paths in C using Katmai SSE1 (`movntps` / `prefetchnta` / 64-byte unrolled copies) over AGP linear framebuffer.

### Milestone 4 — 3dfx Voodoo2 Hardware 3D Acceleration (`D3D` / Glide) *(Planned)*
- Add C-based 3dfx Voodoo2 SST-2 / Glide3x Direct3D HAL/rasterizer bridge for 12MB Voodoo2 hardware.
