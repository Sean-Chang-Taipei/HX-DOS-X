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
| **Storage** | 1GB CompactFlash IDE (FreeDOS 1.4 dev/test card; migrated from faulty 8GB FAT32 CF) |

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

### Milestone 2 — Gravis Ultrasound MAX Native Audio & `DSOUND.DLL` Backend *(Complete — Verified on Real PIII 500MHz Hardware)*
- **Phase 2A (`SB16.DLL` Unified Audio HAL)**: C-based GUS MAX (GF1 + CS4231A) / GUS GF1 / SB16 fallback HAL with flat 4 KB ISR stack (`hx_irq_stub.asm`), non-64KB-crossing 32 KB DPMI DMA buffer, and async 2-step GF1 hardware DRAM DMA (`0x41`/`0x42` + 8237 DMA 7) replacing real-time-overrunning ISR PIO loops.
- **Phase 2B (`SB16.DLL` + `WINMM.DLL` Wavetable GM & MT-32 Engine)**: Hardware GF1 wavetable GM/MT-32 synthesizer supporting real Gravis 4.11 `ULTRASND.INI`/`DEFAULT.CFG`, `HX_MT32_CFG`, Roland DT1 SysEx auto-switch, and offline CM-32L `.PAT` baker (`tools/bake_mt32_pat/`).
- **Phase 2C (`DSOUND.DLL` Katmai SSE1 Mixer)**: Multi-voice software mixer (`IDirectSound`, `IDirectSoundBuffer`, `IDirectSoundNotify`, `DuplicateSoundBuffer`) with SSE1+MMX hot path (0 SSE2), `HX_NO_SSE` 386 fallback, and real-hardware CLI players (`tools/hx_players/hxmod.c`, `hxmidi.c`).

#### Future Audio Backlog — DOS Retro Game SDK & Open-Source SoundFont Licensing
- **Project Positioning**: HX-DOS-X targets **new DOS Retro Game development** as an SDK/runtime library. MT-32 / CM-32L support is strictly for legacy compatibility and testing (Roland ROMs and derived `.PAT` banks are never bundled or redistributed).
- **Planned Enhancement**: Add `HX_GM_CFG` environment override in `Src/SB16/hx_gus_pat.c` (taking priority over `ULTRADIR`) and an offline `.SF2` → GUS 8.3 `.PAT` baker (`bake_sf2_pat`, 16-bit, `<= 32 KB` per patch) for redistributable GM banks.
- **Physical Redbook CD-DA Excluded**: CD-ROM analog audio is out of scope; Retro Game SDK digital music streaming targets `DSOUND.DLL` (WAV / MOD / optional freestanding Ogg Vorbis).
- **WinMM Independent Volume APIs (Post-Milestone 4)**: Implement `midiOutSetVolume`/`midiOutGetVolume` (advertising `MIDICAPS_VOLUME` in `SrcEmu/WINMM/MIDIOUT.ASM`, wired via `SB16.DLL` to existing `hx_gus_midi_apply_master_vol()` in `Src/SB16/hx_gus_midi.c`) and `waveOutSetVolume`/`waveOutGetVolume` (advertising `WAVECAPS_VOLUME` in `SrcEmu/WINMM/WAVEOUT.ASM`, scaling GF1 PCM / CS4231 / SB16 output in `SB16.DLL`), allowing native Win95 games and `SHMUP2D` to adjust SFX and MIDI music volumes independently without manual `CC 7` scaling.
- **Candidate Open-Source SoundFont License Audit**:
  | SoundFont | Author / License | Redistributable in Retro Game SDK? | Notes & Caveats |
  | :--- | :--- | :--- | :--- |
  | **TimGM6mb** | Tim Brechbill (© 2004) / **GPL-2.0** | ⚠️ Copyleft only | Derived `.PAT` banks must also be GPL-2.0; avoid as default asset for non-GPL/commercial retro games. |
  | **GeneralUser GS** | S. Christian Collins / **License v2.0 (Custom Permissive)** | ✅ Yes (with caveat) | Explicitly permits commercial music, modifying/repackaging (incl. `.PAT` baking), and bundling in free or commercial software/games; requires attribution and no direct hotlinking to author's download files. Caveat: author notes legacy free-internet samples collected since 2000 lack a 100% formal provenance audit (zero claims reported in 25+ years). |
  | **FluidR3_GM** | Frank Wen (© 2000–2002, 2008) / **MIT License** | ✅ Yes (Recommended) | Standard permissive license allowing modification, `.PAT` baking (~141 MB `.SF2` shrinks to ~5 MB baked 8.3 `.PAT`), and commercial/closed-source game bundling with copyright notice only. |

