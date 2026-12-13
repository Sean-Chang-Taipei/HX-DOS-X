cmake_minimum_required(VERSION 3.21)
project(SHELL32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 SHELL32.ASM，共 10 個 ASM）
# =====================================================================
set(SHELL32_SOURCES
    DRAGDROP.ASM
    EXTRICON.ASM
    IDLIST.ASM
    SHEXEC.ASM
    SHFILE.ASM
    SHFOLDER.ASM
    SHICON.ASM
    SHMALLOC.ASM
    UTILS.ASM
    SHELL32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(SHELL32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(SHELL32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${SHELL32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(SHELL32_OBJ_LIST "")

foreach(asm_file ${SHELL32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${SHELL32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND SHELL32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${SHELL32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling SHELL32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(SHELL32_OBJS ALL DEPENDS ${SHELL32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 shell32.dll 與 shell32.lib（依賴 dkrnl32）
# =====================================================================
set(SHELL32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shell32.dll")
set(SHELL32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/shell32.lib")
set(DKRNL32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${SHELL32_DLL_OUTPUT}" "${SHELL32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${SHELL32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/SHELL32.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${SHELL32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${SHELL32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${SHELL32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${SHELL32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/SHELL32.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking SHELL32 into shell32.dll + shell32.lib and post-processing..."
)

add_custom_target(shell32_final ALL DEPENDS "${SHELL32_DLL_OUTPUT}" "${SHELL32_LIB_OUTPUT}")
add_dependencies(shell32_final dkrnl32_final PATCHPE)
