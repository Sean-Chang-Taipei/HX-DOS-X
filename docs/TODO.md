# HX-DOS-X Post-Milestone To-Do List

Consolidated backlog of enhancements, compatibility fixes, and SDK features prioritized after completing core Milestones (0–4).

> Target platform invariant: Intel Pentium III 500MHz Katmai (**MMX + SSE1 only, ZERO SSE2**), 384MB SDRAM, GeForce2 MX 64MB AGP (`NV11`), 3dfx Voodoo2 12MB (`SST-2`), Creative Sound Blaster 16 (`CT2230`, `DSP v4.13`, `IRQ 5`) + Roland `SCB-55` (SC-55mkII WaveBlaster, `MPU-401 0x330`), Gravis UltraSound Extreme (GF1 / ESS ES1688, `IRQ 7`; plus GUS MAX CS4231A support).
> Default MIDI SoundFont: **GeneralUser GS v1.471** (Permissive License v2.0; user-supplied/baked externally via `bake_sf2_pat.cpp`, never commit `.SF2`/`.PAT` assets).

---

## 1. DirectDraw & Media (`DDDRAW.DLL` / `DGDI32.DLL` / `HXMPEG.EXE`)

- [x] **Planar `YV12`/`I420` Overlay Cached-RAM Optimization & MPEG-1 Player** *(Complete — Verified in QEMU 61/61 & Real-HW Pentium III 500MHz + NV11)*:
  - Routed planar `YV12`/`I420` overlays (and backbuffers) to **cached SDRAM** (`DDSCAPS_SYSTEMMEMORY`, 16-byte aligned `lPitch`) in [`SrcEmu/DDDRAW/SURFACE.ASM`](../SrcEmu/DDDRAW/SURFACE.ASM), keeping packed `YUY2`/`UYVY` overlays in NV11 VRAM for zero-copy `PVIDEO` scanout.
  - Upgraded `pack_420_row_mmx` in [`SrcEmu/DDDRAW/hx_nv11_overlay.c`](../SrcEmu/DDDRAW/hx_nv11_overlay.c) to 16px-unrolled Katmai MMX/SSE1 (`prefetchnta` + `movntq`, single `sfence; emms` per frame).
  - Built freestanding MIT `pl_mpeg` **MPEG-1 Video + MP2 Audio player** [`tools/hx_players/hxmpeg.c`](../tools/hx_players/hxmpeg.c) (`HXMPEG.EXE`, zero CRT/`libgcc`/`libm`, zero SSE2) with MMX `memcpy`, monitor mode-switch settle delay (`--settle 1500`), NV11 tear-free `DDFLIP_NOVSYNC`, unambiguous 64-bit audio-master-clock A/V sync (`Sleep(0u)` yields, EOF silence fill), and `--bgm <file.mid>`.
  - Real-HW verified: `M3D_LOG.TXT` (`AVG_FLIP_US=16663`, `AVG_FILL_US=299 us`, `M3D_PLANAR_SYSMEM=PASS`, `M3D_HW_OVL_PROOF=PASS`); `OCEAN.MPG` `960×400 @ 23.976 fps + 48 kHz MP2` (`OVL_HW=1`, `SSE1_PACK=1`, `FRAMES=1116`, `DROPPED=1`, `AUD_FRAMES=1943`, `UNDERRUNS=0`, `AVG_DEC_US=16475`, `AVG_FLIP_US=12695`, **`FPS=23.9`**).
- [x] **Win95 Fullscreen DirectDraw `GetDC`/`ReleaseDC` Interop Audit** *(Complete — Verified in QEMU 61/61 & Real-HW PASS)*:
  - Added `_SetDCSurfaceEx` export in [`SrcEmu/DGDI32/MAPPING.ASM`](../SrcEmu/DGDI32/MAPPING.ASM) & [`SrcEmu/DGDI32/DGDI32.DEF`](../SrcEmu/DGDI32/DGDI32.DEF) so `DDDRAW.DLL` synchronizes `dwWidth`, `dwHeight`, `lPitch`, `dwBpp`, and `rcClipping` on every `GetDC()`.
  - Fixed [`SrcEmu/DDDRAW/SURFACE.ASM`](../SrcEmu/DDDRAW/SURFACE.ASM) to allocate a dedicated cloned DC (`CreateDCA("DISPLAY", ...)` / `DeleteDC`) for non-primary surfaces and reject `DDPF_FOURCC` surfaces with `DDERR_CANTCREATEDC`.
  - Real-HW verified: `M3D_GETDC_GDI=PASS` (`PRIM16`/`OFF16`/`OFF32` 768 hits, 0 leaks).
