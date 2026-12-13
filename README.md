# HX-DOS-X — Pentium III Hybrid C/ASM Optimization Fork

**HX-DOS-X** is derived from **HX-DOS-CMake (v2.24)** and preserves its 100% open-source, self-bootstrapping, strict out-of-source CMake build pipeline while progressively optimizing high-level Win32 emulation DLLs in freestanding C (`Clang` with `-m32 -march=pentium3 -msse -mno-sse2`).

* **Target Hardware**: Intel Pentium III 500MHz (Katmai, SSE1 only), 384MB RAM, NVIDIA GeForce2 MX 64MB AGP, 3dfx Voodoo2 12MB, Gravis Ultrasound MAX, 8GB CF IDE.
* **Current Milestones**:
  * **M0**: C/ASM mixed-build infrastructure (`cmake/HxMixedBuild.cmake`), freestanding headers (`Include/hxdosx/`), and HDPMI32 SSE1 enablement (`CR4.OSFXSR` + `CR4.OSXMMEXCPT`).
  * **M1**: Calibrated C RDTSC timing engine (`SrcEmu/DKRNL32/hx_rdtsc.c`) accelerating `QueryPerformanceCounter`, `QueryPerformanceFrequency`, `GetTickCount`, `GetTickCount64`, and `WINMM` `timeGetTime`.
* See **[`docs/ROADMAP.md`](docs/ROADMAP.md)** for the full architecture and Milestones 0–4 plan.

## Why This Fork Exists

In upstream [`Readme.txt`](Readme.txt), building HX from source traditionally required:
> *"JWasm, JWlink, JWlib, a make utility and the HX development package (HXDEV)."*

Depending on a prebuilt `HXDEV` release just to compile HX creates a circular bootstrap dependency and relies on legacy NMake scripts that mix build intermediates into source directories. That workflow is awkward for modern developers and difficult to run cleanly in automated CI/CD pipelines.

This fork resolves those bottlenecks while keeping source-level changes to upstream `.ASM` files to the bare minimum:

