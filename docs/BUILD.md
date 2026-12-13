# Technical Build Guide & Architecture (`docs/BUILD.md`)

This document describes the modernized CMake build architecture for **HX DOS Extender**, design decisions made during migration from legacy NMake makefiles, `UASM64` compatibility adjustments, and full transparency on in-tree binaries, deferred modules, and verification scope.

---

## 1. Open-Source Toolchain Matrix

This fork compiles all self-contained host tools, Win32 emulation DLLs, and DOS/DPMI core binaries with open-source tools only:

| Tool | Role in Pipeline | Tested Version | Upstream Repository / Source | License |
| :--- | :--- | :--- | :--- | :--- |
| **CMake** | Configure, dependency graph, `--install`, `.zip` creation | `3.21+` | [Kitware/CMake](https://github.com/Kitware/CMake) | `BSD-3-Clause` |
| **GNU Make** | Build executor for `Unix Makefiles` | Scoop `make` | [GNU Make](https://www.gnu.org/software/make/) | `GPL-3.0` |
| **UASM64** | Single assembler across all targets (COFF, 16/32-bit OMF, `-mz`) | `v2.57` *(latest `v2.60`)* | [Terraspace/UASM](https://github.com/Terraspace/UASM) | `OWPL-1.0` |
| **LLVM-MinGW** | `cc.exe` (`Clang`/`LLD`) 32-bit linker + `windres.exe` RC compiler | `Clang/LLD 21.1.4` | [mstorsjo/llvm-mingw](https://github.com/mstorsjo/llvm-mingw) | `Apache-2.0` / `ISC` |
| **JWlink** + **JWlib** | DOS MZ, `format win pe hx`, `format win dpmi` linker & OMF librarian | `v2.0` *(latest `v2.0`)* | [Baron-von-Riedesel/jwlink](https://github.com/Baron-von-Riedesel/jwlink) | `OWPL-1.0` |

> **Why `UASM64` instead of `JWasm`?**
> Upstream [Baron-von-Riedesel/JWasm](https://github.com/Baron-von-Riedesel/JWasm) (`v2.21`) remains actively maintained by Japheth. However, standardizing on `UASM64` allows a single 64-bit host assembler to run cleanly in modern Windows x64 and CI/CD environments without requiring `JWasm` on `PATH` (note: we also removed redundant legacy `mkimp.exe -j` hooks from the 22 DLL targets so `mkimp` never probes for `jwasm.exe` during build).

---

## 2. Self-Bootstrapping & Out-of-Source Architecture

All build artifacts are isolated under `build/`, strictly enforcing the rules in [`GEMINI.md`](../GEMINI.md) ([`GEMINI.en.md`](../GEMINI.en.md)):

1. **Stage 0 — Host Tool Bootstrap (32-bit Win32 PE executables via `UASM64` + `Clang`)**
   * `Src/PATCHPE`: compiled with `Src/PATCHPE/patchpe.rc` + `patchpe.manifest` (`requestedExecutionLevel level="asInvoker"`) via `windres --target=pe-i386 -O coff` so 64-bit Windows does not block `PATCHPE.exe` under heuristic UAC Installer Detection.
   * `Src/MKIMP`: built standalone for `HXDEV` packaging (`mkimp.exe` is **not** invoked during the DLL build).
   * `Src/EDITPE` (`EditPE.exe`, `ExtrMZ.exe`), `Src/PESTUB` (`PEStub.exe`), `Src/SHRMZHDR` (`SetMZHdr.exe`, `ShrMZHdr.exe`): linked against MinGW `msvcrt`/`kernel32` using tiny out-of-source C shims (`int errno = 0;` / `void _setargv(void) {}` generated in `build/Src/...`) and `-Wl,-e,_mainCRTStartup` where needed so upstream `.ASM` files remain unmodified.
2. **Stage 1 — DOS Core, Stubs & Support Libraries**
   * `Src/HDPMI`: assembles 28–29 OMF modules per variant, archives with `jwlib -q -b -n`, links with `jwlink`, and post-processes with our freshly built `EditPE.exe` + `PEStub.exe` (for `HDPMI32.EXE`, `HDPMI16.EXE`, `HDPMI32i.EXE`, `HDPMI16i.EXE`, `HDPMI32n.EXE`, `HDPMI16n.EXE`, `HDPMIST.EXE`) or `SetMZHdr.exe` + `ExtrMZ.exe` to generate `HDPMI32.INC` and `HDPMI16.INC` under `build/Src/HDPMI/STUB{32,16}/`.
   * `Src/STUBS`: produces `DPMIST32.BIN`, `DPMIST16.BIN`, `LOADPE.BIN`, `LOADPXNR.BIN`, `LOADPERO.BIN`, and `LOADPEX.BIN` (consuming generated `HDPMI32.INC`).
   * `Src/DPMILDR`: builds `LIB16/LDR16.lib` and all loader/stub binaries (`DPMILD32.EXE`, `DPMILD32.BIN`, `HDLD32.BIN`, `DPMILD16.EXE`, `DPMILD16.BIN`, `HDLD16.BIN`, plus non-LFN `NOLFN32/DPMILD32.EXE`).
   * `Src/MZSUPP`, `Src/MZSUPP16`, `Src/NESUPP16`, `Src/DPMI`, `Src/PATCHNE`, `Src/DOSX`: assemble 16/32-bit OMF modules (`JMPPM32.LIB` + `.OBJ`s) and standalone DOS MZ tools (including `DOSX.EXE`, `DOSXv.EXE`, and `WIN386.EXE`).
3. **Stage 2 — Win32 Emulation & Helper DLLs + Mixed PE Tools**
   * **23 DLLs + 22 COFF Import Libraries** (`Src/VESA32`, `Src/SB16`, `Src/HXGUIHLP`, and 20 `SrcEmu/*` modules): assembled with `UASM64 -coff -nomlib`, linked with `clang -shared -m32 -nostdlib -Wl,--out-implib,...`, and converted from `PE` to HX `PX` format by our bootstrapped `PATCHPE.exe` (`NTLFNHLP` has no exports and produces `ntlfnhlp.dll` only).
   * `Src/HXLDR32`: `HXLDRSTB.EXE` (`-mz`) + `HXLDR32.EXE` (linked via `Clang` against `dkrnl32.lib` because `JWlink` raises `E3009` on LLVM/LLD short COFF import archives, then attached to `HXLDRSTB.EXE` using `PEStub.exe -q -n -s`).
   * `Src/SHDPMI`, `Src/HXHELP`: linked via `JWlink` (`SHDPMI.EXE`, `HXHELP.EXE`, and 16-bit NE `HXHELP16.EXE` via `format win dpmi`).

### Output Layout

```text
build/
├── build_out/
│   ├── bin/          # 60 runtime DLLs, EXEs, and DOS .BIN stubs
│   └── lib/          # 23 import libraries (22 COFF .lib + OMF JMPPM32.LIB)
├── Src/              # Per-module .obj, .map, response files, generated HDPMI*.INC, NOLFN32/
├── SrcEmu/           # Per-DLL .obj and out-of-source .def/.rc intermediates
└── dist/             # Created on demand by --target hx_dist / hx_zip
    ├── HXRT/   (.zip)
    ├── HXGUI/  (.zip)
    ├── HXDEV/  (.zip)
    └── HXD16/  (.zip)
```

---

## 3. Detailed Build & Packaging Commands

No developer-machine paths are hardcoded anywhere in the repository.

#### Option A — Tools on `PATH` (Recommended for Local Development)

When `make`, `uasm64`, `cc`/`windres` (LLVM-MinGW), and `jwlink`/`jwlib` are on your `PATH`, the top-level `CMakeLists.txt` resolves `windres`, `jwlink`, and `jwlib` automatically (all subdirectories still inherit top-level variables with zero `find_program` calls):

```powershell
cmake -S . -B build -G "Unix Makefiles" `
  -DCMAKE_ASM_MASM_COMPILER=uasm64 `
  -DCMAKE_C_COMPILER=cc
```

#### Option B — Explicit `-D` Path Overrides (Recommended for CI/CD or Multiple Toolchains)

To pin exact binaries without relying on `PATH` lookup order:

```powershell
cmake -S . -B build -G "Unix Makefiles" `
  -DCMAKE_MAKE_PROGRAM="<PATH_TO_MAKE>" `
  -DCMAKE_ASM_MASM_COMPILER="<PATH_TO_UASM64>" `
  -DCMAKE_C_COMPILER="<PATH_TO_LLVM_MINGW_CC>" `
  -DCMAKE_RC_COMPILER="<PATH_TO_LLVM_MINGW_WINDRES>" `
  -DHX_JWLINK_PATH="<PATH_TO_JWLINK>"
```

*(Optional: `-DHX_JWLIB_PATH="<PATH_TO_JWLIB>"` can also be set explicitly; otherwise it is discovered alongside `HX_JWLINK_PATH`.)*

#### Build & Packaging

```powershell
# Full build
cmake --build build

# Assemble 4 release folders (build/dist/{HXRT,HXGUI,HXDEV,HXD16})
cmake --build build --target hx_dist

# Assemble folders AND create .zip archives (via CMake's built-in tar --format=zip)
cmake --build build --target hx_zip

# (Optional) Install a single component to a custom prefix
cmake --install build --prefix "<STAGING_DIR>/HXRT" --component HXRT
```

Valid component names for `--component` are `HXRT`, `HXGUI`, `HXDEV`, and `HXD16` (defined in [`cmake/HxInstall.cmake`](../cmake/HxInstall.cmake)).

---

## 4. `UASM64` Compatibility Notes & Upstream `.ASM` Changes

Globally, `UASM64` is invoked with `-nomlib` to prevent macro name collisions with `Include/macros.inc`.

Across the entire codebase, only **7 minimal upstream `.ASM` edits** were needed to build cleanly with **0 warnings / 0 errors** on `UASM v2.57`:

| File | Original | Updated | Reason |
| :--- | :--- | :--- | :--- |
| [`Src/HDPMI/HDPMI.ASM`](../Src/HDPMI/HDPMI.ASM) | `struct` nested inside `proc` | Moved `struct` outside `proc` | UASM v2.57 rejects `struct` inside procedures |
| [`SrcEmu/DKRNL32/HHEAP.ASM`](../SrcEmu/DKRNL32/HHEAP.ASM) | `{khmutex, ...}` | `<offset khmutex, ...>` | `{...}` triggers UASM AVX-512 EVEX parser (`Error A2280`) |
| [`SrcEmu/DKRNL32/SETCTRLH.ASM`](../SrcEmu/DKRNL32/SETCTRLH.ASM) | `and byte ptr @flat:[_CTRLBREAKVAR], not _CTRLBREAKFLAG` | `... byte ptr (not _CTRLBREAKFLAG)` | Same UASM `imm8` range check (`_CTRLBREAKFLAG = 80h`) |
| [`Src/HDPMI/PAGEMGR.ASM`](../Src/HDPMI/PAGEMGR.ASM) | `and fHost, not (FH_XMS or FH_XMS30)` | `and fHost, (not (FH_XMS or FH_XMS30)) and 0FFh` | Bit 7 (`80h`) causes `not` to sign-extend in 16-bit evaluation (`Error A2048`) |
| [`Src/DPMILDR/DPMILDR.ASM`](../Src/DPMILDR/DPMILDR.ASM) | `and byte ptr [wErrMode+1], not HBSEM_NOOPENFILEBOX` | `... (not HBSEM_NOOPENFILEBOX) and 0FFh` | Same UASM `imm8` range check (`HBSEM_NOOPENFILEBOX = 80h`) |
| [`Src/HXHELP/HXHELP.ASM`](../Src/HXHELP/HXHELP.ASM) | `and byte ptr ds:[4Fh], not 80h` | `... (not 80h) and 0FFh` | Same UASM `imm8` range check |
| [`Src/DPMI/DPMI.ASM`](../Src/DPMI/DPMI.ASM) | `ifdef __JWASM__` using `es:[40000000h]` | Kept `mov edx, 40000000h` / `mov ax, es:[edx]` | UASM64 predefines `__JWASM__` but rejects 32-bit direct disp in `USE16` (`Error A2058`) |

*(Note: `SrcEmu/VERSION/VERSION_lld.DEF` is generated out-of-source in `build/SrcEmu/VERSION/` to quote `LIBRARY "VERSION.DLL"`, avoiding LLD's reserved keyword error on `VERSION` without editing `SrcEmu/VERSION/VERSION.DEF`.)*

---

## 5. Transparency Audit: In-Tree Binaries & Deferred Modules

### Pre-existing Upstream Binaries in Repository
Zero external `HXDEV` archives are required. The upstream `v2.24` source tree itself includes 6 prebuilt binary files; **only one 2.8 KB library** is linked during compilation:

| In-Tree File | Size | Build Usage | Explanation |
| :--- | ---: | :--- | :--- |
| `SrcEmu/DUSER32/LIBCOFF/libc32u.lib` | 2,876 B | **Linked** by `DUSER32` & `SHDPMI` | Supplies stdcall `_vsprintf@12` (`OUTPUT.OBJ`, `SPRINTF.OBJ`, `TRANSTAB.OBJ`) from Japheth's separate `libc32` project (sources not in HX repo). |
| `Src/HXHELP/TRAP/hx.trp`, `hx16.trp` | 16,647 B ea. | **Packaged only** (`hx_dist`) | OpenWatcom debugger trap plugins (upstream `Src/HXHELP/Makefile` notes trap sources live under copyrighted `\WATCOM\TRP_SRC`). |
| `SrcEmu/DUSER32/LIBOMF/*.obj` | 216–1,341 B | **Unused** | Legacy OMF equivalents of `libc32u.lib`. |

### Intentionally Deferred / Excluded Directories (4 of 44)

| Directory | Reason Excluded |
| :--- | :--- |
| `SrcEmu/WSOCK32` | Disabled in upstream `SrcEmu/MAKEFILE`; requires external OpenWatcom Watt-32 static library (`wattcpwf.lib`). |
| `Src/JHDPMI` | JLoad module (JLM); requires external Jemm SDK header `jlm.inc` (`-I\projects\jemm\include`). |
| `Src/OWSUPP` | OpenWatcom C startup objects; requires OpenWatcom's `wasm` assembler. |
| `Src/DOSXXX` | Legacy 16-bit OS/2 NE emulation; requires legacy MS 16-bit `link16.exe` and external `kernel16.lib`. |

---

## 6. Verification Scope & Next Steps

* **Verified on Windows 64-bit host**:
  * Clean-from-zero configure + full build + `hx_zip` packaging (`build/` deleted beforehand, `jwasm.exe` absent from `PATH`), completing with **0 warnings and 0 errors** and **0 generated leftovers** in `Src/` or `SrcEmu/`.
  * Reproducibility check confirming identical file counts (`60` `bin/`, `23` `lib/`, `182` packaged files across 4 dist folders/zips), identical byte sizes, and bit-for-bit identical SHA-256 across all non-timestamped outputs.
  * **Static & Host-Tool Verification**: 148 automated checks covering artifact counts (`60` `bin/`, `23` `lib/`, `4` dist folders + `.zip`s), out-of-source cleanliness, binary headers (`MZ`/`PE`/`PX`/`NE`/`HDPMI*.INC`/OMF), and functional host-tool round-trips (`EditPE`, `ExtrMZ`, `PEStub`, `PATCHPE`, `SetMZHdr`, `ShrMZHdr`, `mkimp`, `HXLDR32`).
  * **DOS Runtime Verification (`QEMU + FreeDOS 1.3`)**: End-to-end headless smoke test in `qemu-system-i386 -machine pc -cpu pentium -m 32` booting official FreeDOS 1.3, loading freshly built `HDPMI32.EXE`, querying `DPMI.EXE` (`vendor: 'HDPMI', version: 3.24`, `cpu: 05`), and executing a freshly compiled 32-bit Win32 PE console test linked against `dkrnl32.lib` via `DPMILD32.EXE` + `DKRNL32.DLL`.
* **Planned / Next Steps**:
  * GitHub Actions workflow automating clean builds, verification, and release artifact uploads.
