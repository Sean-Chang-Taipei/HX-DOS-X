cmake_minimum_required(VERSION 3.21)
message(STATUS ">>> Entering Src CMake pipeline...")

# ============================================================
# Host tools, DOS core, and utilities (all self-contained modules)
# ============================================================
add_subdirectory(PATCHPE)
add_subdirectory(MKIMP)
add_subdirectory(VESA32)
add_subdirectory(SB16)
add_subdirectory(HXGUIHLP)
add_subdirectory(EDITPE)
add_subdirectory(PESTUB)
add_subdirectory(SHRMZHDR)
add_subdirectory(HDPMI)
add_subdirectory(STUBS)
add_subdirectory(DPMILDR)
add_subdirectory(MZSUPP)
add_subdirectory(DPMI)
add_subdirectory(PATCHNE)
add_subdirectory(DOSX)
add_subdirectory(MZSUPP16)
add_subdirectory(NESUPP16)
add_subdirectory(HXLDR32)
add_subdirectory(SHDPMI)
add_subdirectory(HXHELP)

# Intentionally deferred (require external SDKs/toolchains outside this repo):
#   JHDPMI (Jemm jlm.inc), OWSUPP (OpenWatcom wasm), DOSXXX (MS link16 + kernel16.lib)
