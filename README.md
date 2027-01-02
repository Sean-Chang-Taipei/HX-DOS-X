# HX-DOS-X

Win32 and DirectX 7 game runtime and SDK for pure DOS.

Write C or C++ games using standard DirectDraw, Direct3D 7, DirectSound, DirectInput, and WinMM APIs, build with an open-source Clang toolchain, and run directly on bare-metal DOS without Windows. Everything targets Intel Pentium III (Katmai, MMX + SSE1 only, no SSE2) and is tested on real late-90s hardware and QEMU.

## DirectX Status

### DirectDraw (2D & Video)
- [x] Fullscreen VESA LFB display modes and page flipping (`DDFLIP_WAIT` 60 Hz VSync by default for analog VGA)
- [x] Katmai SSE1 software blitter (blits, fills, colorkey)
- [x] NV11 2D hardware acceleration (VRAM blits, fills, colorkey, stretch)
- [x] Hardware YUV overlays on NV11 `PVIDEO` (`YUY2`/`UYVY` zero-copy in VRAM, `YV12`/`I420` packed with MMX/SSE1)
- [x] Fullscreen `GetDC`/`ReleaseDC` GDI surface interop
- [x] Freestanding MPEG-1 video + MP2 audio playback (`tools/hx_players/hxmpeg.c`)
- [ ] Optional MMX/SSE1 IDCT and motion compensation speedup for MPEG-1

### Direct3D 7 (3D Graphics)
- [x] Automatic GPU backend selection: GeForce2 MX (`NV11`), 3dfx Voodoo2 (`SST-2`), and Katmai SSE1 software fallback
- [x] 16bpp and 32bpp rendering, Z-buffer, alpha blending, hardware lighting, and T&L
- [x] Dual-TMU multitexturing
- [x] Hardware 8-bit stencil buffer (`Z24S8` on NV11 and software; Voodoo2 lacks hardware stencil)
- [x] StateBlocks (`ALL`, `PIXELSTATE`, `VERTEXSTATE`)
- [x] Mipmap chains with auto-LOD bilinear and trilinear filtering
- [x] S3TC / DXT1-DXT5 compressed textures (native linear on NV11, auto-decoded on Voodoo2 and software)
- [ ] Cubic environment mapping (NV11)
- [ ] Broader DirectX 7 SDK sample harness

### DirectSound & WinMM (Audio & Music)
- [x] DirectSound stereo software mixer (Katmai SSE1)
- [x] Independent `waveOutSetVolume` / `midiOutSetVolume` hardware controls and optional L/R swap (`HX_AUDIO_SWAP_LR=1`)
- [x] Independent PCM (`HX_AUDIO`) and MIDI (`HX_MIDI`) backend routing for dual-card setups
- [x] Sound Blaster 16 (`CT2230`) 16-bit 44.1 kHz & 8-bit 22 kHz stereo DMA, OPL3, CT1745 logarithmic volume, and zero-TSR `SB16INIT`
- [x] Roland `SCB-55` / MPU-401 hardware GM/GS MIDI with clean UART reset and all-notes-off on exit
- [x] Gravis UltraSound (`GUS Extreme`, `GUS MAX`, `GUS Classic`) GF1 wavetable and CS4231A support
- [x] Open-source `.SF2 -> .PAT` SoundFont pipeline (GeneralUser GS recommended) and optional MT-32/CM-32L SysEx mapping
- [ ] Freestanding Ogg Vorbis streaming

### DirectInput (Input)
- [x] PS/2 keyboard and mouse (immediate and buffered)
- [ ] USB HID keyboard, mouse, and gamepad support

### Core Runtime & Game Utilities
- [x] `HDPMI32` SSE1 support (`FXSAVE`/`FXRSTOR` per-thread switching)
- [x] RDTSC-calibrated high-resolution timers (`QueryPerformanceCounter`, `GetTickCount64`, `timeGetTime`)
- [x] Freestanding UTF-8/CJK TrueType bitmap font atlas (`Include/hxdosx/font_atlas.h` + `tools/bake_ttf_font`)
- [ ] Unified self-contained hardware init and IRQ/DMA management (no vendor DOS utilities like `ULTRINIT.EXE`)
- [ ] VS Code extension for one-click install of the toolchain, SDK headers/libs, DX7 templates, asset bakers, and QEMU run tasks

## Supported Hardware

Tested on the current physical bench (plus QEMU `-cpu pentium3` with `-device gus` and `-device sb16`):