### Milestone 3 — NVIDIA GeForce2 MX Linear Framebuffer & SSE1 Blitter (`DDDRAW.DLL` / `VESA32.DLL`) *(Complete — Verified on Real PIII 500MHz Hardware)*
See [`docs/NV11_DDRAW_SPEC.md`](NV11_DDRAW_SPEC.md) for verified register maps, locked target matrix, and real-hardware `NVPROBE` baseline.
- **Phase 3A (`DDDRAW.DLL` + `VESA32.DLL`)** *(Complete — Verified on Real PIII 500MHz Hardware)*: Katmai SSE1 blitter (`hx_ddraw_blt.c` + `HX_NO_SSE` 386 fallback) for strided copy, `ColorFill`, `SrcColorKey`/`DstColorKey`, nearest stretch, and 16↔32bpp conversion (`SYS→VRAM 96 MB/s` [1.96×], `FILL 100 MB/s` [2.00×], bit-exact `CRC32`); `BltFast` bug fix; `IDirectDrawClipper` clip lists; DX4/DX7 methods (`TestCooperativeLevel`, `RestoreAllSurfaces`, `GetDeviceIdentifier`); `vbe2int` + `SwitchToThread` 60 Hz VSync (`16,696 µs/flip`, `196,256 B/s` glitch-free GUS audio).
- **Phase 3B (`hx_nv11_2d.c`)** *(Complete — Verified on Real PIII 500MHz Hardware)*: GeForce2 MX (`10DE:0110`) PCI/MMIO 2D DMA engine, VRAM offscreen surface allocator, HW `GdiRect` fill, VRAM→VRAM `ImageBlit`, and `ScaledImage (0x77)` (`VRAM→VRAM Blit 1,405 MB/s [234×]`, `Solid Fill 2,836 MB/s [58×]`, `Stretch 1,570 MB/s [314×]`, `40/40 PCRTC[0x800] HW flips @ 16,155 µs`, `201,423 B/s` GUS audio, `FAULT=0`).
  - **Phase 3B+ (ColorKey HW & GUS Wrap-DMA Fixes)** *(Complete — Verified on Real PIII 500MHz Hardware)*: Added `NV04_CHROMA (0x57)` HW `SrcColorKey` (`133,340 sprites/s` @ `64×64×16`, 11.1× vs 386 / 6.74× vs MMX) + Katmai MMX/SSE1 `SrcColorKey` blitters (`19,773 sprites/s` SYS→SYS), and root-cause `SB16.DLL`/`DSOUND.DLL` GUS GF1 fixes (IRQ self-heal + 4-slot wrapping async ISA DMA queue eliminating the 66.8 ms PIO wrap stall). Verified with `SHMUP2D` 9/9 stages full speed (`SYS-MMX` 600 sprites @ `57.7 FPS` / `13.62 ms`, `NV11-HW` 1,000 sprites @ `58.4 FPS` / `2.76 ms`, `FAULT=0`).
