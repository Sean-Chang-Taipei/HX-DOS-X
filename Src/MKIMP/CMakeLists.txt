cmake_minimum_required(VERSION 3.21)
project(MKIMP LANGUAGES NONE)

set(MKIMP_EXE_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mkimp.exe")
set(LOCAL_OBJ "${CMAKE_CURRENT_BINARY_DIR}/mkimp_direct.obj")

# =====================================================================
# 建置客製化編譯與鏈結串流（完全解耦，繼承全域外部注入變數）
# =====================================================================
add_custom_target(MKIMP ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    
    # 1. 動態調用全域 UASM 組譯器並正確繼承 CMAKE_ASM_MASM_FLAGS (含 -nomlib 旗標)
    COMMAND "${UASM_COMPILER}" ${CMAKE_ASM_MASM_FLAGS}
            -c -Fo "${LOCAL_OBJ}" "${CMAKE_CURRENT_SOURCE_DIR}/MKIMP.ASM"
    
    # 2. 動態調用全域指定之 Clang 進行標準 Win32 32-bit 連結
    COMMAND "${CLANG_COMPILER}" "${LOCAL_OBJ}"
            -o "${MKIMP_EXE_OUTPUT}" 
            -lkernel32 -lmsvcrt -mconsole -m32
            
    COMMENT "Compiling via UASM and Linking via dynamically injected Clang..."
    VERBATIM
)

set(HX_MKIMP_EXE "${MKIMP_EXE_OUTPUT}" CACHE INTERNAL "Path to MKIMP executable")