- [ ] **Optional MPEG-1 Decode Acceleration (Open Items)**:
  - Katmai MMX/SSE1 8×8 IDCT & half-pixel Motion Compensation (MC) optimization for `pl_mpeg` (universal Pentium III speedup).
  - NVIDIA GeForce2 MX (`NV11`) HDVP hardware Motion Compensation (`NV11_MPEG` FIFO class) exploration.

---

## 2. Open-Source TrueType Font → Unicode Glyph Pipeline

- [x] **Open-Source TrueType Font → Unicode Glyph Pipeline** *(Complete — Verified in QEMU 64/64 & Real-HW Pentium III 500MHz + NV11)*:
  - Added freestanding `HXFNT1` multi-page (`256×256` Voodoo2/NV11-safe) binary glyph atlas runtime [`Include/hxdosx/font_atlas.h`](../Include/hxdosx/font_atlas.h) (`HX_NO_SSE`, RFC 3629 UTF-8 decoder, O(log N) binary search, RGB565 & XRGB8888 alpha-blended draw with drop shadow).
  - Built zero-dependency C++17 baker [`tools/bake_ttf_font/bake_ttf_font.cpp`](../tools/bake_ttf_font/bake_ttf_font.cpp) + MIT/PD `stb_truetype.h` (`README.md` included; `--make-test-font`, `--em-scale`, `--pixel-scale <N>`, `--charset ascii|cjk-basic|cjk-full`, `--text-file`, `--mono` with border trim, `--preview`, `--sample-bmp`).
  - Built freestanding DOS verifier & multilingual HUD demo [`tools/hx_fonttest/fonttest.c`](../tools/hx_fonttest/fonttest.c) (`FONTTEST.EXE`, 19,968 B, **0 SSE2**, dual layout branches for 16px anti-aliased & 24px+12px pixel fonts; QEMU `FONT_UTF8_API=PASS`, `FONT_RENDER_CRC=PASS`, `FONTTEST_RESULT=PASS`, `731,158 glyphs/sec`; real-HW `212,418 glyphs/sec`).
  - Default open-source fonts (SIL OFL 1.1, downloaded externally, never committed): **Iansui 芫荽** (`IAN16.HXF`: 10,589 glyphs / 38 pages / 2.58 MB; `IAN24.HXF`: 639 glyphs / 4 pages / 0.26 MB) & **Cubic 11 俐方體11號** (`CUB12.HXF`: 605 glyphs / `--em-scale --size 12 --mono` / 0.14 MB; `CUB24.HXF`: 605 glyphs / `--em-scale --size 12 --mono --pixel-scale 2` / 0.26 MB).

---

## 3. Direct3D 7 (`D3DIM700.DLL`)

- [x] **Hardware 8-bit Stencil Buffer (`Z24S8`)** *(Complete — Verified in QEMU 66/66 & Real-HW Pentium III 500MHz + NV11)*:
  - Enabled all 8 DX7 Stencil ops (`KEEP`/`ZERO`/`REPLACE`/`INCRSAT`/`DECRSAT`/`INVERT`/`INCR`/`DECR` wrap `0x8507`/`0x8508`), `STENCILFUNC`, `STENCILREF`, `STENCILMASK`, `STENCILWRITEMASK`, and `STENCILFAIL`/`STENCILZFAIL`/`STENCILPASS` on **GeForce2 MX (`NV11` Celsius)** in **32bpp + `Z24S8`** mode (16bpp `Z16` keeps stencil disabled to prevent traps).
  - Added matching `Z24S8` stencil test/write and independent Z/S `Clear()` logic to SW-SSE1 reference rasterizer ([`SrcEmu/D3DIM700/hx_d3d7_sw.c`](../SrcEmu/D3DIM700/hx_d3d7_sw.c)).
  - Added freestanding verifier & 3D `stencilmirror` showcase [`tools/hx_stencil/stencil.c`](../tools/hx_stencil/stencil.c) (`STENCIL.EXE`, `DDFLIP_WAIT` 60Hz VSync locked).
  - Real-HW verified (`VID_20270102_183534.mp4`): `MEAN_DIFF=0`, `NONBG_MATCH=99%`, `PGRAPH_INTR=0x00000000`, `END_INTR=0x00000000`, **`STENCIL_NV11_PARITY=PASS`**, `FPS_X10=599` (59.9 FPS VSync; 209.9 FPS uncapped); QEMU `M4A_STENCIL=PASS`.
  - Note: 3dfx Voodoo2 (`SST-2`) natively lacks hardware stencil (16bpp color + 16bpp Z/W only).