- **Phase 3C — 2D A/V Integration & Stability Gate (Fixed-Mode)** *(Complete — Verified on Real PIII 500MHz Hardware)*: Single fixed display mode per run (`640×480×16`, `tools/hx_shmup2d/shmup2d.c`), eliminating mid-run uncached-VBIOS `INT 10h` mode switches. Verified 20s soak across all 4 modes: `NV11-HW PCM` (`59.0 FPS`, `1.98 ms` render, `44,326 Hz`, `771,386` HW CK ops), `SYS-SSE PCM` (`59.7 FPS`, `14.05 ms`, `44,306 Hz`), `SYS-386 PCM` (`29.8 FPS`, `20.98 ms`, `44,270 Hz`), and `NV11-HW MIDI` (`514` MIDI events + `295` SFX, `2.00 ms` render, `FAULT=0`). Fixed `DKRNL32` `SwitchToThread` `EFLAGS.IF==0` ISR/`CLI` guard (`THREAD.ASM`/`EVENT.ASM`), `SB16` `hx_gus_pat.c` 64-byte IRQ/DMA-safe `.PAT` upload & silent pre-load (`0xC0`/`0xA9`), `WINMM` `TIME.ASM` UAF & `MIDIOUT.ASM` `g_csMM` locking, and `SHMUP2D` silent display-sync settle window (`--settle`) + BGM/SFX audio balance.
- **Phase 3D (`PVIDEO` Overlay)** *(Complete — Verified on Real PIII 500MHz Hardware)*: Hardware YUV overlay (`YUY2`/`UYVY`, Katmai MMX/SSE1 `YV12`/`I420` → `YUY2` packer + integer BT.601 software fallback) wired to `IDirectDraw::GetFourCCCodes`, `SetColorKey`, `UpdateOverlay`, `SetOverlayPosition`, `GetOverlayPosition`, and double-buffered overlay `Flip`. Verified on real PIII 500MHz + GeForce2 MX (`M3D_LOG.TXT`, `VID_20261230_211419.mp4`): `NV11_ACTIVE=1 (10DE:0110)`, 4 FourCCs × 16/32bpp `PASS`, `PACK_CRC=0x80D7D131 MATCH=1`, `SSE1_PACK=1`, `300/300` HW `PVIDEO` flips (`AVG_FLIP_US=33,323 µs` / 30.0 FPS, `AVG_FILL_US=2,381 µs`, `PVIDEO_STOP_SHOW=0`, `PVIDEO_STOP_HIDE=1`, `PVIDEO_BUF=0x10`, `PVIDEO_CK=0xF81F`, `FAULT=0`), accurate BT.601 8-bar SMPTE color + 1.5× HW upscale + clean `HIDE` + glitch-free 440 Hz GUS audio.
  - *Deferred Optimization (MPEG Player)*: Keep planar `YV12`/`I420` overlay surfaces in cached system RAM (leaving `YUY2`/`UYVY` in VRAM for zero-copy `PVIDEO`) so `movntq` packs at `< 1 ms/frame` and locks 60 FPS — deferred until building the standalone MPEG player after Milestone 4.

#### Pre-Milestone 4 Hardening Gate *(Complete — Verified on Real PIII 500MHz Hardware)*
1. **`DKRNL32` Scheduler `is_not_idle` Stale `g_dwIdleTicks` Bug ([`SrcEmu/DKRNL32/THREAD.ASM`](../SrcEmu/DKRNL32/THREAD.ASM))**:
   - **Fixed & Verified**: Cleared both `g_dwIdleTicks` and `g_bCallIdle` at `is_not_idle:` so `_dispatch` never keeps injecting `myidleproc` (`_GiveupTimeSlice`) after returning from long idle / Real-Mode calls (`>= 8` BIOS ticks). Verified with `verify_build.ps1` (169/169), QEMU smoke (47/47), and real PIII 500MHz hardware.
