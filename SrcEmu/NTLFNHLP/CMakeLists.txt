cmake_minimum_required(VERSION 3.21)
project(NTLFNHLP LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 NTLFNHLP.ASM，共 2 個 ASM）
# =====================================================================
set(NTLFNHLP_SOURCES
    INT21LFN.ASM
    NTLFNHLP.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(NTLFNHLP_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(NTLFNHLP_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${NTLFNHLP_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(NTLFNHLP_OBJ_LIST "")

foreach(asm_file ${NTLFNHLP_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${NTLFNHLP_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND NTLFNHLP_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${NTLFNHLP_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling NTLFNHLP: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(NTLFNHLP_OBJS ALL DEPENDS ${NTLFNHLP_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 ntlfnhlp.dll（NTLFNHLP.DEF 無 EXPORTS）
# =====================================================================
set(NTLFNHLP_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ntlfnhlp.dll")

add_custom_command(
    OUTPUT "${NTLFNHLP_DLL_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${NTLFNHLP_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/NTLFNHLP.DEF"
            -o "${NTLFNHLP_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${NTLFNHLP_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${NTLFNHLP_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/NTLFNHLP.DEF" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking NTLFNHLP into ntlfnhlp.dll and post-processing..."
)

add_custom_target(ntlfnhlp_final ALL DEPENDS "${NTLFNHLP_DLL_OUTPUT}")
add_dependencies(ntlfnhlp_final PATCHPE)
