cmake_minimum_required(VERSION 3.21)
project(PATCHPE LANGUAGES ASM_MASM)

# 1. 宣告 Target 並正確繼承全域旗標
add_library(PATCHPE_OBJ OBJECT patchPE.asm)
target_compile_options(PATCHPE_OBJ PRIVATE ${CMAKE_ASM_MASM_FLAGS} "-I${CMAKE_CURRENT_SOURCE_DIR}")

set(PATCHPE_EXE_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/PATCHPE.exe")
set(PATCHPE_RES_OBJ "${CMAKE_CURRENT_BINARY_DIR}/patchpe_res.obj")

# 2. 編譯 UAC asInvoker Manifest 資源（避免 Windows 將 PATCHPE.exe 誤判為安裝程式而拒絕執行）
add_custom_command(
    OUTPUT "${PATCHPE_RES_OBJ}"
    COMMAND "${WINDRES}" --target=pe-i386 -O coff
            -I "${CMAKE_CURRENT_SOURCE_DIR}"
            -i "${CMAKE_CURRENT_SOURCE_DIR}/patchpe.rc"
            -o "${PATCHPE_RES_OBJ}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/patchpe.rc" "${CMAKE_CURRENT_SOURCE_DIR}/patchpe.manifest"
    COMMENT "Compiling UAC asInvoker manifest resource for PATCHPE.exe..."
    VERBATIM
)

# 3. 動態調用全域外部注入的 Clang 鏈結標準 Win32 32-bit 執行檔（含 CRT _mainCRTStartup 與 Manifest）
add_custom_command(
    OUTPUT "${PATCHPE_EXE_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${CLANG_COMPILER}" $<TARGET_OBJECTS:PATCHPE_OBJ> "${PATCHPE_RES_OBJ}"
            -o "${PATCHPE_EXE_OUTPUT}"
            -lkernel32 -lmsvcrt -mconsole -m32
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS PATCHPE_OBJ "${PATCHPE_RES_OBJ}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking PATCHPE.exe via dynamically injected Clang..."
    VERBATIM
)

add_custom_target(PATCHPE ALL DEPENDS "${PATCHPE_EXE_OUTPUT}")
set(HX_PATCHPE_EXE "${PATCHPE_EXE_OUTPUT}" CACHE INTERNAL "Path to PATCHPE executable")
