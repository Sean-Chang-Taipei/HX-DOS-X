cmake_minimum_required(VERSION 3.21)
project(DCIMAN32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 DCIMAN32.ASM，共 3 個 ASM）
# =====================================================================
set(DCIMAN32_SOURCES
    SURFACE.ASM
    WINWATCH.ASM
    DCIMAN32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DCIMAN32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DCIMAN32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DCIMAN32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DCIMAN32_OBJ_LIST "")

foreach(asm_file ${DCIMAN32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DCIMAN32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DCIMAN32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DCIMAN32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DCIDDI.INC"
        COMMENT "Assembling DCIMAN32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(DCIMAN32_OBJS ALL DEPENDS ${DCIMAN32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 dciman32.dll 與 dciman32.lib（依賴 dkrnl32 + duser32 + dddraw）
# =====================================================================
set(DCIMAN32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dciman32.dll")
set(DCIMAN32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dciman32.lib")
set(DKRNL32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DUSER32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib")
set(DDDRAW_LIB_INPUT    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dddraw.lib")

add_custom_command(
    OUTPUT "${DCIMAN32_DLL_OUTPUT}" "${DCIMAN32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DCIMAN32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/DCIMAN32.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${DUSER32_LIB_INPUT}"
            "${DDDRAW_LIB_INPUT}"
            -o "${DCIMAN32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DCIMAN32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DCIMAN32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DCIMAN32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/DCIMAN32.DEF" "${DKRNL32_LIB_INPUT}" "${DUSER32_LIB_INPUT}" "${DDDRAW_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DCIMAN32 into dciman32.dll + dciman32.lib and post-processing..."
)

add_custom_target(dciman32_final ALL DEPENDS "${DCIMAN32_DLL_OUTPUT}" "${DCIMAN32_LIB_OUTPUT}")
add_dependencies(dciman32_final dkrnl32_final duser32_final dddraw_final PATCHPE)