2. **PE32 DOS MZ Stub `Invalid Opcode` When Executed Directly Without `DPMILD32.EXE`**:
   - **Fixed & Verified**: Added reusable `hx_attach_dos_stub()` in [`cmake/HxMixedBuild.cmake`](../cmake/HxMixedBuild.cmake) invoking `PEStub.exe -q -n -s <exe> DPMIST32.BIN` to replace Clang/LLD's broken zero-stack MZ header (`e_minalloc=e_maxalloc=e_ss=e_sp=0`) with HX's official 16-bit DOS stub (`e_maxalloc=0xFFFF`). Verified in QEMU (47/47: direct exec auto-loads `DPMILD32.EXE` cleanly; direct exec without loader prints `cannot find loader DPMILD32.EXE` and exits `0xF0` with zero `Invalid Opcode`) and on real PIII 500MHz hardware across all 7 staged Clang PE32 tools/tests.

### Milestone 4 — Direct3D 7 (`D3DIM700.DLL`): SW-SSE1, 3dfx Voodoo2 12MB & GeForce2 MX (`NV11 Celsius`) *(Complete — Verified on Real PIII 500MHz Hardware)*
See [`docs/D3D7_M4_SPEC.md`](D3D7_M4_SPEC.md) for the DX7 ABI audit, verified Voodoo2 `SST-2` register map, and phased verification plan.
- **Phase 4-0 (`V2PROBE.EXE`)** *(Complete — Verified on Real PIII 500MHz + Voodoo2 12MB Hardware)*: Confirmed PCI `121A:0002`, `chuckRev=4`, `chuckMfg=1` (TSMC), `fbiConfig=2`, `fbiBoardID=4`, `vgaPassPowerOn=0`, `hardcodeBar0=0`, **`DAC_TYPE=ICS5342`** (`gclk1=0x79, vclk1=0x55, vclk7=0x71`), `VGA_PASS_MATCH=1`, `IDLE_AFTER=1`.
- **Phase 4A (`D3DIM700.DLL` Core + SSE1 T&L + `SW-RGB`)** *(Complete — Verified on Real PIII 500MHz Hardware)*: Fixed `DDDRAW.DLL` DX7 ABI (`DDSURFACEDESC2` 124B, Z-buffer/texture/mipmap surfaces, lazy `QueryInterface(IID_IDirect3D7)`); built Katmai SSE1 T&L + 16/32bpp software rasterizer (`175/175` Layer 1 w/ `20/20` zero-SSE2 C `.OBJ`s, `51/51` QEMU smoke). Real-HW `M4A_LOG.TXT`: `M4A_COM_ABI=PASS`, `M4A_TNL_PARITY=PASS` (`TNL_SSE1=25,213 µs`, `TNL_386=25,075 µs`, `MAX_ERR_X10000=0`, `COLOR_DIFF=0`), bit-exact `16BPP CRC32=0x4C649A0D` & `32BPP CRC32=0xDC027101`, `60` frames @ `7.1 FPS` (`139,171 µs/frame`), `FAULT=0`.
- **Phase 4B (3dfx Voodoo2 12MB `SST-2` HAL)** *(Complete — Verified on Real PIII 500MHz + Voodoo2 12MB Hardware)*: Freestanding ICS5342 90 MHz bring-up, 256 KB CMDFIFO, HW triangle setup (Packet Type 3), dual-TMU 4 MB+4 MB texture cache + single-pass multitexturing, `640×480×16` / `800×600×16`, safe VGA pass-through restore (`fbiInit0[0]=0`), and opt-in `HX_V2_TRACE=1` step trace (`176/176` Layer 1 w/ `21/21` zero-SSE2 C `.OBJ`s, `51/51` QEMU smoke). Real-HW `M4B_LOG.TXT` (`800×600×16`): `M4B_V2_RENDER=PASS` (`trisOut=12`, `pxIn=242,240`, `zFail=18,594`, `aFail=8,700`, `pxOut=694,946`, `HOLES=0`), `M4B_LFB_PARITY=PASS` (`MEAN_DIFF=1/0/0`, `NONBG_MATCH=99%`), `M4B_BENCH_AUDIO=PASS` (**`199.6 FPS`** / `5,009 µs`, `VSYNC_AVG_US=15,547 µs`, `SWAPS=151`, `UNDERRUNS=0`), `M4B_TEARDOWN=PASS`, `M4B_TEST=PASS`.
- **Phase 4C-1 (NVIDIA GeForce2 MX `NV11 Celsius 0x1196` HAL + Dual-Card Auto-Routing)** *(Complete — Verified on Real PIII 500MHz + GeForce2 MX + Voodoo2 Hardware)*: Clean-room NV11 Celsius 3D HAL reusing Milestone 3B `PFIFO`/`PRAMIN` pushbuffer (`0x00400096` / `0x00000A00`, `0x303D` / `0x3` DMA VRAM object, `PGRAPH_DEBUG_2 = 0x2DF92AD9`, `DMA_STATE 0x0190`, Pure Celsius 3D `Clear()`, SW-RGB Z24 rounding fix, opt-in `HX_NV11_TRACE=1` 64-byte PGRAPH snapshot) verified with `177/177` Layer 1 (`22/22` zero-SSE2 C `.OBJ`s) and `51/51` QEMU smoke. Real-HW `M4C_LOG.TXT` / `M4C_800.TXT` / `M4C_1024.TXT`: `640×480×16` **`884.9 FPS`**, `800×600×16` **`573.3 FPS`**, `1024×768×32` **`147.0 FPS`** (all `MEAN_DIFF=1/0/0`, `NONBG_MATCH=99%`, `PGRAPH_INTR=0`, `0 UNDERRUNS`); Voodoo2 regression `M4B_LOG.TXT` (`800×600×16`, **`199.6 FPS`**, `99%`, `HOLES=0`, `UNDERRUNS=0`) PASS.
- **Phase 4D (`DEMO3D.EXE` Stability Gate & DX7 SDK `boids` Adaptation)** *(Complete — Verified on Real PIII 500MHz Hardware)*: Fixed `DSOUND` mixer starvation by adding `SwitchToThread()` yields in Voodoo2 `v2_flip_hook()` and SW-RGB `sw_yield_tick()`; fixed Voodoo2 `SST_FOG_ALPHA` polarity (`1.0f - v->fog`, gated off during alpha blend/test) + specular sum; fixed NV11 linear fog sign (`1.0f - v->fog` for `FOG_COEFF = {2, -1, 0}`). Verified `DEMO3D.EXE` (`D3D_V280`: **60.4 FPS**, `BGM_BYTES=3,538,944` [100.3% 44.1 kHz], `HOLES=0`; `D3D_NVMD`: **59.7 FPS**, `665` MIDI events; `D3D_NV10` `1024×768×32`: **50.2 FPS**, `3,538,944 B`; `D3D_SW64`: `1.6 FPS`, `1,703,936 B` [~92%]) and `DX7BOIDS.EXE` (`BOIDV280` / `VID_20270102_104629.mp4`: **60.4 FPS**, `HOLES=0`; `BOIDNV64` / `VID_20270102_104551.mp4`: **39.1 FPS**, `PGRAPH_INTR=0`; `BOIDNV10`: **34.8 FPS**; `BOIDSW64` / `VID_20270102_102412.mp4`: `2.6 FPS`, `FAULT=0`). `verify_build.ps1` `177/177` & QEMU smoke `51/51` PASS.

---

## 4. Post-Milestone Backlog

All deferred enhancements, DX7 SDK sample compatibility targets, hardware `Z24S8` Stencil Buffer (`NV11`), WinMM independent volume APIs, open-source SoundFont/TTF/USB pipelines, and out-of-scope decisions are consolidated in [`docs/TODO.md`](TODO.md) (scheduled after Milestones 0–4 are complete).
