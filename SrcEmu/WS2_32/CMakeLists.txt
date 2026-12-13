cmake_minimum_required(VERSION 3.21)
project(WS2_32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單
# =====================================================================
set(WS2_32_SOURCES
    WS2_32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(WS2_32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(WS2_32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${WS2_32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(WS2_32_OBJ_LIST "")

foreach(asm_file ${WS2_32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${WS2_32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND WS2_32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${WS2_32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling WS2_32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(WS2_32_OBJS ALL DEPENDS ${WS2_32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 ws2_32.dll 與 ws2_32.lib（依賴 dkrnl32.lib）
# =====================================================================
set(WS2_32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ws2_32.dll")
set(WS2_32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/ws2_32.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${WS2_32_DLL_OUTPUT}" "${WS2_32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${WS2_32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/WS2_32.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${WS2_32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${WS2_32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${WS2_32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${WS2_32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/WS2_32.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking WS2_32 into ws2_32.dll + ws2_32.lib and post-processing..."
)

add_custom_target(ws2_32_final ALL DEPENDS "${WS2_32_DLL_OUTPUT}" "${WS2_32_LIB_OUTPUT}")
add_dependencies(ws2_32_final dkrnl32_final PATCHPE)
