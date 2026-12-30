# HX-DOS-X Milestone 3 Specification: GeForce2 MX (NV11) & `DDDRAW.DLL` / `VESA32.DLL`

This document records the **Phase 3-0** upstream source audit, **MPEG-1/MPEG-2 media acceleration** findings, and verified **NVIDIA GeForce2 MX (NV11)** register/DMA specifications for **Milestone 3** of **HX-DOS-X**.

All hardware register offsets and initialization sequences are verified directly against the MIT-licensed open-source reference driver in `C:\Coding\DOScode\refs\nvidia\xf86-video-nv\src\` (`nv_setup.c`, `nv_hw.c`, `nv_dma.h`, `nv_xaa.c`, `nv_video.c`, `nv_local.h`).

---

## 1. Target Hardware & Upstream HX Audit

### 1.1 Target Hardware Profile
| Component | Specification |
| :--- | :--- |
| **CPU** | Intel Pentium III 500MHz (Katmai — MMX + **SSE1 only, strictly NO SSE2**) |
| **Memory** | 384MB SDRAM |
| **GPU** | NVIDIA GeForce2 MX 64MB AGP (**NV11**, PCI Vendor `0x10DE`, Device IDs `0x0110` / `0x0111` / `0x0112` / `0x0113`) |
| **Display Firmware** | VBE 3.0 Linear Framebuffer (LFB) |

### 1.2 Upstream `SrcEmu/DDDRAW/` & `Src/VESA32/` Audit Findings

1. **`BltFast()` geometry bug & ignored transparency (`SrcEmu/DDDRAW/SURFACE.ASM`)**:
   - Computes `rcDst.right = dwWidth - dwX` and `rcDst.bottom = dwHeight - dwY` instead of `dwX + (srcRect.right - srcRect.left)` / `dwY + (srcRect.bottom - srcRect.top)` (actually passes width/height rather than right/bottom coordinates to `Blt()`).
   - Completely ignores `dwTrans` (`DDBLTFAST_SRCCOLORKEY` / `DDBLTFAST_DESTCOLORKEY` / `DDBLTFAST_WAIT`).
2. **`Blt()` missing core game operations (`SrcEmu/DDDRAW/SURFACE.ASM`)**:
   - Ignores `DDBLT_KEYSRC`, `DDBLT_KEYSRCOVERRIDE`, and `DDBLT_KEYDEST`.
   - Does not handle stretching (`dstRect != srcRect`) or pixel-format conversion.
   - `xmmcopy` only uses MMX `movq`/`movntq` and only activates when `width == src_pitch == dst_pitch` (full-width contiguous blits). Partial rectangles and `DDBLT_COLORFILL` fall back to scalar `rep movsd` / `rep stosd`.
3. **Offscreen VRAM surfaces blocked (`SrcEmu/DDDRAW/SURFACE.ASM`)**:
   - `?NOVIDMEMSF equ 1` forces all non-primary, non-flip surfaces into system memory, preventing hardware VRAM→VRAM blits on the 64MB GeForce2 MX.
4. **No overlay / FourCC support (`SrcEmu/DDDRAW/DDDRAW.INC`, `SURFACE.ASM`, `DDOBJECT.ASM`)**:
   - `?OVERLAYEMU equ 0`; `UpdateOverlay`, `SetOverlayPosition`, `GetOverlayPosition`, and `GetFourCCCodes` return `DDERR_UNSUPPORTED` / `E_FAIL`.
5. **CLI busy-wait VSync starves audio IRQs (`Src/VESA32/SETDISP.ASM`, `SrcEmu/DDDRAW/DDOBJECT.ASM`)**:
   - Both `SetVesaDisplayStart()` (when `?WAITINPM=1`) and `WaitForVerticalBlank()` execute `CLI` / `@noints` while polling VGA port `0x3DA` bit 3 (`0x08`) for up to **16.6 ms** (a full 60 Hz frame).
   - On real ISA hardware, blocking interrupts for 16.6 ms introduces severe jitter/starvation for Gravis UltraSound GF1 IRQ 5 and DMA servicing.
6. **Pentium III MTRR Write-Combining (WC) impact**:
   - Uncached (`UC`) CPU writes to AGP LFB typically plateau around **~25 MB/s**, whereas Write-Combining (`WC`) raises linear burst writes to **~450–600 MB/s** (~10–20× speedup).
   - Phase 3A must include a read-only MTRR diagnostic check in `TEST_M3A.EXE` (without risking HDPMI32 instability) to verify whether the BIOS or DOS memory manager already maps BAR1 as `WC`.

---

## 2. GeForce2 MX (NV11) Media Acceleration (MPEG-1 / MPEG-2)

| Capability | NV11 (GeForce2 MX) Support | Publicly Documented / DOS Usable? | Notes |
| :--- | :--- | :--- | :--- |
| **`PVIDEO` Hardware Overlay** | ✅ Yes (`BAR0 + 0x008000`) | ✅ Yes (`nv_video.c`) | Hardware YUV→RGB (BT.601/BT.709), bilinear scaling (up to ~8× downscale / arbitrary upscale), hardware colorkey, brightness/contrast/hue/saturation, tear-free double-buffered flip (`YUY2`, `UYVY`). |
| **2D `STRETCH_BLIT` (`0x77`)** | ✅ Yes (via `PFIFO`) | ✅ Yes (`nv_dma.h`, `nv_video.c`) | Hardware bilinear-filtered YUV→RGB (`YUYV`/`UYVY`) and RGB stretch blit directly into any VRAM surface (`0xE300..0xE40C`). |
| **HDVP Motion Compensation (MC)** | ⚠️ Partial (fixed-function assist) | ❌ No | Proprietary, undocumented microcode/DXVA-only interface; no public register spec in `xf86-video-nv` or `envytools`. |
| **Hardware iDCT & VLC** | ❌ No | ❌ No | Dedicated `PMPEG` (full MPEG-2 MC + iDCT) debuted on **NV17 (GeForce4 MX VPE)**, not NV10/NV11. |

### Practical Conclusion for HX-DOS-X Retro Game SDK
- On a Pentium III 500MHz (MMX + SSE1), CPU software decoding of MPEG-1 and classic game FMV codecs (Smacker, Bink, Cinepak, MPEG-1) is fast; the primary bottleneck is **YUV→RGB conversion + fullscreen scaling + LFB upload**.
- Offloading YUV→RGB and bilinear scaling to NV11 **`PVIDEO` Overlay** (with a fast SSE1/MMX `YV12`/`I420` → `YUY2` packer) or **`STRETCH_BLIT` (`0x77`)** eliminates that bottleneck and maps cleanly onto standard `IDirectDraw::GetFourCCCodes` + `IDirectDrawSurface::UpdateOverlay`.

---

## 3. NV11 Verified MMIO & 2D DMA Reference

### 3.1 PCI Discovery & DPMI Mapping
- Scan PCI configuration space (`0xCF8`/`0xCFC`) for Vendor `0x10DE` and Device IDs `0x0110`–`0x0113` (NV11 family; extendable to NV10 `0x0100`/`0x0101`/`0x0103` and NV15 `0x0150`–`0x0153`).
- Map physical BARs to linear addresses via DPMI `INT 31h, AX=0800h`:
  - **`BAR0`**: 16 MB (`0x01000000`) MMIO register aperture.
  - **`BAR1`**: Linear VRAM framebuffer; detect usable VRAM size via:
    ```c
    ram_kb = (PFB[0x020C / 4] & 0xFFF00000u) >> 10; /* capped to 256*1024 KB */
    ```

### 3.2 BAR0 MMIO Region Map (`nv_setup.c`)
| Offset (`BAR0 +`) | Subsystem | Purpose |
| :--- | :--- | :--- |
| `0x000000` | `PMC` | Master control & `PVIDEO` aliases in `xf86-video-nv` |
| `0x002000` | `PFIFO` | Command FIFO control & DMA pusher setup |
| `0x008000` | `PVIDEO` | Hardware YUV video overlay engine |
| `0x009000` | `PTIMER` | GPU timer |
| `0x0C0000` | `PVIO` | MMIO alias for VGA SEQ/GR/MISC I/O |
| `0x100000` | `PFB` | Framebuffer config, RAM size (`0x020C`), tile regions (`0x0240..`) |
| `0x101000` | `PEXTDEV` | Straps & crystal frequency (`bit 6`: 14318 vs 13500 kHz) |
| `0x400000` | `PGRAPH` | 2D/3D graphics engine & idle status (`0x0700`) |
| `0x600000` | `PCRTC0` | Display controller 0 (`0x0800` start address; `0x2800` = head 1) |
| `0x601000` | `PCIO0` | MMIO alias for VGA CRTC/ATTR I/O |
| `0x680000` | `PRAMDAC0` | RAMDAC & PLLs *(read-only/untouched under VBE coexistence)* |
| `0x681000` | `PDIO0` | MMIO alias for VGA DAC I/O |
| `0x710000` | `PRAMIN` | Instance memory (hash table & 2D context objects) |
| `0x800000` | `FIFO` | Channel 0 PIO/DMA doorbell (`PUT = 0x0010`, `GET = 0x0011` DWORD indices) |

### 3.3 `PRAMIN` 2D Context Hash & Object Table (`nv_hw.c`, `nv_xaa.c`)
For `NV_ARCH_10` (includes NV11), `xf86-video-nv` initializes 8 object handles in `PRAMIN` (DWORD offsets):

- **Hash Table (`PRAMIN[0x0000..0x000F]`)**:
  - `0x80000010 -> 0x80011201` (Surfaces 2D, `PRAMIN[0x0804]`)
  - `0x80000011 -> 0x80011202` (ROP, `PRAMIN[0x0808]`)
  - `0x80000012 -> 0x80011203` (Pattern, `PRAMIN[0x080C]`)
  - `0x80000013 -> 0x80011204` (Clip, `PRAMIN[0x0810]`)
  - `0x80000014 -> 0x80011205` (Line, `PRAMIN[0x0814]`)
  - `0x80000015 -> 0x80011206` (ImageBlit, `PRAMIN[0x0818]`)
  - `0x80000016 -> 0x80011207` (GdiRect, `PRAMIN[0x081C]`)
  - `0x80000017 -> 0x80011208` (ScaledImage, `PRAMIN[0x0820]`)
- **Object Descriptors (`PRAMIN[0x0800..0x0827]`)**:
  - `0x0800..0x0803`: DMA context (`0x00003000`, `FbMapSize - 1`, `0x00000002`, `0x00000002`)
  - `0x0804..0x0807`: Class `0x62` (`NV10_CONTEXT_SURFACES_2D`): `0x01008062`, `0`, `0x12001200`, `0`
  - `0x0808..0x080B`: Class `0x43` (`NV03_CONTEXT_ROP`): `0x01008043`, `0`, `0`, `0`
  - `0x080C..0x080F`: Class `0x44` (`NV04_CONTEXT_PATTERN`): `0x01008044`, `0x00000002`, `0`, `0`
  - `0x0810..0x0813`: Class `0x19` (`NV01_CONTEXT_CLIP_RECTANGLE`): `0x01008019`, `0`, `0`, `0`
  - `0x0814..0x0817`: Class `0x5C` (`NV04_RENDER_SOLID_LINE`): `0x0100A05C`, `0`, `0`, `0`
  - `0x0818..0x081B`: Class `0x9F` / `0x5F` (`NV12/NV04_IMAGE_BLIT`): `0x0100809F` (if VSync possible) else `0x0100805F`, `0`, `0x12001200`, `0`
  - `0x081C..0x081F`: Class `0x4A` (`NV04_GDI_RECTANGLE_TEXT`): `0x0100804A`, `0x00000002`, `0`, `0`
  - `0x0820..0x0823`: Class `0x77` (`NV04_SCALED_IMAGE_FROM_MEMORY`): `0x01018077`, `0`, `0x12001200`, `0`
  - `0x0824..0x0827`: DMA pushbuffer ctx (`0x00003002`, `0x00007FFF`, `FbUsableSize | 0x2`, `0x00000002`)

### 3.4 `PGRAPH` & `PFIFO` Init (`nv_hw.c`)
- **`PGRAPH` (`NV_ARCH_10`)**:
  - Reset: `PGRAPH[0x0080/4] = 0xFFFFFFFF; PGRAPH[0x0080/4] = 0;`
  - Enable/clear IRQs: `[0x0140/4] = 0`, `[0x0100/4] = 0xFFFFFFFF`, `[0x0144/4] = 0x10010100`, `[0x0714/4] = 0xFFFFFFFF`, `[0x0720/4] = 1`, `[0x0710/4] = (old & 0x0007FF00) | 0x00020100`.
  - Config: `[0x0084/4] = 0x00118700`, `[0x0088/4] = 0x24E00810`, `[0x008C/4] = 0x55DE0030`.
  - Mirror 32 tile DWORDs from `PFB[0x0240/4 + i]` → `PGRAPH[0x0B00/4 + i]`.
  - Surface limits: `[0x0640/4] = 0`, `[0x0644/4] = 0`, `[0x0684/4] = FbMapSize - 1`, `[0x0688/4] = FbMapSize - 1`.
  - Clip/misc: `[0x0810/4] = 0`, `[0x0608/4] = 0xFFFFFFFF`, `[0x053C/4] = 0`, `[0x0540/4] = 0`, `[0x0544/4] = 0x7FFF`, `[0x0548/4] = 0x7FFF`.
- **`PFIFO` (DWORD indices relative to `BAR0 + 0x002000`)**:
  - Disable/reset: `[0x0140]=0`, `[0x0141]=1`, `[0x0480]=0`, `[0x0494]=0`, `[0x0481]=0x100`, `[0x0490]=0`, `[0x0491]=0`, `[0x048B]=0x1209`, `[0x0400]=0`, `[0x0414]=0`.
  - Setup caches: `[0x0084]=0x03000100`, `[0x0085]=0x110`, `[0x0086]=0x112`, `[0x0143]=0xFFFF`, `[0x0496]=0xFFFF`, `[0x0050]=0`, `[0x0040]=0xFFFFFFFF`, `[0x0415]=1`, `[0x048C]=0`, `[0x04A0]=0`, `[0x0489]=0x000F0078`.
  - Enable DMA pusher: `[0x0488]=1`, `[0x0480]=1`, `[0x0494]=1`, `[0x0495]=1`, `[0x0140]=1`.

### 3.5 DMA Pushbuffer Protocol (`nv_xaa.c`, `nv_local.h`, `nv_dma.h`)
- Reserve a **32 KB (`8192` DWORDs)** pushbuffer at the top of VRAM (`FbUsableSize = FbSize - 0x8000`).
- Use `SKIPS = 8` NOOP DWORDs at the start of the pushbuffer to avoid the NV videoram jump/put race condition; wrap using jump opcode `0x20000000` (jump to `SKIPS`).
- Bind subchannels `0..7` (`0x00040000..0x0004E000` → handles `0x80000010..0x80000017`).
- Packet header: `((dword_count) << 18) | method_offset`.
- Key 2D method offsets (`nv_dma.h`):
  - **Surfaces 2D (subch 0)**: `0x0300` format (`1`=8bpp, `2`=15bpp, `4`=16bpp, `6`=24/32bpp), `0x0304` pitch (`src | (dst<<16)`), `0x0308` src offset, `0x030C` dst offset.
  - **ROP (subch 1)**: `0x2300` (`0xCC` = SRCCOPY).
  - **Solid Rect (subch 6)**: `0xC300` format, `0xC3FC` color, `0xC400 + i*8` (`(x<<16)|y`, `(w<<16)|h`).
  - **Image Blit (subch 5)**: `0xA300` src `(y<<16)|x`, `0xA304` dst `(y<<16)|x`, `0xA308` size `(h<<16)|w`.
  - **Scaled Image (subch 7)**: `0xE300` format (`4`=X8R8G8B8, `5`=YUYV, `6`=UYVY, `7`=RGB565), `0xE304` op (`3`=COPY), `0xE308..0xE31C` clip/dst/`du_dx`/`dv_dy` (12.20 fixed-point `(src<<20)/dst`), `0xE400..0xE40C` src size/pitch+filter/offset/src point.
- **Kickoff (`WRITE_PUT`)**: `outb(0x3D0, 0)` → volatile read `FbStart[0]` → `FIFO[0x0010] = dmaPut << 2`.
- **Progress (`READ_GET`)**: `FIFO[0x0011] >> 2`.
- **Wait Idle (`NVSync`)**: wait `READ_GET == dmaPut`, then wait `PGRAPH[0x0700/4] == 0`.

### 3.6 `PVIDEO` Overlay & `PCRTC` Flip Registers (`nv_video.c`, `nv_hw.c`)
- **Stop overlay**: `PMC[0x8704/4] = 1`
- **Overlay buffer registers** (`buffer = 0` or `1`, DWORD offset `+ buffer`):
  - `0x8900/4 + b`: VRAM byte offset
  - `0x8928/4 + b`: `(height << 16) | width`
  - `0x8930/4 + b`: source point `((y1 << 4) & 0xFFFF0000) | (x1 >> 12)`
  - `0x8938/4 + b`: `dsdx = (src_w << 20) / dst_w`
  - `0x8940/4 + b`: `dtdy = (src_h << 20) / dst_h`
  - `0x8948/4 + b`: destination `(dst_y1 << 16) | dst_x1`
  - `0x8950/4 + b`: destination size `(dst_h << 16) | dst_w`
  - `0x8958/4 + b`: `dstPitch | (1<<20 colorKey) | (id!=UYVY ? 1<<16 : 0) | (bt709 ? 1<<24 : 0)`
  - `0x8910/4`, `0x8914/4`: `(brightness << 16) | contrast`
  - `0x8918/4`, `0x891C/4`: `(satSine << 16) | (satCosine & 0xFFFF)`
  - `0x8B00/4`: hardware colorkey
  - Commit/flip: `PMC[0x8704/4] = 0; PMC[0x8700/4] = 1 << (buffer << 2);`
- **Display Start Address Flip**: `PCRTC[0x0800/4] = byte_offset;`

### 3.7 VBE Coexistence & Safe Teardown Contract
- **VBE BIOS exclusively owns** mode setting, mode restoration, PLL clocks, and CRTC scanout timings.
- The NV11 acceleration module **never** writes `PRAMDAC` PLL registers or CRTC timing registers.
- On `RestoreDisplayMode` and `DLL_PROCESS_DETACH`:
  1. Call `NVSync()` to drain all pending `PFIFO`/`PGRAPH` work.
  2. Disable `PVIDEO` (`PMC[0x8704/4] = 1`).
  3. Unmap/release any driver state cleanly before VBE restores the DOS text mode.

---

## 4. Phased Milestone 3 Implementation & Verification Plan

All new C modules compile via `hx_add_c_objects()` (`-m32 -march=pentium3 -msse -mno-sse2`, zero SSE2, zero CRT/`libgcc`) under CMake option `-DHX_ENABLE_DDRAW_ACCEL=ON/OFF` and runtime selector `HX_VIDEO=auto|nv11|vesa`.

### Phase 3A — Katmai SSE1 Blitter, `BltFast` Fix & Non-Blocking VSync
- Fix `BltFast()` rectangle math and `dwTrans` color-key forwarding in `SrcEmu/DDDRAW/SURFACE.ASM`.
- Remove `CLI` busy-wait during VSync polling in `Src/VESA32/SETDISP.ASM` and `SrcEmu/DDDRAW/DDOBJECT.ASM` so GUS GF1 IRQ 5 is never starved.
- Add `SrcEmu/DDDRAW/hx_ddraw_blt.c`: SSE1 (`prefetchnta` + `movntps` + `sfence`) + `HX_NO_SSE` 386 fallback handling:
  - Contiguous & strided rect copy (`BltFast`, `Blt`)
  - `DDBLT_COLORFILL` (8/16/24/32bpp)
  - `DDBLT_KEYSRC` / `DDBLT_KEYSRCOVERRIDE` transparent sprite blitting
  - Nearest/linear stretch & 16↔32bpp conversion
- **Verification**: QEMU (`-vga std`) smoke test + real Pentium III benchmark `TEST_M3A.EXE` (including read-only MTRR Write-Combining status report).

### Phase 3B — NV11 PCI/MMIO Hardware 2D Acceleration
- Add `SrcEmu/DDDRAW/hx_nv11_2d.c`:
  - PCI detection (`10DE:0110..0113`), DPMI `0800h` BAR0/BAR1 mapping, `PRAMIN`/`PGRAPH`/`PFIFO` init.
  - Enable VRAM offscreen plain surfaces (gated on active NV11 backend, preserving `?NOVIDMEMSF` safety on fallback).
  - Hardware `GdiRect` solid fill (`0xC400`), VRAM→VRAM `ImageBlit` (`0xA300`), and `ScaledImage` (`0xE300`).
  - `PCRTC[0x800/4]` page flip with VBlank sync; automatic fallback to Phase 3A when non-NV or in QEMU.
- **Verification**: Real Pentium III `TEST_M3B.EXE` comparing CPU SSE1 vs NV11 HW blit/fill throughput, checking visual correctness and clean text-mode restoration.

### Phase 3C — Fixed-Mode 2D A/V Integration & Stability Gate
- Single fixed `640×480×16` display mode per process run via CLI flags (`--mode 386|sse|nv11`, `--bgm pcm|midi|off`, `--settle <ms>`), eliminating mid-run uncached-VBIOS `INT 10h` switches.
- **Verification**: Real Pentium III 20s soak (`SHMUP2D.EXE`) combining 2-layer parallax scrolling, 3 enemy AI types, AABB collision, keyboard polling, 11-voice 44.1 kHz PCM BGM + SFX pool, and optional GUS hardware wavetable MIDI (`MT32DEMO.MID`).

### Phase 3D — NV11 `PVIDEO` Hardware YUV Overlay
- Add `PVIDEO` overlay support (`YUY2`, `UYVY`, plus SSE1/MMX `YV12`/`I420` → `YUY2` pack) wired to `IDirectDraw::GetFourCCCodes` and `IDirectDrawSurface::UpdateOverlay` / `SetOverlayPosition` / `GetOverlayPosition`.
- **Verification**: Real Pentium III `TEST_M3D.EXE` displaying animated YUV test patterns / scaling with hardware colorkey & tear-free double buffering.

---

## 5. Locked Target Resolution & Color Depth Matrix (2D & Future 3D Parity)

To avoid wasting effort on obscure modes and to align 2D (`DDDRAW`/`VESA32`) cleanly with future 3D (`GeForce2 MX` vs `Voodoo2 12MB`), Milestone 3 locks the following priority matrix:

| Resolution | 8bpp (Palette) | 16bpp (`RGB565`) | 32bpp (`X8R8G8B8`) | Future 3D Backend Rule |
| :--- | :--- | :--- | :--- | :--- |
| **`320×200` / `320×240`** | ✅ Classic retro | ✅ Classic retro | — | 2D / software / optional |
| **`640×480`** | ✅ Classic retro | ✅ Primary | ✅ High-color | **Both** Voodoo2 12MB & GeForce2 MX |
| **`800×600`** | Optional (if VBE) | ✅ Primary (max Voodoo2 3D) | ✅ High-color | Voodoo2 12MB (16bpp) / GeForce2 MX |
| **`1024×768`** | — | ✅ GeForce2 MX | ✅ GeForce2 MX | **GeForce2 MX exclusive** (Voodoo2 cannot run 1024×768) |

### Color Depth Policy
- **Primary**: **`16bpp (RGB565)`** (native Voodoo2 format, half the AGP/VRAM bandwidth of 32bpp, native NV11 2D/Overlay support) and **`32bpp (X8R8G8B8)`** (4-pixel 16-byte SSE1 alignment, GeForce2 MX high-resolution mode).
- **Classic Retro**: **`8bpp` palette-indexed** (`320×200`, `640×480`) for legacy DOS games.
- **Explicitly skipped / unsupported**: `15bpp (RGB555)` and packed `24bpp`.

---

## 6. Real-Hardware Verification & Quantitative Benchmark Methodology

Because no NV11 emulator exists, every Milestone 3 claim must be proven on real Pentium III + GeForce2 MX hardware via deterministic readback checks and RDTSC timing — never by eyeballing alone.

### 6.1 Pre-Implementation Read-Only Hardware Probe (`NVPROBE.EXE`)
Run `tools/hx_nvprobe/nvprobe.c` (`NVPROBE.EXE`) before writing Phase 3A/3B driver code. It performs **zero GPU state writes** and logs to both console and `NVPROBE.TXT`:
- CPU vendor, family/model/stepping, `MMX`/`FXSR`/`SSE1`/`SSE2`/`MTRR`, and calibrated RDTSC Hz.
- PCI scan (`0xCF8`/`0xCFC`) for all Display (`class 0x03`), NVIDIA (`10DE`), and 3dfx (`121A`) devices with `BAR0`/`BAR1`/`BAR2`/IRQ.
- Read-only NVIDIA `BAR0` snapshot (`PMC_BOOT_0`, `PFB_CSTATUS` VRAM size, `PEXTDEV_BOOT_0`, `PGRAPH_STATUS`, `PCRTC0_START`, `PVIDEO_BUFFER`).
- Full VBE 2.0/3.0 capability & locked target mode matrix audit via `VESA32.DLL`.
- Non-destructive offscreen LFB bandwidth probe (`+4 MB` offset in text mode) measuring `SYS→SYS`, `CPU→VRAM` (scalar vs SSE1 `movntps`), `VRAM→SYS`, and estimating PIII MTRR Write-Combining (`WC` vs `UC`).

### 6.2 Pixel Correctness (Gold-Reference + `CRC32` Readback)
- Every test embeds a pure scalar reference renderer and computes `CRC32` over the destination surface (including VRAM readback):
  - **Phase 3A (SSE1 vs 386)** & **Phase 3B (NV11 Fill / 1:1 `ImageBlit`)**: must be **bit-exact** (`CRC32` identical, 0 pixel mismatch). Any mismatch prints the first failing `(x, y)` coordinate with expected vs actual color.
  - **Phase 3B bilinear `ScaledImage` (`0x77`)**: verify corner colors, gradient monotonicity, and max per-channel tolerance.
  - **Phase 3D (`PVIDEO` Overlay)**: verify SSE1 `YV12→YUY2` packer `CRC32`, poll `BAR0+0x8700` to confirm HW double-buffer flip advances with VBlank, and render a magenta colorkey box with white crosshairs so overlay absence/presence is unmistakable.

### 6.3 Same-Run A / B / C RDTSC Benchmark & Hardware FIFO Proof
Using calibrated **501.1 MHz `RDTSC`**, each test compares three paths in the same run:
- **A (Baseline)**: `HX_VIDEO=vesa` + `DKRNL32=512` (pure 386 path)
- **B (SSE1)**: `HX_VIDEO=vesa` (Katmai SSE1 path)
- **C (NV11 HW)**: `HX_VIDEO=nv11` (GeForce2 MX 2D DMA engine)

Mandatory anti-fallback guard: Path C must report non-zero **`HW_BLT_OPS`** and non-zero **`FIFO READ_GET` DWORD consumption** (`== 0` => `FAIL`).

Five core metrics recorded automatically to `C:\HXTEST\M3_LOG.TXT`:
1. `VRAM → VRAM Blit` (`800×600×32bpp`, exposes ~50–100× AGP vs internal VRAM gap).
2. `Solid ColorFill` (`800×600×32bpp`).
3. `SYS → VRAM Blit` (`640×480×16bpp` & `800×600×32bpp`, exposes LFB/MTRR WC bandwidth).
4. `500 × 64×64 ColorKey Sprites / frame` (2D retro game load).
5. `120-frame VSync Flip` with concurrent GUS audio playback (frame interval mean/jitter ≈ 16.67 ms ± 0.5 ms and max audio IRQ gap).

---

## 7. Verified Real-Hardware Baseline (FreeDOS 1.4 on 1GB FAT16 CF Card)

Captured from clean `D:\HXTEST\NVPROBE.TXT` (2,948 bytes, 0 SHA256 mismatches across 8 core binaries, `D:` `Healthy`) on the dedicated **1GB FAT16 CF card** booted under **FreeDOS 1.4**:

### 7.1 CPU & PCI Topology
- **CPU**: `GenuineIntel` Pentium III 500MHz Katmai (`Sig=0x00000673`, `Family=6, Model=7, Step=3`), `MMX=1, FXSR=1, SSE1=1, SSE2=0, MTRR=1`, `QPF=501,134,880 Hz`.
- **PCI `1:0.0` (2D / AGP GPU)**: NVIDIA GeForce2 MX (**NV11 Rev B2**), `VID:DID=0x10DE:0x0110`, `Cls=0x03:0x00`, `Cmd=0x0007`, `IRQ=11`, `BAR0=0xEC000000` (MMIO), `BAR1=0xE0000008` (LFB).
  - `PMC_BOOT_0 = 0x011000B2`
  - `PFB_CSTATUS = 0x04000000` (**64 MB VRAM**)
  - `PEXTDEV_BOOT0 = 0x800045C3` (**crystal = 14318 kHz**)
  - `PGRAPH_STATUS = 0x04000000`, `PCRTC0_START = 0x00000000`, `PVIDEO_BUFFER = 0x0005012C`
- **PCI `0:9.0` (3D GPU)**: 3dfx Voodoo2 12MB (`SST-2`), `VID:DID=0x121A:0x0002`, `Rev=0x02`, `Cls=0x04:0x00`, `Cmd=0x0002`, `BAR0=0xEE000008`.

### 7.2 VBE 3.0 & Locked Target Matrix Verification
- `VBE_VER=3.0`, `OEM='NVidia'`, `VRAM=64 MB (65536 KB)`, `Caps=0x00000001`.
- `TOTAL_GFX_MODES=28`, `TOTAL_LFB_MODES=25` (only `8`/`16`/`32bpp` present; zero `15`/`24bpp`).
- Pixel layouts: `16bpp = RGB565` (`5/6/5 pos 11/5/0`), `32bpp = XRGB8888` (`8/8/8 pos 16/8/0`).
- **12 / 12 locked target matrix modes verified `OK` with `LFB=YES`**:
  - `320×200`: `8bpp` (`0x0130`), `16bpp` (`0x010E`)
  - `320×240`: `8bpp` (`0x0134`), `16bpp` (`0x0135`)
  - `640×480`: `8bpp` (`0x0101`), `16bpp` (`0x0111`), `32bpp` (`0x0112`)
  - `800×600`: `8bpp` (`0x0103`), `16bpp` (`0x0114`), `32bpp` (`0x0115`)
  - `1024×768`: `16bpp` (`0x0117`), `32bpp` (`0x0118`)

### 7.3 LFB Bandwidth Baseline (`+4 MB` Offscreen Probe)
| Transfer Path | Scalar Baseline | Katmai SSE1 | Ratio / Notes |
| :--- | :---: | :---: | :--- |
| **`SYS → SYS`** | `126 MB/s` | `211 MB/s` | **1.67×** |
| **`CPU → VRAM`** | `47 MB/s` | `88 MB/s` | **1.87×** (`verify_mismatch=0`, `MTRR_WC_ESTIMATE=LOW/PARTIAL`) |
| **`VRAM → SYS` read** | `6 MB/s` | — | Confirms Phase 3B NV11 HW `ImageBlit` potential (>100× vs CPU readback) |

---

## 8. Verified Real-Hardware Phase 3A Results (Pentium III 500MHz + GeForce2 MX + GUS)

Captured from clean `D:\HXTEST\M3A_LOG.TXT` and real-hardware video `VID_20261229_202811.mp4` (`ExitCode=0`, clean text-mode restoration):
- **Correctness**: `M3A_API=PASS`, `M3A_CRC_386=PASS`, `M3A_CRC_SSE1=PASS`, `M3A_VSYNC_AUDIO=PASS`, `M3A_TEST=PASS` (bit-exact `CRC32` across 8/16/32bpp, `BltFast`, `ColorFill`, ColorKey/Override/`DstColorKey`, multi-rect Clipper, nearest stretch, `16↔32bpp`, overlap scroll, and primary VRAM readback).
- **A/B Throughput Benchmarks (`386` vs `Katmai SSE1`)**:
  | Operation | 386 Baseline | Katmai SSE1 | Speedup |
  | :--- | :---: | :---: | :---: |
  | `SYS → VRAM 640×480×16` | `49 MB/s` | **`96 MB/s`** | **1.96×** |
  | `SYS → VRAM 800×600×32` | `48 MB/s` | **`93 MB/s`** | **1.94×** |
  | `FILL 800×600×32` | `50 MB/s` | **`100 MB/s`** | **2.00×** |
  | `CKEY 64×64×16` | `3028 sprites/s` | `3027 sprites/s` | 1.00× |
- **VSync + GUS Audio Concurrency Fix**:
  - Root causes found on real hardware: (1) VBE 3.0 `AX=4F07h BL=02h` blocked inside Real Mode until VBlank #1 before `?WAITINPM` waited for VBlank #2 (`34,160 µs` / 29.3 Hz); (2) tight `0x3DA` polling starved `WINMM` → `DSOUND` Ring-3 threads (`~58,600 B/s`).
  - Fix (`?NOVESA30 equ 1` in `Src/VESA32/SETDISP.ASM` + `SwitchToThread` inside `WaitForVerticalBlank` in `SrcEmu/DDDRAW/DDOBJECT.ASM` + `DDFLIP_NOVSYNC` deferral in `SURFACE.ASM`):
    - **`AVG_FLIP_US`**: `34,160 µs` (29.3 Hz) → **`16,696 µs` (59.9 Hz, 0 dropped frames across 50 VBlanks)**
    - **`AUDIO_BPS`**: `~58,600 B/s` (stuttering) → **`196,256 B/s`** (clean continuous 440 Hz tone verified in video, 0 dropouts)

---

## 9. Verified Real-Hardware Phase 3B Results (Pentium III 500MHz + GeForce2 MX NV11)

Captured from clean `D:\HXTEST\M3B_LOG.TXT` on real Pentium III 500MHz Katmai + NVIDIA GeForce2 MX 64MB (`NV11`, `10DE:0110`) + Gravis UltraSound (`ExitCode=0`, clean text-mode restoration):

- **Device Discovery**: `DDID desc=HX-DOS-X DirectDraw (NVIDIA NV11 2D HW)`, `NV11_PRESENT=1`, `NV11_ACTIVE=1`, `VID:DID=0x000010DE:0x00000110`, `VRAM_MB=64`.
- **Hardware Execution Proof**: `M3B_HW_PROOF=PASS` (`FILL=3`, `BLIT=2`, `STRETCH=2`, `FIFO_DW=85`, `GET=130 == PUT=130`, `FAULT=0`).
- **Correctness**:
  - `M3B_CRC=PASS`: bit-exact `CRC32` for VRAM `ColorFill`, 1:1 `ImageBlit`, overlapping scroll, and 2-rect Clipper.
  - `M3B_STRETCH=PASS`: `ScaledImage (0x77)` upscale & downscale corner/gradient verification passed.
  - `M3B_TEST=PASS`.
- **MMIO VSync Flip + GUS Audio Concurrency**:
  - `M3B_VSYNC_AUDIO=PASS`: `VSYNC_FLIPS=40`, `HW_FLIPS=40` (direct `PCRTC[0x800]` MMIO flips), `AVG_FLIP_US=16,155 µs` (~61.9 Hz), `AUDIO_DELTA=131,072`, `AUDIO_BPS=201,423 B/s` (glitch-free continuous audio).
- **Same-Run A / B / C Throughput Benchmarks (`800×600×32bpp`)**:
  | Operation | A: 386 Baseline | B: Katmai SSE1 | C: NV11 2D HW | Speedup (HW vs 386 / SSE1) |
  | :--- | :---: | :---: | :---: | :---: |
  | `VRAM → VRAM Blit` | `6 MB/s` | `10 MB/s` | **`1,405 MB/s`** | **234×** / **140×** |
  | `VRAM Solid Fill` | `49 MB/s` | `99 MB/s` | **`2,836 MB/s`** | **58×** / **28.6×** |
  | `VRAM → VRAM Stretch` (`256×256→800×600×32`) | `5 MB/s` | `5 MB/s` | **`1,570 MB/s`** | **314×** / **314×** |
  - Benchmark FIFO stress: `NV11_BENCH_FIFO_DWORDS=4490`, `FILL_OPS=256`, `BLIT_OPS=256`, `STRETCH_OPS=128`, `FAULT=0`.

### 9.1 Phase 3B+ Hardware ColorKey (`NV04_CHROMA 0x57`) & `SHMUP2D` Real-Hardware Results

Captured from clean `D:\HXTEST\M3B_LOG.TXT` and `D:\HXTEST\SHMUP_LO.TXT` on real Pentium III 500MHz Katmai + NVIDIA GeForce2 MX 64MB (`NV11`, `10DE:0110`) + Gravis UltraSound after applying the `SB16.DLL`/`DSOUND.DLL` GF1 IRQ self-heal and 4-slot wrapping async ISA DMA queue fixes:

- **`M3B_LOG.TXT` Verification**:
  - `M3B_HW_PROOF=PASS`, `M3B_HW_CK_PROOF=PASS`, `M3B_CRC=PASS`, `M3B_STRETCH=PASS`, `M3B_CK_CRC=PASS`, `M3B_VSYNC_AUDIO=PASS`, `M3B_TEST=PASS` (`FILL=3`, `BLIT=2`, `CK_BLIT=2`, `STRETCH=2`, `FIFO_DW=119`, `GET=162 == PUT=162`, `FAULT=0`).
  - `VSYNC_FLIPS=40`, `HW_FLIPS=40`, `AVG_FLIP_US=16,575 µs`, `AUDIO_DELTA=131,072`, `AUDIO_BPS=196,375 B/s`.
  - **`64×64×16` ColorKey Sprite Throughput**:
    | Path | Throughput | Speedup vs 386 / MMX |
    | :--- | :---: | :---: |
    | `386 SYS→SYS` | `12,013 sprites/s` | 1.00× |
    | `Katmai MMX SYS→SYS` | `19,773 sprites/s` | **1.65×** |
    | `MMX+pmovmskb SYS→VRAM` | `4,939 sprites/s` | (vs `4,396` 386) |
    | **`NV11 HW VRAM→VRAM` (`0x57`)** | **`133,340 sprites/s`** (`8,000/8,000 ck_ops`, `FAULT=0`) | **11.1×** / **6.74×** |

- **`SHMUP_LO.TXT` Real-Hardware Results (`640×480×16bpp`, 120 frames/stage, concurrent 44.1 kHz GUS audio)**:
  - `SHMUP_QPF=501,147,600 Hz`, `SHMUP_AUDIO=1`, `SHMUP2D_BENCH=PASS`, **9 / 9 stages full speed, 0 `+67 ms` PIO wrap spikes, `FAULT=0`**:
    | Mode | Sprites | `AVG_FPS` | `AVG_RENDER` | `P99_RENDER` | `MAX_FPS_EST` | `NV11_CK_OPS` |
    | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
    | `SYS-386` | 100 | `29.4` | `19.10 ms` | `20.62 ms` | `52` | `0` |
    | `SYS-386` | 300 | `29.8` | `20.65 ms` | `22.03 ms` | `48` | `0` |
    | `SYS-MMX` | 100 | **`59.1`** | `10.65 ms` | `11.30 ms` | `93` | `0` |
    | `SYS-MMX` | 300 | **`58.6`** | `11.96 ms` | `12.76 ms` | `83` | `0` |
    | `SYS-MMX` | 600 | **`57.7`** | `13.62 ms` | `14.43 ms` | `73` | `0` |
    | `NV11-HW` | 100 | **`58.9`** | **`0.99 ms`** | `1.13 ms` | `1,012` | `12,000` |
    | `NV11-HW` | 300 | **`58.9`** | **`1.17 ms`** | `1.33 ms` | `856` | `36,000` |
    | `NV11-HW` | 600 | **`59.3`** | **`1.82 ms`** | `2.02 ms` | `550` | `72,000` |
    | `NV11-HW` | 1000 | **`58.4`** | **`2.76 ms`** | `2.97 ms` | `361` | `120,000` |

### 9.2 Phase 3C Fixed-Mode 2D A/V Stability Gate Real-Hardware Results

Captured from clean `D:\HXTEST\C3_*.TXT` on real Pentium III 500MHz Katmai + NVIDIA GeForce2 MX 64MB (`NV11`, `10DE:0110`) + Gravis UltraSound (`640×480×16`, 20s soak, zero mid-run `INT 10h`):

| Log | Mode & Load | `AVG_FPS` | `AI+INP` (Avg / P99) | `RENDER` (Avg / P99) | `PEAK_VOICES` (Shot / Hit / Exp) | `AUDIO_HZ_EST` / `MIDI` | Result |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| `C3_NV.TXT` | `NV11-HW` + `PCM`, 600 sprites | **`59.0`** | `77 / 111 µs` | **`1.98 / 2.63 ms`** | `8` (197 / 101 / 71) | **`44,326 Hz`** | **PASS** (`771,386` CK ops, `FAULT=0`) |
| `C3_SSE.TXT` | `SYS-SSE` + `PCM`, 600 sprites | **`59.7`** | `135 / 163 µs` | `14.05 / 15.19 ms` | `8` (200 / 103 / 71) | **`44,306 Hz`** | **PASS** (`FAULT=0`) |
| `C3_386.TXT` | `SYS-386` + `PCM`, 300 sprites | **`29.8`** | `142 / 181 µs` | `20.98 / 22.55 ms` | `7` (100 / 56 / 52) | **`44,270 Hz`** | **PASS** (`FAULT=0`) |
| `C3_MD.TXT` | `NV11-HW` + `MIDI`, 600 sprites | `46.2`* | `4819 / 1395 µs` | **`2.00 / 2.63 ms`** | `7` (155 / 83 / 57) | **`514` MIDI events** | **PASS** (`605,572` CK ops, `FAULT=0`) |

*\*Opening 3.83s stall in `C3_MD.TXT` came from on-demand CF `.PAT` loading during first Note On; resolved in the same milestone by adding silent pre-load (`hx_gus_pat_preload()` via `0xC0`/`0xA9`) plus a silent `--settle` display-sync window prior to audio playback.*

- **Root-Cause Concurrency & Audio Balance Fixes**:
  - `DKRNL32` (`THREAD.ASM`/`EVENT.ASM`): guard `SwitchToThread()` against `EFLAGS.IF == 0` so hardware ISRs / `CLI` critical sections never switch threads before `EOI`/`IRETD`.
  - `SB16` (`hx_gus_pat.c`/`hx_gus_midi.c`/`hx_gus_mt32.c`): 64-byte DMA/IRQ-safe `.PAT` upload bursts, `CLI`-protected slot refcount/LRU eviction, and silent pre-loading via `0xC0` / Ch 10 `0xA0`.
  - `WINMM` (`TIME.ASM`/`MIDIOUT.ASM`): preserve `TIMEOBJ.fuEvent` across `lpProc` (eliminates UAF), serialize `_midithreadproc` with `g_csMM`, and drain short SysEx (`<= 64 B`) synchronously without spawning periodic timers.
  - `SHMUP2D` (`tools/hx_shmup2d/shmup2d.c`): `-11 dB` PCM BGM headroom, narrowed `±1600` stereo pan, boosted SFX levels, silent `--settle` window after Frame 0 `Flip()`, and SMF `.PAT` pre-scan (`PRELOAD_MS=498`, QEMU `MAX_FRAME_US` `449 ms → 29.6 ms`, `DROPPED_22MS=0`).

### 9.3 Phase 3D NV11 `PVIDEO` Hardware YUV Overlay Real-Hardware Results

Captured from clean `D:\HXTEST\M3D_LOG.TXT` and real-hardware video `VID_20261230_211419.mp4` on Pentium III 500MHz Katmai + NVIDIA GeForce2 MX 64MB (`NV11`, `10DE:0110`) + Gravis UltraSound (`640×480×16`, `--settle 3000 --frames 300`, clean text-mode restoration):

- **Implementation Files**:
  - `Include/DDRAW.INC`, `Include/hxdosx/ddraw_blt.h`, `Include/hxdosx/nv11_2d.h`, `Include/hxdosx/nv11_overlay.h`
  - `SrcEmu/DDDRAW/hx_nv11_overlay.c` (FourCC discovery, Katmai MMX/SSE1 `movntq`/`sfence` + `HX_NO_SSE` 386 `YV12`/`I420 → YUY2` packer, double-buffered 64-byte-aligned VRAM staging, NV11 `PVIDEO` register programming matching `xf86-video-nv` `nv_video.c:183-216, 480-555`, integer BT.601 studio-swing YUV→RGB565/XRGB8888 software fallback)
  - `SrcEmu/DDDRAW/hx_nv11_2d.c` (`PVIDEO_STOP`/`INTR_EN`/`OFFSET_0..1`/`LIMIT_0..1` init in `nv11_hw_start()` matching `nv_hw.c:1433-1438` without touching `PRAMDAC`/CRTC; `ScaledImage (0x77)` `YUY2`/`UYVY` support)
  - `SrcEmu/DDDRAW/hx_ddraw_blt.c`, `SrcEmu/DDDRAW/DDOBJECT.ASM`, `SrcEmu/DDDRAW/SURFACE.ASM`, `SrcEmu/DDDRAW/DDDRAW.INC`, `SrcEmu/DDDRAW/CMakeLists.txt`
- **Real-Hardware Verification (`M3D_LOG.TXT` & `VID_20261230_211419.mp4`)**:
  - `M3D_API=PASS`: `FOURCC_COUNT=4`, `CAPS=0xA4406B40` (`YUY2`, `UYVY`, `YV12`, `I420`)
  - `M3D_YUV_BLT=PASS`: `YUY2`, `UYVY`, `YV12`, `I420` × `16b` / `32b` all `PASS`
  - `NV11_ACTIVE=1`, `VID:DID=0x000010DE:0x00000110`, `SSE1_PACK=1`, `PACK_CRC=0x80D7D131 MATCH=1` (`M3D_PACK_CRC=PASS`)
  - `OVL_FLIPS=300`, `AVG_FLIP_US=33,323 µs` (30.0 FPS), `AVG_FILL_US=2,381 µs`, `OVL_OPS=3`, `YUV_BLITS=10`
  - `PVIDEO_STOP_SHOW=0`, `PVIDEO_STOP_HIDE=1`, `PVIDEO_BUF=0x00000010`, `PVIDEO_CK=0x0000F81F`, `FAULT=0`
  - `M3D_HW_OVL_PROOF=PASS`, `M3D_OVL_SHOW_FLIP_HIDE=PASS`, `M3D_TEST=PASS`
  - Visual & audio confirmed in `VID_20261230_211419.mp4`: accurate 8-bar SMPTE BT.601 colors, smooth 1.5× HW upscale (`320×240 → 480×360`), instant clean `HIDE` revealing magenta (`0xF81F`) colorkey box + white crosshairs, clean text-mode exit, and glitch-free 440 Hz GUS audio.
- **Deferred Optimization (Future MPEG Player)**:
  - Keep planar `YV12`/`I420` overlay surfaces in cached system memory (leaving `YUY2`/`UYVY` in VRAM for zero-copy `PVIDEO`) so MMX/SSE1 `movntq` avoids uncached AGP VRAM reads (~15 ms/frame → `< 1 ms/frame`), locking 60 FPS (`~16.7 ms`). Deferred until implementing the standalone MPEG1/MPEG2 player after Milestone 4.

