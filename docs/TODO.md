# HX-DOS-X Post-Milestone To-Do List

Consolidated backlog of enhancements, compatibility fixes, and SDK features **deferred until all core Milestones (0–4) are complete**.

> Target platform invariant: Intel Pentium III 500MHz Katmai (**MMX + SSE1 only, ZERO SSE2**), 384MB SDRAM, GeForce2 MX 64MB AGP (`NV11`), 3dfx Voodoo2 12MB (`SST-2`), Gravis Ultrasound MAX (GF1 / CS4231).

---

## 1. Direct3D 7 (`D3DIM700.DLL`)

- [ ] **Hardware 8-bit Stencil Buffer (`Z24S8`)**:
  - Enable single-sided DX7 Stencil ops (`STENCILFUNC`, `STENCILREF`, `STENCILMASK`, `STENCILWRITEMASK`, `STENCILFAIL`/`STENCILZFAIL`/`STENCILPASS`) on **GeForce2 MX (`NV11` Celsius)** in **32bpp + `Z24S8`** mode (`NV11` requires 32-bit color to pair with `Z24S8`; 16bpp only supports `Z16`).
  - Add matching `Z24S8` stencil test/write logic to the SW-SSE1 reference rasterizer ([`SrcEmu/D3DIM700/hx_d3d7_sw.c`](../SrcEmu/D3DIM700/hx_d3d7_sw.c)) so CRC32 gold-reference parity covers stencil.
  - Note: 3dfx Voodoo2 (`SST-2`) natively lacks hardware stencil (16bpp color + 16bpp Z/W only).
- [ ] **Unify `hx_guid_t` Definition**:
  - Move `struct hx_guid` / `hx_guid_t` (`_Static_assert == 16`) into [`Include/hxdosx/types.h`](../Include/hxdosx/types.h) and remove the temporary `HX_GUID_T_DEFINED` guard from [`Include/hxdosx/d3d7_abi.h`](../Include/hxdosx/d3d7_abi.h) and duplicate definition from [`Include/hxdosx/dsound_mix.h`](../Include/hxdosx/dsound_mix.h).
- [ ] **DirectX 7 SDK Sample Compatibility Harness (`oxiKKK/dx7sdk`)**:
  - Build lightweight fullscreen `640×480` wrappers around core sample callbacks (`App_InitDeviceObjects` / `App_FrameMove` / `App_Render`) without Win32 GUI/DialogBox/`d3dframe` bloat:
    - Priority 1 (core D3D7 ABI): `d3dim/tutorials/{triangle,zbuffer,texture,enumerate,drawprims}`
    - Priority 2 (T&L / Dual-TMU / Blending): `d3dim/{vbuffer,lights,mtexture,lightmap,mipmap,filter,fireworks,flare,billboard,boids}` (`boids` completed in [`tools/hx_dx7boids/dx7boids.c`](../tools/hx_dx7boids/dx7boids.c); `lights`/`mtexture`/`fireworks` patterns covered in [`tools/hx_demo3d/demo3d.c`](../tools/hx_demo3d/demo3d.c))
    - Priority 3 (after NV11 Stencil): `d3dim/{stencildepth,stencilmirror}` (plus geometry replacements for `.x`-dependent `shadowvol`/`shadowvol2`/`clipmirror`)
    - DirectDraw 2D: `ddraw/{ddex1..ddex5,donuts,ddoverlay,stretch,wormhole}`
- [ ] **Optional D3D7 Extensions (as needed by target games/samples)**:
  - `StateBlock` (`BeginStateBlock` / `EndStateBlock` / `ApplyStateBlock`).
  - S3TC / DXT1–DXT5 compressed texture decoding/support.
  - Cubic Environment Map (for NV11 `envcube` / `spheremap`).
  - Mipmap auto-LOD selection.

---

## 2. DirectDraw & Media (`DDDRAW.DLL`)

- [ ] **Planar `YV12`/`I420` Overlay Cached-RAM Optimization & MPEG Player**:
  - Keep planar `YV12`/`I420` overlay surfaces in cached system RAM (keeping `YUY2`/`UYVY` in VRAM for zero-copy `PVIDEO`) so `movntq` packs at `< 1 ms/frame` and locks 60 FPS.
  - Build standalone **MPEG-1 / MPEG-2 Player** combining `PVIDEO` hardware YUV scaling and GUS PCM audio.
- [ ] **Win95 Fullscreen DirectDraw Compatibility Audit**:
  - Verify surface `GetDC` / `ReleaseDC` interop with `DGDI32.DLL` (required by samples like `ddex1` / `ddex2` and legacy Win95 titles).

