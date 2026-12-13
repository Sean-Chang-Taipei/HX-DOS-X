cmake_minimum_required(VERSION 3.21)
project(COMDLG32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 COMDLG32.ASM，共 2 個 ASM）
# =====================================================================
set(COMDLG32_SOURCES
    DUMMIES.ASM
    COMDLG32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(COMDLG32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(COMDLG32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${COMDLG32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(COMDLG32_OBJ_LIST "")

foreach(asm_file ${COMDLG32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${COMDLG32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND COMDLG32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${COMDLG32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling COMDLG32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(COMDLG32_OBJS ALL DEPENDS ${COMDLG32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 comdlg32.dll 與 comdlg32.lib（依賴 dkrnl32）
# =====================================================================
set(COMDLG32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/comdlg32.dll")
set(COMDLG32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/comdlg32.lib")
set(DKRNL32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${COMDLG32_DLL_OUTPUT}" "${COMDLG32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${COMDLG32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/COMDLG32.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${COMDLG32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${COMDLG32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${COMDLG32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${COMDLG32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/COMDLG32.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking COMDLG32 into comdlg32.dll + comdlg32.lib and post-processing..."
)

add_custom_target(comdlg32_final ALL DEPENDS "${COMDLG32_DLL_OUTPUT}" "${COMDLG32_LIB_OUTPUT}")
add_dependencies(comdlg32_final dkrnl32_final PATCHPE)
