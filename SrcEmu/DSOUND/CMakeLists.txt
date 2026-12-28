cmake_minimum_required(VERSION 3.21)
project(DSOUND LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單
#    - HX_ENABLE_DSOUND_MIXER=ON : 保留 DSCAP/DSENUM/FACTORY/DSOUND.ASM + C 混音器
#    - HX_ENABLE_DSOUND_MIXER=OFF: 原生 6 個 ASM
# =====================================================================
if(HX_ENABLE_DSOUND_MIXER)
    set(DSOUND_SOURCES
        DSCAP.ASM
        DSENUM.ASM
        FACTORY.ASM
        DSOUND.ASM
    )
    set(DSOUND_C_SOURCES
        hx_dsound.c
        hx_dsound_buf.c
        hx_dsound_mix.c
    )
else()
    set(DSOUND_SOURCES
        DSCAP.ASM
        DSENUM.ASM
        DSOBJ.ASM
        DSBUFFER.ASM
        FACTORY.ASM
        DSOUND.ASM
    )
    set(DSOUND_C_SOURCES "")
endif()

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DSOUND_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DSOUND_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DSOUND_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DSOUND_OBJ_LIST "")

foreach(asm_file ${DSOUND_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DSOUND_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DSOUND_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DSOUND_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DDSOUND.INC"
        COMMENT "Assembling DSOUND: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(DSOUND_OBJS ALL DEPENDS ${DSOUND_OBJ_LIST})

if(HX_ENABLE_DSOUND_MIXER AND DSOUND_C_SOURCES)
    set(DSOUND_C_OBJ_LIST "")
    hx_add_c_objects(
        OUT_OBJS DSOUND_C_OBJ_LIST
        DEPENDS
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/types.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/x86_io.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/audio_hal.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/dsound_mix.h"
        SOURCES ${DSOUND_C_SOURCES}
    )
    list(APPEND DSOUND_OBJ_LIST ${DSOUND_C_OBJ_LIST})
    add_custom_target(DSOUND_C_OBJS ALL DEPENDS ${DSOUND_C_OBJ_LIST})
endif()

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 dsound.dll 與 dsound.lib（依賴 dkrnl32 + winmm）
# =====================================================================
set(DSOUND_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dsound.dll")
set(DSOUND_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dsound.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(WINMM_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/winmm.lib")

add_custom_command(
    OUTPUT "${DSOUND_DLL_OUTPUT}" "${DSOUND_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DSOUND_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/DSOUND.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${WINMM_LIB_INPUT}"
            -o "${DSOUND_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DSOUND_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DSOUND_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DSOUND_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/DSOUND.DEF" "${DKRNL32_LIB_INPUT}" "${WINMM_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DSOUND into dsound.dll + dsound.lib and post-processing..."
)

add_custom_target(dsound_final ALL DEPENDS "${DSOUND_DLL_OUTPUT}" "${DSOUND_LIB_OUTPUT}")
add_dependencies(dsound_final dkrnl32_final winmm_final PATCHPE)