- [x] **Unify `hx_guid_t` Definition** *(Complete — Clean Full Rebuild & Verified in QEMU 66/66)*:
  - Moved `struct hx_guid` / `hx_guid_t` (`_Static_assert == 16`) into [`Include/hxdosx/types.h`](../Include/hxdosx/types.h) and removed duplicate definitions / temporary `HX_GUID_T_DEFINED` guard from [`Include/hxdosx/d3d7_abi.h`](../Include/hxdosx/d3d7_abi.h), [`Include/hxdosx/dsound_mix.h`](../Include/hxdosx/dsound_mix.h), and [`tools/hx_demo3d/demo3d.c`](../tools/hx_demo3d/demo3d.c).
- [ ] **DirectX 7 SDK Sample Compatibility Harness (`oxiKKK/dx7sdk`)**:
  - Build lightweight fullscreen `640×480` wrappers around core sample callbacks (`App_InitDeviceObjects` / `App_FrameMove` / `App_Render`) without Win32 GUI/DialogBox/`d3dframe` bloat:
    - Priority 1 (core D3D7 ABI): `d3dim/tutorials/{triangle,zbuffer,texture,enumerate,drawprims}`
    - Priority 2 (T&L / Dual-TMU / Blending): `d3dim/{vbuffer,lights,mtexture,lightmap,mipmap,filter,fireworks,flare,billboard,boids}` (`boids` completed in [`tools/hx_dx7boids/dx7boids.c`](../tools/hx_dx7boids/dx7boids.c); `lights`/`mtexture`/`fireworks` patterns covered in [`tools/hx_demo3d/demo3d.c`](../tools/hx_demo3d/demo3d.c))
    - Priority 3 (after NV11 Stencil): `d3dim/{stencildepth,stencilmirror}` (plus geometry replacements for `.x`-dependent `shadowvol`/`shadowvol2`/`clipmirror`)
    - DirectDraw 2D: `ddraw/{ddex1..ddex5,donuts,ddoverlay,stretch,wormhole}`
- [x] **`StateBlock` Support** *(Complete — Verified in QEMU 66/66 & Real-HW `STENCIL.EXE` PASS)*:
  - Implemented `BeginStateBlock` / `EndStateBlock` / `CreateStateBlock` (`ALL` / `PIXELSTATE` / `VERTEXSTATE`) / `ApplyStateBlock` / `CaptureStateBlock` / `DeleteStateBlock` in [`SrcEmu/D3DIM700/hx_d3d7_com.c`](../SrcEmu/D3DIM700/hx_d3d7_com.c) (32 lazily-allocated slots, proper texture `AddRef`/`Release`; QEMU `M4A_STATEBLOCK=PASS`).
- [x] **Mipmap Chains + Auto-LOD Bilinear/Trilinear Filtering & S3TC/DXT1–DXT5** *(Complete — Verified in QEMU 68/68 & Real-HW Pentium III 500MHz + NV11 & Voodoo2)*:
  - Extended `DDDRAW.DLL` ([`SrcEmu/DDDRAW/SURFACE.ASM`](../SrcEmu/DDDRAW/SURFACE.ASM)) to accept `DXT1`/`DXT3`/`DXT5` FourCC surfaces in cached `DDSCAPS_SYSTEMMEMORY` (preserving `GetFourCCCodes` count=4 for `M3D_API`) and auto-compute `dwMipMapCount` when omitted.
  - Added freestanding zero-SSE2 S3TC decoder ([`SrcEmu/D3DIM700/hx_d3d7_s3tc.c`](../SrcEmu/D3DIM700/hx_d3d7_s3tc.c)) and multi-level mipmap sync (`HX_D3D7_TEX_VIEW.mips[12]`, 8 formats in `EnumTextureFormats`) in [`SrcEmu/D3DIM700/hx_d3d7_com.c`](../SrcEmu/D3DIM700/hx_d3d7_com.c).
  - Implemented auto-LOD + trilinear + S3TC across all 3 backends: **SW-SSE1** ([`SrcEmu/D3DIM700/hx_d3d7_sw.c`](../SrcEmu/D3DIM700/hx_d3d7_sw.c), zero-`libm` IEEE-754 `log2` + screen-space UV derivatives), **NV11 HW** ([`SrcEmu/D3DIM700/hx_d3d7_nv11.c`](../SrcEmu/D3DIM700/hx_d3d7_nv11.c), native linear `DXT1/3/5` + Morton mipmap tree with 64B sub-level & 128B base alignment + `HX_NV11_SWDXT=1` fallback), and **Voodoo2 HW** ([`SrcEmu/D3DIM700/hx_d3d7_v2.c`](../SrcEmu/D3DIM700/hx_d3d7_v2.c), contiguous TMU mipmap upload + `tLOD` + `SST_TLODDITHER` + S3TC auto-decode to `ARGB1555`/`ARGB4444`).
  - Added freestanding 60Hz VSync (`DDFLIP_WAIT`) dual-GPU verifier & 3D corridor showcase [`tools/hx_mipdxt/mipdxt.c`](../tools/hx_mipdxt/mipdxt.c) (`MIPDXT.EXE`, 0 SSE2).
  - Real-HW verified: **NV11** (`MIP_DIFF=0`, `DXT_DIFF=1`, `PGRAPH_INTR=0x00000000`, `END_INTR=0x00000000`, `59.9 FPS`, `MIPDXT_RESULT=PASS`), **Voodoo2** (`V2_CLK=90`, `HOLES=0`, `SWAPS=361`, `60.2 FPS`, `MIPDXT_RESULT=PASS`), **SW-SSE1** (`1.6 FPS`, `MIPDXT_RESULT=PASS`); QEMU `M4A_MIPMAP=PASS` & `M4A_S3TC=PASS` (68/68).
