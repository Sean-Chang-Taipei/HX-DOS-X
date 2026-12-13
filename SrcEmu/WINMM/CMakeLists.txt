cmake_minimum_required(VERSION 3.21)
project(WINMM LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 WINMM.ASM，共 14 個 ASM）
# =====================================================================
set(WINMM_SOURCES
    AUX_.ASM
    INIT.ASM
    JOY.ASM
    MCI.ASM
    MIDIIN.ASM
    MIDIOUT.ASM
    MIDISTRM.ASM
    MIXER.ASM
    SND.ASM
    THRDHELP.ASM
    TIME.ASM
    WAVEIN.ASM
    WAVEOUT.ASM
    WINMM.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(WINMM_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_WINMM_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(WINMM_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${WINMM_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(WINMM_OBJ_LIST "")

foreach(asm_file ${WINMM_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${WINMM_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND WINMM_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${WINMM_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/WINMM.INC"
        COMMENT "Assembling WINMM: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(WINMM_OBJS ALL DEPENDS ${WINMM_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 winmm.dll 與 winmm.lib（依賴 dkrnl32 + duser32 + sb16）
# =====================================================================
set(WINMM_DLL_OUTPUT  "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/winmm.dll")
set(WINMM_LIB_OUTPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/winmm.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DUSER32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib")
set(SB16_LIB_INPUT    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/sb16.lib")

add_custom_command(
    OUTPUT "${WINMM_DLL_OUTPUT}" "${WINMM_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${WINMM_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/WINMM.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${DUSER32_LIB_INPUT}"
            "${SB16_LIB_INPUT}"
            -o "${WINMM_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${WINMM_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${WINMM_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${WINMM_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/WINMM.DEF" "${DKRNL32_LIB_INPUT}" "${DUSER32_LIB_INPUT}" "${SB16_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking WINMM into winmm.dll + winmm.lib and post-processing..."
)

add_custom_target(winmm_final ALL DEPENDS "${WINMM_DLL_OUTPUT}" "${WINMM_LIB_OUTPUT}")
add_dependencies(winmm_final dkrnl32_final duser32_final sb16_final PATCHPE)
