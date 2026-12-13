cmake_minimum_required(VERSION 3.21)
project(VESA32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 VESA32.ASM，共 12 個 ASM）
# =====================================================================
set(VESA32_SOURCES
    GETVMODE.ASM
    INIT.ASM
    MOUSEGFX.ASM
    SAVEREST.ASM
    SETDISP.ASM
    SETPAL.ASM
    SETVMODE.ASM
    SRCHMODE.ASM
    VESAINFO.ASM
    VESAOPT.ASM
    VIDEOMEM.ASM
    VESA32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(VESA32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_VESA32_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(VESA32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${VESA32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(VESA32_OBJ_LIST "")

foreach(asm_file ${VESA32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${VESA32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND VESA32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${VESA32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/EQUATES.INC"
        COMMENT "Assembling VESA32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(VESA32_OBJS ALL DEPENDS ${VESA32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 vesa32.dll 與 vesa32.lib
# =====================================================================
set(VESA32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/vesa32.dll")
set(VESA32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/vesa32.lib")

add_custom_command(
    OUTPUT "${VESA32_DLL_OUTPUT}" "${VESA32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${VESA32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/VESA32.DEF"
            -o "${VESA32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${VESA32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${VESA32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${VESA32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/VESA32.DEF" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking VESA32 into vesa32.dll + vesa32.lib and post-processing..."
)

add_custom_target(vesa32_final ALL DEPENDS "${VESA32_DLL_OUTPUT}" "${VESA32_LIB_OUTPUT}")
add_dependencies(vesa32_final PATCHPE)
