cmake_minimum_required(VERSION 3.21)
project(SB16 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 SB16.ASM，共 2 個 ASM）
# =====================================================================
set(SB16_SOURCES
    SNDBLAST.ASM
    SB16.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(SB16_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_SB16_
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(SB16_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${SB16_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(SB16_OBJ_LIST "")

foreach(asm_file ${SB16_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${SB16_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND SB16_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${SB16_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling SB16: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(SB16_OBJS ALL DEPENDS ${SB16_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 sb16.dll 與 sb16.lib（依賴 dkrnl32.lib）
# =====================================================================
set(SB16_DLL_OUTPUT   "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/sb16.dll")
set(SB16_LIB_OUTPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/sb16.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${SB16_DLL_OUTPUT}" "${SB16_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${SB16_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/SB16.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${SB16_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${SB16_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${SB16_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${SB16_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/SB16.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking SB16 into sb16.dll + sb16.lib and post-processing..."
)

add_custom_target(sb16_final ALL DEPENDS "${SB16_DLL_OUTPUT}" "${SB16_LIB_OUTPUT}")
add_dependencies(sb16_final PATCHPE)
