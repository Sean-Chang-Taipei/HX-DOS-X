cmake_minimum_required(VERSION 3.21)
project(MSACM32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 MSACM32.ASM，共 2 個 ASM）
# =====================================================================
set(MSACM32_SOURCES
    DUMMIES.ASM
    MSACM32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(MSACM32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(MSACM32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${MSACM32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(MSACM32_OBJ_LIST "")

foreach(asm_file ${MSACM32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${MSACM32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND MSACM32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${MSACM32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/MSAcm.INC"
        COMMENT "Assembling MSACM32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(MSACM32_OBJS ALL DEPENDS ${MSACM32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 msacm32.dll 與 msacm32.lib（依賴 dkrnl32.lib）
# =====================================================================
set(MSACM32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/msacm32.dll")
set(MSACM32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/msacm32.lib")
set(DKRNL32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${MSACM32_DLL_OUTPUT}" "${MSACM32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${MSACM32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/MSACM32.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${MSACM32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${MSACM32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${MSACM32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${MSACM32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/MSACM32.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking MSACM32 into msacm32.dll + msacm32.lib and post-processing..."
)

add_custom_target(msacm32_final ALL DEPENDS "${MSACM32_DLL_OUTPUT}" "${MSACM32_LIB_OUTPUT}")
add_dependencies(msacm32_final dkrnl32_final PATCHPE)
