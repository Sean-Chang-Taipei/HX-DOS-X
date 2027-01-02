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

- [ ] **WinMM Independent Master Volume APIs**:
  - Implement `midiOutSetVolume` / `midiOutGetVolume` (advertise `MIDICAPS_VOLUME` in `SrcEmu/WINMM/MIDIOUT.ASM`, wired via `SB16.DLL` to existing `hx_gus_midi_apply_master_vol()` in [`Src/SB16/hx_gus_midi.c`](../Src/SB16/hx_gus_midi.c)).
  - Implement `waveOutSetVolume` / `waveOutGetVolume` (advertise `WAVECAPS_VOLUME` in `SrcEmu/WINMM/WAVEOUT.ASM`, scaling GF1 PCM / CS4231 / SB16 output in `SB16.DLL`).
  - Allows native Win95 games and `SHMUP2D` to adjust SFX and MIDI BGM volume independently without manual `CC 7` ducking.
- [ ] **Open-Source GM SoundFont Pipeline (DOS Retro Game SDK)**:
  - Add `HX_GM_CFG` environment override in [`Src/SB16/hx_gus_pat.c`](../Src/SB16/hx_gus_pat.c) (taking priority over `ULTRADIR`).
  - Build offline `.SF2` → GUS 8.3 `.PAT` baker (`bake_sf2_pat`, 16-bit, `<= 32 KB`/patch).
  - Default redistributable GM bank candidate: **FluidR3_GM (MIT License)** (secondary: **GeneralUser GS** with provenance caveat; avoid GPL **TimGM6mb** as default SDK asset).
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
