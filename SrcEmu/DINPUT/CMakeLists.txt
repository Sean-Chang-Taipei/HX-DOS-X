cmake_minimum_required(VERSION 3.21)
project(DINPUT LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 DINPUT.ASM，共 4 個 ASM）
# =====================================================================
set(DINPUT_SOURCES
    DINPDEV.ASM
    FACTORY.ASM
    DINPOBJ.ASM
    DINPUT.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DINPUT_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DINPUT_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DINPUT_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DINPUT_OBJ_LIST "")

foreach(asm_file ${DINPUT_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DINPUT_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DINPUT_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DINPUT_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DDINPUT.INC"
        COMMENT "Assembling DINPUT: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(DINPUT_OBJS ALL DEPENDS ${DINPUT_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 dinput.dll 與 dinput.lib（依賴 dkrnl32.lib）
# =====================================================================
set(DINPUT_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dinput.dll")
set(DINPUT_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dinput.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${DINPUT_DLL_OUTPUT}" "${DINPUT_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DINPUT_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/DINPUT.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${DINPUT_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DINPUT_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DINPUT_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DINPUT_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/DINPUT.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DINPUT into dinput.dll + dinput.lib and post-processing..."
)

add_custom_target(dinput_final ALL DEPENDS "${DINPUT_DLL_OUTPUT}" "${DINPUT_LIB_OUTPUT}")
add_dependencies(dinput_final dkrnl32_final PATCHPE)