* **No External `HXDEV` Prebuilt Package Required** — Host PE/MZ utilities (`PATCHPE`, `mkimp`, `EditPE`, `ExtrMZ`, `PEStub`, `SetMZHdr`, `ShrMZHdr`) and generated HDPMI binary includes (`HDPMI32.INC`, `HDPMI16.INC`) are built from the repository's own source tree in a single CMake pass.
* **100% Open-Source Toolchain** — Powered by **CMake**, **GNU Make**, **UASM64**, **LLVM-MinGW** (`Clang`/`LLD`/`windres`), and **JWlink**/**JWlib** — no proprietary Microsoft MASM/LINK/NMake binaries and no hidden `JWasm` dependency.
* **Strict Out-of-Source Isolation** — `Src/` and `SrcEmu/` stay completely untouched by `.obj`, `.lst`, `.map`, `.tmp`, `.dll`, or `.lib` outputs; every intermediate and artifact lives under `build/`.
* **Reproducible 4-Package Release Generation** — Produces both standalone release directories and `.zip` archives matching the official `HXRT`, `HXGUI`, `HXDEV`, and `HXD16` distributions using CMake's built-in `tar --format=zip`.

---

## Quick Start (Windows Host)

> [!NOTE]
> All tools below are open-source. When they are available on your `PATH`, the minimal configure command works out of the box; explicit `-D` path overrides are also supported (see [`docs/BUILD.md`](docs/BUILD.md)).

### 1. Prerequisites

| Tool | Role | Project / License |
| :--- | :--- | :--- |
| **CMake** (`>= 3.21`) | Build orchestration, `--install`, built-in `.zip` creation | [cmake.org](https://cmake.org/) (`BSD-3-Clause`) |
| **GNU Make** | Drives `Unix Makefiles` generator (can be swapped for Ninja) | [gnu.org/software/make](https://www.gnu.org/software/make/) (`GPL-3.0`) |
| **UASM64** | 64-bit host assembler for COFF, 16/32-bit OMF, and `-mz` DOS stubs | [Terraspace/UASM](https://github.com/Terraspace/UASM) (`OWPL-1.0`) |
| **LLVM-MinGW** | `cc.exe` (`Clang`/`LLD`) & `windres.exe` for x86 PE host tools and 23 Win32 DLLs | [mstorsjo/llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (`Apache-2.0` / `ISC`) |
| **JWlink** + **JWlib** | DOS MZ, DOS-PE (`format win pe hx`), 16-bit NE linker & OMF archiver (`jwlib.exe` alongside `jwlink.exe`) | [Baron-von-Riedesel/jwlink](https://github.com/Baron-von-Riedesel/jwlink) (`OWPL-1.0`) |

Ensure `make.exe`, `uasm64.exe`, `cc.exe`/`windres.exe`, and `jwlink.exe`/`jwlib.exe` are in your `PATH`.

### 2. Configure

```powershell
cmake -S . -B build -G "Unix Makefiles" `
  -DCMAKE_ASM_MASM_COMPILER=uasm64 `
  -DCMAKE_C_COMPILER=cc
```

*(CMake automatically resolves `make`, `windres`, `jwlink`, and `jwlib` at the top level while keeping all subdirectory `CMakeLists.txt` files free of `find_program`. For multi-toolchain machines or CI/CD, see [`docs/BUILD.md`](docs/BUILD.md) for explicit `-D` path override flags.)*

### 3. Build All Binaries

```powershell
cmake --build build
```

* Executables, DLLs, and DOS stubs are output to `build/build_out/bin/` (60 files).
* Import libraries and `JMPPM32.LIB` are output to `build/build_out/lib/` (23 files).

### 4. Package the Four Release Distributions

Generate the four standalone release folders under `build/dist/`:

```powershell
cmake --build build --target hx_dist
```

Generate both the folders and their `.zip` archives (`build/dist/*.zip`) with no external archiver needed:

```powershell
cmake --build build --target hx_zip
```

| Package | Folder (`build/dist/`) | Archive | Files | Contents |
| :--- | :--- | :--- | ---: | :--- |
| **`HXRT`** | `HXRT/` | `HXRT.zip` | 40 | Core 32-bit runtime DLLs, `HDPMI*`, `DPMILD*`, `HXLDR32`, `DPMI`, `DOC/`, `UNSUPP/` |
| **`HXGUI`** | `HXGUI/` | `HXGUI.zip` | 26 | GUI, audio, DirectDraw/Input/Sound, `SB16`, `WINMM`, `WS2_32`, `DOC/` |
| **`HXDEV`** | `HXDEV/` | `HXDEV.zip` | 103 | Stub `.BIN`s, PE/MZ build tools, `INCLUDE/` (incl. generated `HDPMI*.INC`), `LIB/`, `LIBOMF/`, `OWSUPP/WDSupp/` |
| **`HXD16`** | `HXD16/` | `HXD16.zip` | 13 | 16-bit loader stubs, `PATCHNE.EXE`, `Lib16/*.OBJ`, `OWSupp16/HXHP16.EXE` & `hx16.trp` |

---

## Documentation

* **[`docs/BUILD.md`](docs/BUILD.md)** — Detailed architecture, self-bootstrapping dependency graph, `UASM64` compatibility notes, full transparency audit of in-tree upstream binaries & deferred optional modules, and verification status.
* **[`Readme.txt`](Readme.txt)** & **[`HXsrc.txt`](HXsrc.txt)** — Original upstream documentation preserved intact.
* **[`GEMINI.md`](GEMINI.md)** / **[`GEMINI.en.md`](GEMINI.en.md)** — Strict out-of-source build rules enforced throughout this migration (`GEMINI.md` is the original Traditional Chinese rule file tested in practice; `GEMINI.en.md` is its English reference translation).

---

## Acknowledgments

* **Japheth (Andreas Grech)** and the upstream **[Baron-von-Riedesel/HX](https://github.com/Baron-von-Riedesel/HX)** project for creating and actively maintaining HX DOS Extender, as well as **JWasm** and **JWlink/JWlib** that power the DOS ecosystem.
* **Google Gemini (Antigravity)** for rapid dependency-tree analysis and CMake refactoring support, accelerating an effort that the fork maintainer began in spare time back in January 2025.