- [ ] **Optional D3D7 Extensions (as needed by target games/samples)**:
  - Cubic Environment Map (for NV11 `envcube` / `spheremap`).

---

## 4. USB HID Input, Unified Hardware Init & `DINPUT.DLL`

- [ ] **USB HID Input & `DINPUT.DLL` Enhancements**:
  - Explore USB keyboard/mouse/gamepad driver integration to complement legacy PS/2 input and `DINPUT.DLL` (`keybdimm`, `keybdbuf`, `mouseexc`, `mousenon`).
- [ ] **Unified HX-DOS-X Hardware Init & Resource Arbitration**:
  - Design unified self-contained hardware initialization and IRQ/DMA/I/O arbitration inside HX-DOS-X (removing reliance on external vendor DOS utilities such as `ULTRINIT.EXE`) alongside USB HID bring-up.
- [ ] **VS Code Extension (`HX-DOS-X SDK`)**:
  - One-click VS Code extension bundling the open-source toolchain (`LLVM-MinGW`, `UASM64`, `JWlink`, `CMake`), `HXDEV` SDK headers & import libraries, DirectDraw/Direct3D 7 project templates, asset baking tasks (`SF2 → PAT`, `TTF → HXFNT1`), and QEMU/FreeDOS run tasks.

---

## 5. Audio & Music SDK (`SB16.DLL` / `WINMM.DLL` / `DSOUND.DLL`)

- [x] **WinMM Independent Master Volume APIs** *(Complete — Verified in QEMU 54/54 & Real-HW VOLTEST.EXE PASS)*:
  - Implemented `midiOutSetVolume` / `midiOutGetVolume` (advertising `MIDICAPS_VOLUME` in `SrcEmu/WINMM/MIDIOUT.ASM`, wired via `SB16.DLL` `SndSetMidiVolume`/`SndGetMidiVolume` to `hx_gus_midi_set_winmm_vol()` / `hx_gus_midi_get_winmm_vol()` in [`Src/SB16/hx_gus_midi.c`](../Src/SB16/hx_gus_midi.c), persisting across `midiOutReset()`).
  - Implemented `waveOutSetVolume` / `waveOutGetVolume` (advertising `WAVECAPS_VOLUME | WAVECAPS_LRVOLUME` in `SrcEmu/WINMM/WAVEOUT.ASM`, wired via `SB16.DLL` `SndSetWaveVolume`/`SndGetWaveVolume` to GF1 PCM L/R, CS4231A, and SB16/Pro mixer registers).
  - Added opt-in global stereo L/R swap (`HX_AUDIO_SWAP_LR=1`, default OFF) and standalone real-HW verifier [`tools/hx_voltest/voltest.c`](../tools/hx_voltest/voltest.c).
  - Verified independently on GF1 hardware registers (`M2A_WAVE_VOL=PASS V0=0xDC00 V1=0xEC00`, `M2B_MIDI_VOL=PASS VF=0xD9B0 VQ=0x9880`, real-HW `VOLTEST_RESULT=PASS`).
