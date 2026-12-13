cmake_minimum_required(VERSION 3.21)
project(HXGUIHLP LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單
# =====================================================================
set(HXGUIHLP_SOURCES
    HXGUIHLP.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(HXGUIHLP_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_ML
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(HXGUIHLP_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${HXGUIHLP_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(HXGUIHLP_OBJ_LIST "")

foreach(asm_file ${HXGUIHLP_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${HXGUIHLP_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND HXGUIHLP_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${HXGUIHLP_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/HXGUIHLP.INC"
        COMMENT "Assembling HXGUIHLP: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(HXGUIHLP_OBJS ALL DEPENDS ${HXGUIHLP_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 hxguihlp.dll 與 hxguihlp.lib
# =====================================================================
set(HXGUIHLP_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/hxguihlp.dll")
set(HXGUIHLP_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/hxguihlp.lib")
set(DKRNL32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DUSER32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib")
set(DGDI32_LIB_INPUT    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dgdi32.lib")
set(VESA32_LIB_INPUT    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/vesa32.lib")

add_custom_command(
    OUTPUT "${HXGUIHLP_DLL_OUTPUT}" "${HXGUIHLP_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${HXGUIHLP_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/HXGUIHLP.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${DUSER32_LIB_INPUT}"
            "${DGDI32_LIB_INPUT}"
            "${VESA32_LIB_INPUT}"
            -o "${HXGUIHLP_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${HXGUIHLP_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${HXGUIHLP_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${HXGUIHLP_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/HXGUIHLP.DEF" "${DKRNL32_LIB_INPUT}" "${DUSER32_LIB_INPUT}" "${DGDI32_LIB_INPUT}" "${VESA32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking HXGUIHLP into hxguihlp.dll + hxguihlp.lib and post-processing..."
)

add_custom_target(hxguihlp_final ALL DEPENDS "${HXGUIHLP_DLL_OUTPUT}" "${HXGUIHLP_LIB_OUTPUT}")
add_dependencies(hxguihlp_final vesa32_final PATCHPE)