---

## 3. Audio & Music SDK (`SB16.DLL` / `WINMM.DLL` / `DSOUND.DLL`)

- [x] **WinMM Independent Master Volume APIs** *(Complete — Verified in QEMU 54/54 & Real-HW VOLTEST.EXE PASS)*:
  - Implemented `midiOutSetVolume` / `midiOutGetVolume` (advertising `MIDICAPS_VOLUME` in `SrcEmu/WINMM/MIDIOUT.ASM`, wired via `SB16.DLL` `SndSetMidiVolume`/`SndGetMidiVolume` to `hx_gus_midi_set_winmm_vol()` / `hx_gus_midi_get_winmm_vol()` in [`Src/SB16/hx_gus_midi.c`](../Src/SB16/hx_gus_midi.c), persisting across `midiOutReset()`).
  - Implemented `waveOutSetVolume` / `waveOutGetVolume` (advertising `WAVECAPS_VOLUME | WAVECAPS_LRVOLUME` in `SrcEmu/WINMM/WAVEOUT.ASM`, wired via `SB16.DLL` `SndSetWaveVolume`/`SndGetWaveVolume` to GF1 PCM L/R, CS4231A, and SB16/Pro mixer registers).
  - Added opt-in global stereo L/R swap (`HX_AUDIO_SWAP_LR=1`, default OFF) and standalone real-HW verifier [`tools/hx_voltest/voltest.c`](../tools/hx_voltest/voltest.c).
  - Verified independently on GF1 hardware registers (`M2A_WAVE_VOL=PASS V0=0xDC00 V1=0xEC00`, `M2B_MIDI_VOL=PASS VF=0xD9B0 VQ=0x9880`, real-HW `VOLTEST_RESULT=PASS`).
- [x] **Open-Source GM SoundFont Pipeline (DOS Retro Game SDK)** *(Complete — Verified in QEMU 54/54 & Real-HW GF1)*:
  - Added `HX_GM_CFG` environment override in [`Src/SB16/hx_gus_pat.c`](../Src/SB16/hx_gus_pat.c) (taking priority over `ULTRADIR`, while retaining `ULTRADIR` and `HX_MT32_CFG` fallback).
  - Added GF1 per-patch release envelopes (`GEN_RELEASE_VOL_ENV`) and `CC 91` hardware stereo bloom ghost voices in [`Src/SB16/hx_gus_midi.c`](../Src/SB16/hx_gus_midi.c).
  - Built zero-dependency C++17 `.SF2` → GUS 8.3 `.PAT` baker [`tools/bake_sf2_pat/bake_sf2_pat.cpp`](../tools/bake_sf2_pat/bake_sf2_pat.cpp) (`README.md` included; emits `G000..G127.PAT`, `D027..D087.PAT`, `GM.CFG`, `--make-test-sf2` self-test, Creative/FluidSynth `0.4×` attenuation scale, and fallback stereo pairing for broken `wSampleLink == 0` headers; `M2B_GM_SF2_PAT=PASS F2=512`).
  - Real-HW bank choice: **GeneralUser GS v1.471** primary (compact 32 kHz mono samples, matches Gravis balance well) / **SGM-V2.01** candidate; **FluidR3_GM (MIT License)** kept as MIT fallback (avoid GPL **TimGM6mb** as default SDK asset).
  - Keep MT-32 / CM-32L strictly for legacy compatibility and testing (never bundle Roland ROMs or derived `.PAT` banks).
- [ ] **Optional Freestanding Ogg Vorbis Streaming**:
  - Stream compressed digital BGM through `DSOUND.DLL` for new DOS Retro Game SDK titles.

---

## 4. DOS Retro Game SDK, Text & Input

- [ ] **Open-Source TrueType Font → Unicode Glyph Pipeline**:
  - Build Unicode lookup table & bitmap/glyph atlas conversion workflow from open-source TTF fonts for multilingual/CJK in-game text rendering.
- [ ] **USB HID Input & `DINPUT.DLL` Enhancements**:
  - Explore USB keyboard/mouse/gamepad driver integration to complement legacy PS/2 input and `DINPUT.DLL` (`keybdimm`, `keybdbuf`, `mouseexc`, `mousenon`).

---

## 5. Explicitly Out of Scope

- Physical Redbook CD-DA audio (CD-ROM analog audio driver).
- `d3drm.dll` (Direct3D Retained Mode), `d3dx` helper DLLs, `dmusic.dll`, `dplayx.dll`.
- MFC (`MFC42.DLL`), DirectShow (`amstream.dll`), VB6 samples, multi-monitor, recording/capture, and force-feedback joysticks.
