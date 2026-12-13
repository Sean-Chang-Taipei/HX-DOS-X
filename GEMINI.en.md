> **Note:** This document is an English reference translation of [`GEMINI.md`](GEMINI.md). The Traditional Chinese [`GEMINI.md`](GEMINI.md) is the exact rule file tested and enforced during the CMake build-system migration.

# HX-DOS Project Build & Refactoring Rules

The following rules apply to all build scripts and refactoring work in this repository and must be strictly followed:

## 1. Strict Out-of-Source Build Isolation
- `Src/` and `SrcEmu/` are pure source trees. **Never generate `.obj`, `.lst`, `.dll`, `.lib`, `.map`, `.bak`, `.err`, or any other build artifacts inside any source directory.**
- All intermediate object files (`.obj`) must be placed under `${CMAKE_CURRENT_BINARY_DIR}` (the corresponding subdirectory under `build/`).
- All final binary outputs must be written exclusively to:
  - Executables, DLLs, and DOS stubs: `build/build_out/bin/` (`${CMAKE_RUNTIME_OUTPUT_DIRECTORY}`)
  - Static and import libraries: `build/build_out/lib/` (`${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}`)

## 2. Toolchain `WORKING_DIRECTORY` Isolation
- When invoking `uasm64`, `clang`, `mkimp.exe`, `PATCHPE.exe`, `windres`, `jwlink`, `jwlib`, or other build tools, `WORKING_DIRECTORY` must be set to `${CMAKE_CURRENT_BINARY_DIR}` (or a variant subdirectory inside it) or `${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}` — **never** `${CMAKE_CURRENT_SOURCE_DIR}` — to prevent tools from leaving residual files inside source folders.

## 3. Existing Toolchain Rules
1. **No Hardcoded Toolchain Paths & No `find_program` in Subdirectories**
   - Do not hardcode toolchain paths or call `find_program` in any subdirectory `CMakeLists.txt`.
   - Every subdirectory inherits toolchain variables injected by the top-level `CMakeLists.txt` (such as `UASM64`, `UASM_COMPILER`, `JWLINK`, `JWLINK_COMPILER`, `JWLIB_COMPILER`, `WINDRES`, `CMAKE_C_COMPILER`, `CLANG_COMPILER`, etc.).
2. **UASM64 Assembly Rules**
   - Always pass `-nomlib` when invoking `UASM64` to prevent built-in macros from colliding with `Include/macros.inc`.
   - Never use `|| true` (or any similar construct) to mask assembly errors.
3. **Clang Linking Rules for System Emulation DLLs**
   - When linking Win32 system emulation DLLs (such as `dkrnl32.dll`) with Clang, always pass `-nostdlib` to block MinGW's bundled `libkernel32.a` and prevent duplicate symbol definitions.
