cmake_minimum_required(VERSION 3.21)
cmake_policy(SET CMP0091 NEW)

project(HX_DOS_Project LANGUAGES ASM_MASM C)

# ============================================================
# 0. HX-DOS-X Hardware & Milestone Feature Toggles
# ============================================================
option(HX_ENABLE_HDPMI_SSE "Enable CR4.OSFXSR+OSXMMEXCPT in HDPMI for Pentium III SSE1 support" ON)
option(HX_ENABLE_RDTSC "Use C RDTSC high-precision timing engine in DKRNL32 (Milestone 1)" ON)
option(HX_ENABLE_FXSR "Enable 16-byte aligned FXSAVE/FXRSTOR thread context switching in DKRNL32" ON)
option(HX_ENABLE_SSE_MEMOPS "Use C Katmai SSE1 RtlMoveMemory/RtlFillMemory/RtlZeroMemory in DKRNL32" ON)
option(HX_ENABLE_GUS_HAL "Use C Unified GUS MAX / GF1 / SB16 Audio HAL in SB16.DLL (Milestone 2A)" ON)
option(HX_ENABLE_DSOUND_MIXER "Use C Katmai SSE1 multi-voice software mixer in DSOUND.DLL (Milestone 2C)" ON)
option(HX_ENABLE_DDRAW_ACCEL "Use C Katmai SSE1 DirectDraw blitter & fixes in DDDRAW.DLL (Milestone 3A)" ON)
option(HX_ENABLE_D3D7 "Build freestanding D3DIM700.DLL Direct3D 7 runtime (Milestone 4A)" ON)

# ============================================================
# 1. Toolchain detection and configuration
# ============================================================
get_filename_component(_hx_clang_dir "${CMAKE_C_COMPILER}" DIRECTORY)
if(NOT CMAKE_RC_COMPILER)
    find_program(CMAKE_RC_COMPILER NAMES windres windres.exe llvm-windres llvm-windres.exe
                 HINTS "${_hx_clang_dir}" REQUIRED)
endif()

if(NOT HX_JWLINK_PATH)
    find_program(HX_JWLINK_PATH NAMES jwlink jwlink.exe REQUIRED)
endif()
get_filename_component(_hx_jwlink_dir "${HX_JWLINK_PATH}" DIRECTORY)
if(NOT HX_JWLIB_PATH)
    find_program(HX_JWLIB_PATH NAMES jwlib jwlib.exe HINTS "${_hx_jwlink_dir}" REQUIRED)
endif()

set(UASM64          "${CMAKE_ASM_MASM_COMPILER}" CACHE FILEPATH "Path to UASM64 assembler" FORCE)
set(JWLINK          "${HX_JWLINK_PATH}"           CACHE FILEPATH "Path to JWlink linker"    FORCE)
set(WINDRES         "${CMAKE_RC_COMPILER}"        CACHE FILEPATH "Path to windres"          FORCE)
set(UASM_COMPILER   "${UASM64}"                   CACHE FILEPATH "UASM64 compiler alias"    FORCE)
set(JWLINK_COMPILER "${JWLINK}"                   CACHE FILEPATH "JWlink linker alias"      FORCE)
set(JWLIB_COMPILER  "${HX_JWLIB_PATH}"            CACHE FILEPATH "JWlib archiver alias"     FORCE)
set(CLANG_COMPILER  "${CMAKE_C_COMPILER}"         CACHE FILEPATH "Clang compiler alias"     FORCE)

message(STATUS "==============================================")
message(STATUS "HX DOS Extender - Unified Out-of-Source Build")
message(STATUS "  Host OS: ${CMAKE_HOST_SYSTEM_NAME}")
message(STATUS "  Assembler (UASM64): ${UASM_COMPILER}")
message(STATUS "  Compiler (Clang):   ${CLANG_COMPILER}")
message(STATUS "  Linker (JWlink):    ${JWLINK_COMPILER}")
message(STATUS "  Archiver (JWlib):   ${JWLIB_COMPILER}")
message(STATUS "  RC (windres):       ${WINDRES}")
message(STATUS "==============================================")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/build_out/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/build_out/lib")

set(CMAKE_ASM_MASM_FLAGS "-coff -Cx -nologo -D?FLAT=1 -D_WIN32=1 -nomlib -I${CMAKE_SOURCE_DIR}/Include")
set(DKRNL32_GLOBAL_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_KERNEL32_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_SOURCE_DIR}/SrcEmu/DKRNL32"
)

# ============================================================
# 2. Include paths
# ============================================================
set(HX_GLOBAL_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/Include" CACHE INTERNAL "")

# ============================================================
# 3. CMake module search path & C/ASM Mixed-Build Support
# ============================================================
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(HxMixedBuild)

string(JOIN " " _hx_cpu_flags_str ${HX_TARGET_CPU_FLAGS})
message(STATUS "==============================================")
message(STATUS "HX-DOS-X - Pentium III (Katmai) Hybrid Build")
message(STATUS "  Target C ISA:       ${_hx_cpu_flags_str}")
message(STATUS "  HDPMI SSE1 Enable:  ${HX_ENABLE_HDPMI_SSE}")
message(STATUS "  RDTSC Timing (M1):  ${HX_ENABLE_RDTSC}")
message(STATUS "  FXSR Context (M1.5): ${HX_ENABLE_FXSR}")
message(STATUS "  SSE1 Memops (M1.5): ${HX_ENABLE_SSE_MEMOPS}")
message(STATUS "  GUS Audio HAL (M2A): ${HX_ENABLE_GUS_HAL}")
message(STATUS "  DSOUND Mixer (M2C):  ${HX_ENABLE_DSOUND_MIXER}")
message(STATUS "  DDRAW Blitter (M3A): ${HX_ENABLE_DDRAW_ACCEL}")
message(STATUS "  Direct3D 7 (M4A):   ${HX_ENABLE_D3D7}")
message(STATUS "==============================================")

# ============================================================
# 4. Subdirectories
# ============================================================
add_subdirectory(Src)
add_subdirectory(SrcEmu)

# Cross-tree dependencies: Src/SB16, Src/HXGUIHLP, and Src/HXLDR32 depend on SrcEmu import libraries
add_dependencies(sb16_final dkrnl32_final)
add_dependencies(hxguihlp_final dkrnl32_final duser32_final dgdi32_final vesa32_final)
add_dependencies(HXLDR32 dkrnl32_final)

# ============================================================
# 5. Release packaging and install components (HXRT / HXGUI / HXDEV / HXD16)
# ============================================================
include(HxInstall)