- [x] **Open-Source GM SoundFont Pipeline (DOS Retro Game SDK)** *(Complete — Verified in QEMU 54/54 & Real-HW GF1)*:
  - Added `HX_GM_CFG` environment override in [`Src/SB16/hx_gus_pat.c`](../Src/SB16/hx_gus_pat.c) (taking priority over `ULTRADIR`, while retaining `ULTRADIR` and `HX_MT32_CFG` fallback).
  - Added GF1 per-patch release envelopes (`GEN_RELEASE_VOL_ENV`) and `CC 91` hardware stereo bloom ghost voices in [`Src/SB16/hx_gus_midi.c`](../Src/SB16/hx_gus_midi.c).
  - Built zero-dependency C++17 `.SF2` → GUS 8.3 `.PAT` baker [`tools/bake_sf2_pat/bake_sf2_pat.cpp`](../tools/bake_sf2_pat/bake_sf2_pat.cpp) (`README.md` included; emits `G000..G127.PAT`, `D027..D087.PAT`, `GM.CFG`, `--make-test-sf2` self-test, Creative/FluidSynth `0.4×` attenuation scale, and fallback stereo pairing for broken `wSampleLink == 0` headers; `M2B_GM_SF2_PAT=PASS F2=512`).
  - Selected **GeneralUser GS v1.471** (Permissive License v2.0) as primary GM bank; **FluidR3_GM (MIT License)** kept as MIT fallback (avoid GPL **TimGM6mb** as default SDK asset).
  - Keep MT-32 / CM-32L strictly for legacy compatibility and testing (never bundle Roland ROMs or derived `.PAT` banks).
- [x] **Native Creative SB16 (`CT2230`) + Roland `SCB-55` (`MPU-401 UART`) Support & Dual-Card Coexistence** *(Complete — Verified in QEMU & Real-HW Pentium III 500MHz + CT2230 + SCB-55 + GUS Extreme)*:
  - Added independent PCM (`HX_AUDIO=auto|gusmax|gus|sb16`) and MIDI (`HX_MIDI=mpu|scb55|sb16|auto|gm|mt32|ext`) routing in [`Include/hxdosx/audio_hal.h`](../Include/hxdosx/audio_hal.h) and [`Src/SB16/hx_audio_hal.c`](../Src/SB16/hx_audio_hal.c).
  - Hardened [`Src/SB16/hx_sb16_fallback.c`](../Src/SB16/hx_sb16_fallback.c): fixed MIDI 1.0 status byte lengths (`0xC0..0xDF` 2-byte Program Change / Channel Pressure), cold/warm MPU-401 UART reset, 16-channel Sustain-Off / All-Sound-Off / All-Notes-Off silencing on reset/exit, CT1745 Mixer `0x80`/`0x81` IRQ/DMA auto-setup, and 6 dB/octave logarithmic CT1745 stereo volume (`0x32`/`0x33` Voice, `0x34`/`0x35` MIDI/WaveBlaster); unmuted CS4231A external Line-In (`I18`/`I19`) at 0 dB in [`Src/SB16/hx_cs4231.c`](../Src/SB16/hx_cs4231.c).
  - Added freestanding zero-TSR initializer & self-test [`tools/hx_sb16init/sb16init.c`](../tools/hx_sb16init/sb16init.c) (`SB16INIT.EXE`, 0 SSE2), extended [`tools/hx_players/hxmidi.c`](../tools/hx_players/hxmidi.c) (`--mpu`, `--sb16`, `--gs`, 50 ms post-reset settle), and upgraded [`tools/hx_voltest/voltest.c`](../tools/hx_voltest/voltest.c) (GM System On + `CC 7` init, `--8bit`, `--log`, SB16 mixer/8237A/PIC diagnostics).
  - Real-HW verified: `CT2230 DSP v4.13 + OPL3 + MPU 0x330` (`SB16INIT_RESULT=PASS`), `TOCATTA.MID` on Roland SCB-55 (`HXMIDI --sb16 --gs`), 16-bit 44.1 kHz stereo DMA 5 (`WAVE_POS=3,110,398`, `VOLTEST_RESULT=PASS`) & 8-bit 22.05 kHz stereo DMA 1 (`WAVE_POS=777,609`, `VOLTEST_RESULT=PASS`), and clean dual-card coexistence (`CT2230 IRQ 5` + `GUS Extreme IRQ 7` with onboard ESS ES1688 parked on `230h`).
- [ ] **Optional Freestanding Ogg Vorbis Streaming**:
  - Stream compressed digital BGM through `DSOUND.DLL` for new DOS Retro Game SDK titles.

---

## 6. Explicitly Out of Scope

- Physical Redbook CD-DA audio (CD-ROM analog audio driver).
- `d3drm.dll` (Direct3D Retained Mode), `d3dx` helper DLLs, `dmusic.dll`, `dplayx.dll`.
- MFC (`MFC42.DLL`), DirectShow (`amstream.dll`), VB6 samples, multi-monitor, recording/capture, and force-feedback joysticks.
