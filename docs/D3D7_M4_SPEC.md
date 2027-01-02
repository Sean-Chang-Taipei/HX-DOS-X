# HX-DOS-X Milestone 4 Specification: Direct3D 7 (`D3DIM700.DLL`), 3dfx Voodoo2 12MB (`SST-2`) & GeForce2 MX (`NV11 Celsius`)

This document records the **Phase 4-0** upstream DX7 ABI audit, modular three-backend Direct3D 7 architecture, verified **3dfx Voodoo2 (`SST-2` / `CVG`)** PCI & MMIO register reference, and phased real-hardware verification plan for **Milestone 4** of **HX-DOS-X**.

All Voodoo2 (`SST-2`) register offsets, `initEnable` bits, CMDFIFO packets, and hardware caveats are verified directly against the official **Voodoo2 Graphics Specification Revision 1.16 (Dec 1, 1999)** at `C:\Coding\DOScode\refs\voodoo2\Voodoo2_Spec_r1.16_199912.pdf`, alongside the open-source 3dfx Glide 3x reference tree in `C:\Coding\DOScode\refs\voodoo2\glide\glide3x\cvg\` (`incsrc/cvgregs.h`, `incsrc/cvgdefs.h`, `init/sst1init.h`, `init/sst1init.c`, `init/dac.c`, `init/info.c`, `init/util.c`).

---

## 1. Target Hardware & Upstream `DDDRAW.DLL` DX7 ABI Audit

### 1.1 Target Hardware Profile
| Component | Specification |
| :--- | :--- |
| **CPU** | Intel Pentium III 500MHz Katmai (MMX + **SSE1 only, strictly NO SSE2**) |
| **Memory** | 384MB SDRAM |
| **2D / AGP GPU** | NVIDIA GeForce2 MX 64MB AGP (**NV11 Rev B2**, `10DE:0110`, `BAR0=0xEC000000`, `BAR1=0xE0000008`) |
| **3D GPU** | 3dfx Voodoo2 12MB (**SST-2 / CVG**, `121A:0002`, `Rev=0x02`, `BAR0=0xEE000008`, VGA pass-through cable connected) |
| **Audio** | Gravis UltraSound GF1 (`ULTRASND=240,7,7,5,5`) |
| **Storage** | 1GB FAT16 CF Card (FreeDOS 1.4 dev/test card) |

### 1.2 Upstream `SrcEmu/DDDRAW/` & `Include/DDRAW.INC` Audit Findings

1. **`DDSURFACEDESC2` struct size mismatch ([`Include/DDRAW.INC`](../Include/DDRAW.INC))**:
   - Currently defined as **112 bytes** (`DDSURFACEDESC` 108B + `dwTextureStage` 4B).
   - Standard Win32 DirectX 7 `DDSURFACEDESC2` is **124 bytes** (replaces the 4-byte `DDSCAPS` tail with 16-byte `DDSCAPS2` + 4-byte `dwTextureStage`).
   - Phase 4A must fix `DDSURFACEDESC2` to 124 bytes while keeping backwards compatibility with 108-byte `DDSURFACEDESC` callers.
2. **`IDirectDraw7::QueryInterface(IID_IDirect3D7)` missing ([`SrcEmu/DDDRAW/DDOBJECT.ASM`](../SrcEmu/DDDRAW/DDOBJECT.ASM))**:
   - Currently only recognizes `IID_IDirectDraw`, `IID_IDirectDraw2`, `IID_IDirectDraw4`, and `IID_IDirectDraw7`.
   - Phase 4A must lazily `LoadLibrary("D3DIM700.DLL")`, resolve `HxD3D7Create`, and delegate `IID_IDirect3D7` creation cleanly without adding 3D overhead to 2D-only apps.
3. **Missing 3D surface types ([`SrcEmu/DDDRAW/SURFACE.ASM`](../SrcEmu/DDDRAW/SURFACE.ASM))**:
   - Needs support for `DDSCAPS_3DDEVICE`, `DDSCAPS_ZBUFFER` (`Z16` / `Z24S8` and `AddAttachedSurface` onto a BackBuffer), `DDSCAPS_TEXTURE` + `DDSCAPS_MIPMAP` (`RGB565`, `ARGB1555`, `ARGB4444`, `ARGB8888`, `P8`), and a `Flip()` hook when Voodoo2 owns scanout.
4. **NVIDIA 3D reference status**:
   - `C:\Coding\DOScode\refs\nvidia\xf86-video-nv` covers 2D and `PVIDEO` only (no 3D Celsius registers).
   - Before starting Phase 4C, pull MIT-licensed `envytools` (`nv10_3d.xml`) and Mesa `nouveau_vieux` (`nv10_*.c`) references into `C:\Coding\DOScode\refs\nvidia\`.

---

## 2. Modular `D3DIM700.DLL` Architecture & Backend Routing

Mirroring native Win98/DX7, HX-DOS-X introduces a dedicated freestanding DLL (`SrcEmu/D3DIM700/` → `D3DIM700.DLL`), compiled via `hx_add_c_objects()` (`-m32 -march=pentium3 -msse -mno-sse2`, **ZERO SSE2, ZERO CRT/`libgcc`**).

`IDirect3D7::EnumDevices` exposes three devices, with runtime override `HX_D3D=auto|voodoo2|nv11|sw`:

| D3D7 Device GUID | Backend | Geometry T&L | Supported Resolution / Depth | Role |
| :--- | :--- | :--- | :--- | :--- |
| **`IID_IDirect3DRGBDevice`** | **Katmai SSE1 SW Rasterizer** | CPU SSE1 | `640×480` / `800×600` / `1024×768` (16/32bpp) | QEMU automated CI + real-HW pixel **Gold Reference** |
| **`IID_IDirect3DHALDevice`** | **3dfx Voodoo2 12MB (`SST-2`)** | CPU SSE1 | **`640×480×16`**, **`800×600×16`** | Classic 3dfx HW raster + dual TMU single-pass multitexture + 16-bit Z/W-buffer |
| **`IID_IDirect3DTnLHalDevice`** | **GeForce2 MX (`NV11 Celsius`)** | **GPU HW T&L** | `640×480` / `800×600` / **`1024×768`** (16/32bpp) | Forced backend for `1024×768` or `32bpp`, HW T&L, no VGA pass-through switch |

### Routing Rules
- Single-card Voodoo2 12MB cannot display `1024×768` or `32bpp`; any `1024×768` or `32bpp` D3D7 mode automatically routes to **GeForce2 MX (`NV11`)** (or `SW-SSE1` if NV11 is absent).
- `640×480×16` and `800×600×16` support both Voodoo2 (`HAL`) and GeForce2 MX (`TnLHal`), selectable by GUID or `HX_D3D`.

### Direct3D 7 Scope
- **Interfaces**: `IDirect3D7`, `IDirect3DDevice7`, `IDirect3DVertexBuffer7`.
- **Pipeline Features**: FVF (`XYZ`, `XYZRHW`, `NORMAL`, `DIFFUSE`, `SPECULAR`, `TEX1..2`), World/View/Proj matrices, directional/point/ambient lighting, 6-plane homogeneous frustum clipping, backface culling, 16/24-bit Z/W-buffer, Gouraud shading, perspective-correct texturing, 2-stage multitexture, mipmaps, alpha blend / alpha test / colorkey, fog.
- **Deferred (post-Milestone 4)**: CubeMaps, BumpEnvMap, vertex blending (skinning), full StateBlock recording.

---

## 3. Verified 3dfx Voodoo2 (`SST-2` / `CVG`) PCI & MMIO Reference

### 3.1 PCI Config Space (`121A:0002`, `0xCF8`/`0xCFC`)
| Offset | Register | Key Bits |
| :--- | :--- | :--- |
| `0x10` | `BAR0` (`memBaseAddr`) | 16 MB aperture (`0x01000000`), masked with `0xFFFFFFF0` |
| `0x40` | `initEnable` | `bit 0` = `SST_INITWR_EN`, `bit 1` = `SST_PCI_FIFOWR_EN`, `bit 2` = `SST_FBIINIT23_REMAP`, `bit 11` = `SST_SCANLINE_SLI_SLV`, `bits 15:12` = `CHUCK_REV`, `bits 19:16` = `CHUCK_MFG` |
| `0x44` | `busSnoop0` | Default `0x0` |
| `0x48` | `busSnoop1` | Default `0x0` |
| `0x4C` | `cfgStatus` | PCI configuration status |

### 3.2 `BAR0` MMIO Offsets (`cvgregs.h`)
| Offset (`BAR0 +`) | Register / Region | Purpose |
| :--- | :--- | :--- |
| `0x000000` | `status` | Chip/FIFO/retrace/busy status (read-only) |
| `0x00014C..0x00015C` | `stats` | `fbiPixelsIn`, `fbiChromaFail`, `fbiZfuncFail`, `fbiAfuncFail`, `fbiPixelsOut` |
| `0x0001E0..0x0001F8` | `cmdFifo*` | `cmdFifoBase`, `Bump`, `ReadPtr`, `Amin`, `Amax`, `Depth`, `Holes` |
| `0x000200` | `fbiInit4` | PCI read WS, LFB read-ahead, memory FIFO config |
| `0x000208` | `backPorch` | Video H/V back porch |
| `0x00020C` | `videoDimensions` | Active video X/Y dimensions |
| `0x000210..0x00021C` | `fbiInit0..fbiInit3` | Reset/VGA pass-through (`fbiInit0[0]`), video/clock (`fbiInit1`), DRAM/swap (`fbiInit2`; remapped to `SST_DAC_RD_DATA` when `initEnable[2]=1`), FBI mem type/alt map (`fbiInit3`) |
| `0x000220..0x000224` | `hSync`, `vSync` | Video sync timing |
| `0x00022C` | `dacData` | External RAMDAC write/read (`bits 7:0` data, `bits 10:8` addr, `bit 11` RD) |
| `0x000244..0x00024C` | `fbiInit5..fbiInit7` | Board ID, SLI detect pin, `VGA_PASS_N`, `CMDFIFO_EN` (`fbiInit7[8]`) |
| `0x000258` | `fbiSwapHistory` | Buffer swap history |
| `0x00025C` | `fbiTrianglesOut` | Hardware triangles rendered counter |
| `0x000260..0x0002A4` | `sSetupMode..sBeginTriCMD` | Hardware triangle setup registers (SST-2) |
| `0x400000` | `LFB` aperture | Linear framebuffer (front/back/aux read/write) |
| `0x800000` | `TEX` aperture | Texture memory aperture (TMU0/TMU1/TMU2) |

### 3.3 Katmai Memory Fence & Safe RAMDAC Detection
- **P6 Fence (`P6FENCE`)**: Use `xchg eax, [fence_var]` (strictly no SSE2 `mfence`/`lfence`).
- **Safe RAMDAC Probe (`dac.c`)**: Run **only** when `fbiInit0[0] == vgaPassPowerOn` and `status.fbiBusy == 0`. Confirmed on real hardware, in Voodoo2 Spec r1.16 p.67/p.70 (`fbiInit3[11]` = `VGA_PASS reset value` strapped from `fb_addr_a[4]`), and in `sst1init.c:396`: **`fbiInit0[0] == 0`** (`vgaPassPowerOn=0`, `vgaPassthruEnable=0x0`) keeps VGA pass-through active so the monitor stays on GeForce2 MX, whereas **`fbiInit0[0] == 1`** (`SST_EN_VGA_PASSTHRU`, `vgaPassthruDisable=1`) switches monitor output to Voodoo2. Temporarily assert `SST_VIDEO_RESET` (`fbiInit1[8]`), clear `SST_EN_DRAM_REFRESH` (`fbiInit2[22]`), set PCI `initEnable = SST_INITWR_EN | SST_FBIINIT23_REMAP`, probe ICS5342 (`gclk1=0x79, vclk1=0x55, vclk7=0x71`), ATT20C409 (`mir=0x84, dir=0x09`), and TI TVP3409 (`mir=0x97, dir=0x09`), disable indexed addressing, and restore `fbiInit1`, `fbiInit2`, and PCI `initEnable` verbatim. Never modify `fbiInit0`.

### 3.4 Official Datasheet Hardware Rules & Caveats (Spec r1.16)
1. **`fbiInit3` Bit 11 vs Bit 12 (Spec p.70)**: `fbiInit3[11]` is **`VGA_PASS reset value`** (`fb_addr_a[4]`, read-only); `fbiInit3[12]` is **`Hardcode PCI base address 0x10000000`** (`fb_addr_a[5]`). Note that Glide `sst1init.h` mislabels `SST_FBI_VGA_PASS_POWERON` as `BIT(12)`. On our card `fbiInit3 = 0x001E4200`, so **both** bit 11 and bit 12 are `0`.
2. **Single-Cycle PCI Writes & Zero 8-Bit Accesses (Spec p.67–75, 128)**: All writes to `fbiInit0..7` and `cmdFifo*` must be single-cycle (non-burst) with `P6FENCE` (`xchg`) between writes. Zero 8-bit accesses are allowed anywhere in `BAR0`: registers and texture memory require **32-bit** accesses only; LFB allows **16-bit or 32-bit** accesses.
3. **CMDFIFO Address Map & Packets (Spec p.73, 121–127)**: `fbiInit7[8]=1` (`CMDFIFO_EN`) is mutually exclusive with `fbiInit0[13]` (legacy memory FIFO). When enabled, `0x0000000..0x01FFFFF` accepts only direct init/video/DAC/`intrCtrl`/`cmdFifo*` writes (other register writes are silently dropped). All 3D/setup/texture writes go through `0x0200000..0x03FFFFF` using:
   - **Packet Type 0**: `NOP` / `JSR` / `RET` / `JMP LOCAL` / `JMP AGP`
   - **Packet Type 1**: Consecutive/same-address register write (up to 65,536 words)
   - **Packet Type 3**: Hardware triangle setup (independent / strip / fan, packed `sARGB`, Z, `Wb`, dual-TMU `W0/S0/T0/W1/S1/T1`)
   - **Packet Type 4**: Masked register write (up to 14-bit mask)
   - **Packet Type 5**: Ordered bulk LFB / texture-port upload
4. **4 MB TMU 2-Bank DRAM Boundary Rule (Spec p.116–119)**: On 4 MB TMUs (2 × 2 MB banks, 8 DRAMs), a single texture **must not span the 2 MB (`0x200000`) boundary** because each bank has its own RAS. `texbaseaddr` is specified in **8-byte units** pointing to virtual LOD 0 (`256×*`). Texture memory is write-only (reads return undefined data).
5. **LFB Readback, Idle Deadlock & Pipeline Caveats (Spec p.50–57, 68, 114–115, 128–129)**:
   - LFB always uses a **1024-pixel logical stride** (`2048 B/row` for 16bpp reads and writes).
   - `fbiInit1[3]` (`Enable LFB reads`) defaults to `0` and must be set to `1` before any LFB readback.
   - Always issue `nopCMD = 0` before polling `status.SST_BUSY` (bit 9) and require **3 consecutive idle reads** to avoid the CVG idle deadlock after LFB accesses.
   - `clutData` (33-entry monotonically increasing gamma LUT) **must** be written only while `fbiInit1[8] == 0` (video timing running).
   - `fbzColorPath[26] = 1` (subpixel correction) modifies start registers in place — always use hardware triangle setup (`Packet Type 3`) or resend all start registers for every triangle. `fbzColorPath[28] = 1` enables RGBA/Z/W clamping.
   - Depth buffering (`fbzMode[3], [21]`): integer 16-bit Z (`[3]=0`), or 16-bit 4.12 floating-point W/Z (`[3]=1`, `[21]=0` for iterated `1/W`, `[21]=1` for iterated `Z`).
6. **Hardware Spec Note on `status` / `vRetrace` / `PCI Device ID`**: Per Spec p.29, `status[6]` (`vRetrace`) is **active-low** (`0` = vertical retrace active, `1` = inactive). Spec p.102 lists `Device_ID` default `0x1` (SST-1 doc copy-paste typo), whereas real Voodoo2 hardware and Glide 3x report `0x0002`.

---

## 4. Phased Implementation & Verification Plan

| Phase | Deliverables | Verification & Exit Gate |
| :--- | :--- | :--- |
| **Phase 4-0** *(Complete)* | `docs/D3D7_M4_SPEC.md`, `tools/hx_v2probe/v2probe.c` (`V2PROBE.EXE` + `RUNV2P.BAT`) | Real-HW `V2PROBE.TXT` PASS: `121A:0002`, `chuckRev=4`, `fbiBoardID=4`, **`DAC_TYPE=ICS5342`**, `VGA_PASS_MATCH=1`, `IDLE_AFTER=1`. |
| **Phase 4A** *(Complete)* | DX7 ABI fixes in `DDDRAW.DLL` (`DDSURFACEDESC2` 124B, Z/Tex surfaces, `QueryInterface(IID_IDirect3D7)`); `D3DIM700.DLL` COM core + Katmai SSE1 T&L + `SW-RGB` 16/32bpp rasterizer | Verified in QEMU (`51/51`) + real PIII 500MHz (`M4A_LOG.TXT`): `MAX_ERR=0`, bit-exact `16BPP CRC32=0x4C649A0D` & `32BPP CRC32=0xDC027101`, `7.1 FPS`, `FAULT=0`. |
| **Phase 4B** *(Complete)* | Freestanding SST-2 backend (ICS5342 90 MHz mode set `640×480@60`/`800×600@60`, 256 KB CMDFIFO, Packet 3 HW triangle setup, dual-TMU multitexture, safe VGA pass-through restore, opt-in `HX_V2_TRACE=1`) | Real-HW `TEST_M4B.EXE` (`800×600×16`): `trisOut=12`, `zFail=18,594`, `aFail=8,700`, `HOLES=0`, LFB parity `MEAN_DIFF=1/0/0` (`99%`), **`199.6 FPS`**, VSync `15,547 µs`, GUS `UNDERRUNS=0`, `M4B_TEST=PASS`. |
| **Phase 4C-1** *(Complete)* | Pull MIT `envytools`/`nouveau_vieux` `nv10_3d` refs; NV11 Celsius `0x1196` 3D HAL reusing Milestone 3B `PFIFO`/`PRAMIN` pushbuffer (`640×480`, `800×600`, `1024×768`, 16/32bpp) + dual-card auto-routing + `SW-RGB` Z24 rounding fix | Real-HW `TEST_M4C.EXE` + `TEST_M4B.EXE` (`177/177` Layer 1 w/ `22/22` zero-SSE2, `51/51` QEMU smoke): `640×480×16` **`884.9 FPS`**, `800×600×16` **`573.3 FPS`**, `1024×768×32` **`147.0 FPS`**, all `99%` / `MEAN_DIFF=1/0/0`, `PGRAPH_INTR=0`, `0 UNDERRUNS`, Voodoo2 `800×600×16` **`199.6 FPS`** regression PASS. |
| **Phase 4D** | Fixed-mode `DEMO3D.EXE` (textured scene, dynamic point light, dual-TMU, alpha particles, Z-buffer, input, GUS 44.1 kHz PCM + MIDI BGM) | Real-HW 20s soak per mode (`--dev sw|voodoo2|nv11 --res 640x480|800x600|1024x768`), 60 FPS target, clean audio, clean DOS exit. |

---

## 5. Build & ISA Invariants
- All C code compiled via `hx_add_c_objects()` (`-m32 -march=pentium3 -msse -mno-sse2`, zero SSE2, zero CRT/`libgcc`, `-mstackrealign`).
- Out-of-source build only; zero artifacts in `Src/` or `SrcEmu/`.
- Attach `DPMIST32.BIN` stub to every standalone Clang PE32 `.EXE` via `PEStub.exe -q -n -s`.

---

## 6. Verified Real-Hardware `V2PROBE.TXT` Baseline *(Verified on Real PIII 500MHz + Voodoo2 12MB Hardware)*

Captured from `D:\HXTEST\V2PROBE.TXT` on real Pentium III 500MHz Katmai + NVIDIA GeForce2 MX 64MB + 3dfx Voodoo2 12MB (clean DOS exit):

### 6.1 CPU & PCI Topology
- **CPU**: `GenuineIntel` Pentium III 500MHz Katmai (`Sig=0x00000673`, `Family=6, Model=7, Step=3`), `MMX=1, FXSR=1, SSE1=1, SSE2=0, MTRR=1`, `QPF=501,147,560 Hz`.
- **PCI `0:9.0` (3dfx Voodoo2)**: `VID:DID=0x121A:0x0002`, `Rev=0x02`, `Class=0x040000`, `Cmd=0x0002`, `Status=0x0080`, `BAR0=0xEE000008` (`BAR1=0x00000000`).
  - `initEnable(0x40) = 0x00014000` (`initWrEn=0`, `pciFifoWrEn=0`, `fbiInit23Remap=0`, `sliSlave=0`, `chuckRev=4`, `chuckMfg=1` [TSMC]).
  - `busSnoop0(0x44) = 0x00000000`, `busSnoop1(0x48) = 0x00000000`, `cfgStatus(0x4C) = 0x0FFFF37F`.
- **PCI `1:0.0` (GeForce2 MX)**: `VID:DID=0x10DE:0x0110`, `Rev=0xB2`, `Cls=0x03:0x00`, `Cmd=0x0007`, `BAR0=0xEC000000`, `BAR1=0xE0000008`.
- `VOODOO2_COUNT=1` (single board, non-SLI).

### 6.2 Cold-Boot MMIO Snapshot (`phys=0xEE000000`, `lin=0x0040B000`)
- `status = 0x0FFFF37F` (`pciFifoFree=63`, `vRetrace=1`, `fbiBusy=0`, `trexBusy=1`, `sstBusy=1`, `dispBuf=0`, `memFifoFree=65535`, `swapPending=0`).
- `fbiInit0 = 0x00000410`, `fbiInit1 = 0x00201102`, `fbiInit2 = 0x80000040`, `fbiInit3 = 0x001E4200`.
- `fbiInit4 = 0x00000001`, `fbiInit5 = 0x00000088`, `fbiInit6 = 0x001E6000`, `fbiInit7 = 0x000000A2`.
- Decoded straps/state: `vgaPass=0`, `videoReset=1`, `fbiConfig=2`, **`vgaPassPowerOn=0`**, `hardcodeBar0=0`, `fbiBoardID=4`, `sliDetectPin=0`, `cmdFifoEn=0`.
- Video/stats: `videoDimensions=0`, `hSync=1`, `vSync=0`, `backPorch=0`, `fbiSwapHistory=0`, `fbiTrianglesOut=0`, `fbiPixelsIn=0`, `fbiPixelsOut=0`.

### 6.3 External RAMDAC Detection *(Verified)*
- `IDLE_ENTER = 1`
- `ICS(gclk1,vclk1,vclk7) = 0x79, 0x55, 0x71` (exact ICS5342 power-on defaults)
- `IDX(mir,dir) = 0xFF, 0xFF`
- **`DAC_TYPE = ICS5342`** (ICS GENDAC ICS5342 — confirms Phase 4B mode/clock programming targets the `ICS5342` path)
- `VGA_PASS_BIT_AFTER = 0`, **`VGA_PASS_MATCH = 1`**, **`IDLE_AFTER = 1`** (clean return to DOS on GeForce2 MX with zero display glitch)

---

## 7. Verified Real-Hardware Phase 4A Baseline *(Verified on Real PIII 500MHz Hardware)*

Captured from `D:\HXTEST\M4A_LOG.TXT` on Pentium III 500MHz Katmai (`175/175` Layer 1 checks, `20/20` zero-SSE2 C `.OBJ`s, `51/51` QEMU smoke checks):

- **Device**: `HX-DOS-X Direct3D7 RGB (Katmai SSE1) maxTex=2048 stages=2` (`M4A_COM_ABI=PASS`)
- **T&L Parity (`SSE1` vs `386`)**: `TNL_SSE1_ACTIVE=1`, `TNL_SSE1_US=25213`, `TNL_386_US=25075`, `MAX_ERR_X10000=0`, `COLOR_DIFF=0` (`M4A_TNL_PARITY=PASS`)
- **Gold-Reference Scene CRC32 (Bit-Exact Match vs QEMU)**:
  - `16BPP CRC32=0x4C649A0D` (`drawn=12 clip=1 px=132009 zfail=11919 afail=11200`)
  - `32BPP CRC32=0xDC027101` (`px=132009 zfail=11919 afail=11200`)
- **SW Rasterizer Benchmark (`640×480×16`)**: `BENCH_FRAMES=60`, `AVG_FRAME_US=139171`, `FPS_X10=71` (**7.1 FPS**), `FAULT=0` (`M4A_TEST=PASS`)

---

## 8. Verified Real-Hardware Phase 4B Baseline (`3dfx Voodoo2 12MB SST-2 HAL`)

Captured from `D:\HXTEST\M4B_LOG.TXT` and `D:\HXTEST\V2_TRACE.TXT` on real Pentium III 500MHz Katmai + 3dfx Voodoo2 12MB (`1024×768` stays NV11-only; `176/176` Layer 1 checks, `21/21` zero-SSE2 C `.OBJ`s, `51/51` QEMU smoke checks):

- **Device & Transport (`V2_TRACE.TXT`)**: `S01_MAP` → `S14_OK`, `BDF=0x00000900`, `BAR0=0xEE000000`, `CLK=90MHz`, `ICS5342` (`0x79/0x55/0x71`, attempt 1), `FIFO=262144B` (`0x002E5000`), `S12_FIFO_NOP` PASS (`DEPTH=0`, `HOLES=0`), `VGAPASS=1` switched only after CMDFIFO self-test passed and cleanly restored to `0` on exit.
- **HW Rasterizer & Counters (`M4B_V2_RENDER=PASS`, `800×600×16`)**: `trisOut=12`, `pxIn=242,240`, `zFail=18,594`, `aFail=8,700`, `pxOut=694,946`, `HOLES=0`.
- **LFB Readback vs Phase 4A SW-RGB Gold Ref (`M4B_LFB_PARITY=PASS`)**: `SW_GOLD_CRC32=0xBA1E7291`, `V2_LFB_CRC32=0xE4694B71`, `MEAN_DIFF=1/0/0`, `NONBG_MATCH=99%` (Gouraud, 16-bit Z, frustum clip, dual-TMU single-pass multitexture, lit 3D VB cube, ARGB4444 alpha-test + blend).
- **Benchmark, VSync & Audio (`M4B_BENCH_AUDIO=PASS`, `800×600×16`)**: `BENCH_FRAMES=120`, `AVG_FRAME_US=5009`, `FPS_X10=1996` (**199.6 FPS**, ~28× faster than 640×480 SW-RGB), `TRIS_DELTA=402`, `VSYNC_AVG_US=15547` (~60 Hz lock), `SWAPS=151`, `HOLES=0`, GUS 44.1 kHz stereo `WAVE_WRITES=15`, `UNDERRUNS=0`.
- **Teardown (`M4B_TEARDOWN=PASS`)**: Clean VGA pass-through restore back to GeForce2 MX (`M4B_TEST=PASS`).
- **Key CVG Silicon Invariants Verified**:
  1. Safe fixed TMU clock delays (`ft=0x4, tf0=0x6, tf1=0x6` at ≥80 MHz, +1 below 80 MHz) + `v2_reset_tmus()` (never sweep `0..15` without reset).
  2. 50×50 DRAM precharge kick + `v2_init_rendering_registers()` zeroing all 2D/3D/TMU regs before `FRECTFILL`.
  3. ICS5342 detection clears `SST_PCI_FIFOWR_EN` during `SST_FBIINIT23_REMAP` and performs double `dacData` reads per 2-byte PLL reg.
  4. All FBI/global CMDFIFO Packet 1 writes use `V2_CHIP_BROADCAST (0x0F)` (offset masked `0x07F8u`); texture-enable transitions emit `nopCMD(0)`.
  5. LFB readback programs `lfbMode` via CMDFIFO and idles *before* clearing `SST_EN_CMDFIFO_OFFSCREEN`, with zero register writes while locked.
  6. `v2_flip_hook()` performs both a naked direct `swapbufferCMD` write and the CMDFIFO Packet 1 write so `status[30:28]` (`SST_SWAPBUFPENDING`) stays synced.
  7. Diagnostic step trace `V2_TRACE.TXT` is opt-in via `HX_V2_TRACE=1` (zero files written during normal runs).

---

## 9. Verified Real-Hardware Phase 4C-1 Baseline (`NVIDIA GeForce2 MX NV11 Celsius 0x1196 HAL`) *(Complete — Verified on Real PIII 500MHz + GeForce2 MX + Voodoo2 Hardware)*

Reuses `DDDRAW.DLL`'s proven `PFIFO`/`PRAMIN` DMA pushbuffer ring and 64 MB VRAM allocator via an extended 60-byte `HX_DD7_D3D_BRIDGE` (`Include/hxdosx/d3d7_abi.h`), verified with **`177/177` Layer 1 checks** (`22/22` zero-SSE2 C `.OBJ`s) and **`51/51` QEMU smoke checks**:

- **PRAMIN Objects (`SrcEmu/DDDRAW/hx_nv11_2d.c`)**:
  - RAMHT slot 9: `0x80000019` → instance `0x120B` (NV11 class `0x1196`: `w0 = 0x00400096` with bit 22 NV11 mode bit and `w1 = 0x00000A00` `CTX_SWITCH2` LE_A8R8G8B8; NV15 uses `0x00000096`, NV10 uses `0x00000056`).
  - RAMHT slot 10: `0x8000001A` → instance `0x120C` (`NV03_DMA_IN_MEMORY_CLASS`: `w0 = 0x0000303D`, `w1 = fb_map - 1`, `w2 = w3 = 0x00000003` with `PAGE_PRESENT | PAGE_RDWR`; 2D instance `0x1200` kept untouched).
  - Subchannel 7 (`0xE000`) is dynamically shared between `ScaledImage (0x77)` and `Celsius 3D (0x96/0x1196)` via `g_cached_subch7_obj`.
- **Lazy Celsius Transform Pipe RAM Init (`hx_nv11_3d_init_pipe`)**:
  - Only runs when a 3D NV11 device initializes (zero impact on pure-2D M3B/M3D apps).
  - Sets `PGRAPH_DEBUG_1 = 0x00118700`, `PGRAPH_DEBUG_2 (0x400088) = 0x2DF92AD9` on NV11 (bit 27 set; `0x25F92AD9` on NV10/15), `PGRAPH_DEBUG_3 = 0xF5DE0830`, `PGRAPH_DEBUG_4 = 0`.
  - Zeros 3D context registers (`0x500..0x58C`, `0x600..0x60C`, `0x648..0x6A0` excluding 2D `BOFFSET0/1`/`BBASE0/1`/`BPITCH0/1`/`BLIMIT0/1`, `0x710`, `0x714`, `0x724`, `0x800..0x814`, `0x830`, `0xE00..0xEA8`, `0xF00..0xF4C`), loads the hidden `PGRAPH_PIPE_ADDRESS/DATA` (`0x400F50/0x400F54`) tables, then configures `CTX_CONTROL = 0x10010100`, `CTX_USER[31:24] = 0` (`chid = 0`), clears `FFINTFC_ST2[29:28]`, and keeps `PGRAPH_STATE (0x400714) = 0`.
- **3D Rasterizer (`SrcEmu/D3DIM700/hx_d3d7_nv11.c`)**:
  - Supports `640×480`, `800×600`, and `1024×768` at **16bpp (`R5G6B5 + Z16`)** and **32bpp (`A8R8G8B8 + Z24S8`)**.
  - Binds DMA contexts `0x0180..0x0198` including `0x0190` (`NV10_3D_DMA_STATE`). Never emits `0x072C` (`NV10_3D_EYE_DIRECTION_X`), which is SW-trapped in NV11 silicon (Pipe RAM `0x6A80..0x6A88` is already initialized directly over MMIO).
  - `Clear()` uses a **Pure Celsius 3D Quad Clear** on Subchannel 7 (zero 2D/3D PGRAPH switching).
  - 16-slot Morton-swizzled POW2 texture cache in VRAM (`RGB565`, `A1R5G5B5`, `A4R4G4B4`, `X8R8G8B8`, `A8R8G8B8`, up to 2048×2048).
  - 2-stage Register Combiners + Final Combiner (`RC_FINAL0 = 0x0000000C`, `RC_FINAL1 = 0x00001C80` when fog and specular are disabled) mapping DX7 stages 0 & 1, specular color sum, and fog.
  - Immediate-mode Celsius triangle submission (`VERTEX_BEGIN_END_TRIANGLES`) fed by Katmai SSE1 T&L + clipper; NV11 RT switch emits 6× `NOP` quirk before changing `COLOR_OFFSET`/`ZETA_OFFSET`/`RT_FORMAT`.
  - **NV11 Rev B2 Silicon Invariant (`RT_FORMAT` `0x0208`)**: Color and depth bpp are coupled in hardware (`R5G6B5` → `Z16`, `A8R8G8B8` → `Z24S8`), and bits `[5:4]` must be `0x00` (`0x0103` for 16bpp, `0x0108` for 32bpp). Setting `DEPTH_Z16` (`0x10`) traps `BAD_ARGUMENT` (`0x02000000`) at `0x00070208`.
  - **`SW-RGB` Z24 Rounding Fix (`SrcEmu/D3DIM700/hx_d3d7_sw.c`)**: Fixed 24-bit Z conversion from `(uint32_t)(zc * 16777215.0f + 0.5f)` (which rounded `1.0f` to `0x01000000`, masking to `0x000000`) to `(uint32_t)(zc * 16777215.0f)` clamped to `0x00FFFFFFu`.
  - Opt-in diagnostic trace `NV11TRC.TXT` (DOS 8.3) gated behind `HX_NV11_TRACE=1`, capturing the 64-byte `HX_NV11_PGRAPH_DEBUG` MMIO snapshot (`INTR`, `NSTATUS`, `NSOURCE`, `STATUS`, `TADDR`, `TDATA`, `GET`, `PUT`, `SURF`, `STATE`, `BPIX`, `BOFF2`, `BLIM2`, `CTXU`, `CTXS1`, `WCH0`).
- **Diagnostic ABI (`HX_D3D7_DEVINFOID_NV11_HW = 'HX4D'`, 64 bytes)**:
  - Reports `vendor_id`, `device_id`, `revision`, `vram_bytes`, `width`, `height`, `bpp`, `z_bpp`, `rt_off`, `z_off`, `fifo_dwords`, `tris_out`, `tex_uploads`, `pgraph_intr`, `trapped_addr`, `trapped_data`.
- **Dual-Card Auto-Routing (`HX_D3D=auto|sw|v2|nv11`)**:

| Requested Device | `640×480×16` / `800×600×16` | `1024×768` or `32bpp` | No HW / QEMU |
| :--- | :--- | :--- | :--- |
| `IID_IDirect3DTnLHalDevice` | NV11 Celsius | NV11 Celsius | `INVALID_DEVICE` |
| `IID_IDirect3DHALDevice` | Voodoo2 (if present), else NV11 | NV11 Celsius | `INVALID_DEVICE` |
| `IID_IDirect3DRGBDevice` | Katmai SSE1 SW-RGB | Katmai SSE1 SW-RGB | Katmai SSE1 SW-RGB |

- **Verified Real-Hardware Results (`TEST_M4C.EXE` + `TEST_M4B.EXE` Dual-Card Regression)**:

| Log File | Routed GPU | Mode | Parity (`MEAN_DIFF` / `NONBG_MATCH`) | Unlocked FPS | VSync / GUS Audio | Errors | Status |
| :--- | :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| `M4C_LOG.TXT` | GeForce2 MX (NV11) | `640×480×16` | `1/0/0` / **99%** | **884.9 FPS** | `16.8 ms` / `0 UNDERRUNS` | `PGRAPH_INTR=0` | **PASS** |
| `M4C_800.TXT` | GeForce2 MX (NV11) | `800×600×16` | `1/1/0` / **99%** | **573.3 FPS** | `16.5 ms` / `0 UNDERRUNS` | `PGRAPH_INTR=0` | **PASS** |
| `M4C_1024.TXT` | GeForce2 MX (NV11) | `1024×768×32` | `1/0/0` / **99%** | **147.0 FPS** | `16.7 ms` / `0 UNDERRUNS` | `PGRAPH_INTR=0` | **PASS** |
| `M4B_LOG.TXT` | 3dfx Voodoo2 12MB | `800×600×16` | `1/0/0` / **99%** | **199.6 FPS** | `15.1 ms` / `0 UNDERRUNS` | `HOLES=0` | **PASS** |

- Visual note (`VID_20270102_090741.mp4`, `1024×768×32`): Static 6-feature scene and 60 Hz `DDFLIP_WAIT` rotating textured cube rendered cleanly with zero defects (transient tearing during the `147 FPS` `DDFLIP_NOVSYNC` loop is expected double-buffer racing against CRT scanout).

---

## 10. Verified Real-Hardware Phase 4D (`DEMO3D.EXE` Stability Gate) & DX7 SDK `boids` Adaptation *(Complete — Verified on Real PIII 500MHz Hardware)*

### 10.1 `D3DIM700.DLL` Real-Hardware Concurrency & Fog Fixes
1. **`DSOUND` Background Mixer Yield (`SrcEmu/D3DIM700/hx_d3d7_internal.h`, `hx_d3d7_v2.c`, `hx_d3d7_sw.c`)**:
   - Added `SwitchToThread()` yields in Voodoo2 `v2_flip_hook()` (VSync spin loop + return) and SW-RGB `sw_yield_tick()` (every 4 triangles in `sw_draw_tri`) so the `DSOUND.DLL` mixer thread never starves during Voodoo2 VSync waits or software rasterization.
2. **Voodoo2 `SST_FOG_ALPHA` Polarity & Specular Highlights (`SrcEmu/D3DIM700/hx_d3d7_v2.c`)**:
   - Per `cvgdefs.h`, `SST_ENFOGGING | SST_FOG_ALPHA` blends `Afog * Cfog + (1 - Afog) * Color` using iterated vertex alpha (`255` = 100% fog, `0` = clear). Previously `v2_pack_sargb()` unconditionally packed `v->a = 1.0f`, flooding the `RUNBDV2` frame with `FOGCOLOR = 0x000A1428`.
   - Fixed by caching `hw_fog` / `spec_en`, gating HW fog off when `ALPHABLENDENABLE` or `ALPHATESTENABLE` is set (preserving real vertex alpha), packing `1.0f - v->fog` when `hw_fog` is active, and adding `v->sr/sg/sb` when `SPECULARENABLE` is set.
3. **NV11 Linear Vertex Fog Sign (`SrcEmu/D3DIM700/hx_d3d7_nv11.c`)**:
   - Per Mesa `nv10_state_tnl.c` / `nv10_state_frag.c`, `FOG_COEFF = {2.0, -1.0, 0.0}` evaluates `FOG_ALPHA = clamp(1.0 - c, 0, 1)`. Previously `nv11_emit_vertex()` emitted DX7 `v->fog` (`1.0` = clear, `0.0` = full fog) directly, inverting fog on NV11.
   - Fixed by emitting `c = 1.0f - hx_d3d_clampf(v->fog, 0.0f, 1.0f)` and defaulting `NV10_3D_VERTEX_FOG_1F` to `0.0f` in `nv11_3d_init_hwctx()`.

### 10.2 `DEMO3D.EXE` (`tools/hx_demo3d/demo3d.c`) Fixed-Mode 20s 3D + GUS PCM/MIDI Soak

| Log File | Backend / Mode | FPS (Frames) | Audio / Timing | HW Counters / Errors | Status |
| :--- | :--- | :---: | :--- | :--- | :---: |
| `D3D_V280.TXT` | Voodoo2 `800×600×16` PCM | **60.4 FPS** (1210, `max=16.69 ms`) | `BGM_BYTES=3,538,944` (100.3% 44.1 kHz) | `HOLES=0`, `trisOut=672,917` | **PASS** |
| `D3D_NVMD.TXT` | NV11 `800×600×16` MIDI | **59.7 FPS** (1196) | `MIDI_EV=665`, `SFX_L=9 / SFX_E=9` | `PGRAPH_INTR=0x00000000` | **PASS** |
| `D3D_NV10.TXT` | NV11 `1024×768×32` PCM | **50.2 FPS** (1006) | `BGM_BYTES=3,538,944` (100.3% 44.1 kHz) | `PGRAPH_INTR=0x00000000` | **PASS** |
| `D3D_SW64.TXT` | SW-RGB `640×480×16` PCM (10s) | 1.6 FPS (17) | `BGM_BYTES=1,703,936` (~92%) | `FAULT=0` | **PASS** |

### 10.3 `DX7BOIDS.EXE` (`tools/hx_dx7boids/dx7boids.c`) Standalone DX7 SDK `boids` Adaptation

| Log File (Video) | Backend / Mode | FPS (Frames) | Triangles (`TRIS` / `trisOut`) | HW Counters / Errors | Status |
| :--- | :--- | :---: | :--- | :--- | :---: |
| `BOIDV280.TXT` (`VID_20270102_104629.mp4`) | Voodoo2 `800×600×16` | **60.4 FPS** (1210) | `3,291,200` / `1,547,476` | `HOLES=0`, `SWAPS=1,212` | **PASS** |
| `BOIDNV64.TXT` (`VID_20270102_104551.mp4`) | NV11 `640×480×16` | **39.1 FPS** (785) | `2,135,200` / `892,978` | `PGRAPH_INTR=0x00000000` | **PASS** |
| `BOIDNV10.TXT` | NV11 `1024×768×32` | **34.8 FPS** (698) | `1,898,560` / `811,976` | `PGRAPH_INTR=0x00000000` | **PASS** |
| `BOIDSW64.TXT` (`VID_20270102_102412.mp4`) | SW-RGB `640×480×16` (10s) | 2.6 FPS (27) | `73,440` / `drawn=43,241` | `FAULT=0` | **PASS** |

- **Verification Baseline**: `tests/verify_build.ps1` **177/177 PASS** (`22/22` zero-SSE2 C `.OBJ`s, 0 source-tree leftovers), `tests/run_qemu_smoke.ps1` **51/51 PASS**.