| Category | Verified Hardware |
| :--- | :--- |
| CPU / RAM | Intel Pentium III 500 MHz (Katmai, MMX + SSE1, no SSE2), 384 MB SDRAM |
| Primary GPU | NVIDIA GeForce2 MX 64 MB AGP (`NV11 Rev B2`) |
| 3D Accelerator | 3dfx Voodoo2 12 MB PCI (`SST-2 / CVG`) |
| Audio + HW MIDI | Creative Sound Blaster 16 (`CT2230`, DSP v4.13) + Roland `SCB-55` (configured via `BLASTER`) |
| Wavetable Audio | Gravis UltraSound Extreme (GF1, onboard ES1688, configured via `ULTRASND`) |

## Using the SDK

Compile freestanding C11 with SSE1 enabled and SSE2 disabled, link against the HX import libs in `build/build_out/lib/`, and attach `DPMIST32.BIN` so the binary runs directly from DOS:

```powershell
clang -c mygame.c -o build\mygame.obj `
  -m32 -march=pentium3 -msse -mno-sse2 -O2 -std=c11 `
  -ffreestanding -fno-builtin -fno-stack-protector `
  -fno-exceptions -fno-asynchronous-unwind-tables -fno-unwind-tables `
  -mno-stack-arg-probe -mstackrealign `
  -IInclude -IInclude\hxdosx

clang build\mygame.obj `
  build\build_out\lib\dkrnl32.lib `
  build\build_out\lib\dddraw.lib `
  build\build_out\lib\d3dim700.lib `
  build\build_out\lib\winmm.lib `
  -o build\MYGAME.EXE -m32 -mconsole -nostdlib -Wl,-e,_main@0

build\build_out\bin\PEStub.exe -q -n -s build\MYGAME.EXE build\build_out\bin\DPMIST32.BIN
```

Examples and host tools live in `tools/`:
- Demos & tests: `hx_demo3d`, `hx_dx7boids`, `hx_stencil`, `hx_mipdxt`, `hx_fonttest`, `hx_voltest`, `hx_sb16init`
- Players: `hx_players/` (`hxmidi.c`, `hxmod.c`, `hxmpeg.c`)
- Asset bakers: `bake_sf2_pat` (`.SF2 -> .PAT`), `bake_ttf_font` (`.TTF -> .HXF`)

Runtime environment variables:

```text
HX_AUDIO=auto|gusmax|gus|sb16|none
HX_MIDI=auto|mpu|scb55|sb16|gm|mt32|ext
HX_AUDIO_SWAP_LR=0|1
HX_GM_CFG=C:\GM\GM.CFG
HX_MT32_CFG=C:\MT32\MT32.CFG
HX_NV11_SWDXT=0|1
BLASTER=A220 I5 D1 H5 P330 T6
ULTRASND=240,7,7,7,7
```

## Building from Source

Requires CMake (>= 3.21), GNU Make, UASM64, LLVM-MinGW (`clang`/`windres`), and JWlink/JWlib on `PATH`. All builds stay under `build/`; `Src/` and `SrcEmu/` remain clean.

```powershell
cmake -S . -B build -G "Unix Makefiles" `
  -DCMAKE_ASM_MASM_COMPILER=uasm64 `
  -DCMAKE_C_COMPILER=cc

cmake --build build                  # build/build_out/{bin,lib}
cmake --build build --target hx_zip  # HXRT, HXGUI, HXDEV, HXD16 under build/dist/

pwsh -File tests/verify_build.ps1    # artifact checks, headers, zero-SSE2 audit
pwsh -File tests/run_qemu_smoke.ps1  # FreeDOS + Pentium III runtime smoke tests
```

## Docs & Credits

- Backlog & roadmap: [`docs/TODO.md`](docs/TODO.md), [`docs/ROADMAP.md`](docs/ROADMAP.md)
- Build details: [`docs/BUILD.md`](docs/BUILD.md)
- Specs: [`D3D7_M4_SPEC.md`](docs/D3D7_M4_SPEC.md), [`NV11_DDRAW_SPEC.md`](docs/NV11_DDRAW_SPEC.md), [`GUS_MAX_SPEC.md`](docs/GUS_MAX_SPEC.md)
- Build rules: [`GEMINI.md`](GEMINI.md) ([English](GEMINI.en.md))
- Original upstream docs: [`Readme.txt`](Readme.txt), [`HXsrc.txt`](HXsrc.txt)

Built on **HX DOS Extender** by Japheth (Andreas Grech) and **JWlink/JWlib**. Tools include [`pl_mpeg`](https://github.com/phoboslab/pl_mpeg) (MIT) and [`stb_truetype`](https://github.com/nothings/stb) (MIT/PD).
