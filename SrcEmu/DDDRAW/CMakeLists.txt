cmake_minimum_required(VERSION 3.21)
project(DDDRAW LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 DDDRAW.ASM，共 7 個 ASM）
# =====================================================================
set(DDDRAW_SOURCES
    CLIPPER.ASM
    DDENUM.ASM
    DDOBJECT.ASM
    PALETTE.ASM
    SURFACE.ASM
    FACTORY.ASM
    DDDRAW.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DDDRAW_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

if(HX_ENABLE_DDRAW_ACCEL)
    list(APPEND DDDRAW_AOPTS -D?HX_DDRAW_ACCEL=1)
endif()

set(DDDRAW_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DDDRAW_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DDDRAW_OBJ_LIST "")

foreach(asm_file ${DDDRAW_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DDDRAW_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DDDRAW_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DDDRAW_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DDDRAW.INC"
        COMMENT "Assembling DDDRAW: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(DDDRAW_OBJS ALL DEPENDS ${DDDRAW_OBJ_LIST})

# =====================================================================
# 3b. HX-DOS-X Milestone 3A Katmai SSE1 Blitter (C11, -mno-sse2)
# =====================================================================
set(DDDRAW_C_OBJS "")
if(HX_ENABLE_DDRAW_ACCEL)
    hx_add_c_objects(
        OUT_OBJS DDDRAW_C_OBJS
        SOURCES hx_ddraw_blt.c hx_nv11_2d.c hx_nv11_overlay.c
        DEPENDS
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/ddraw_blt.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/nv11_2d.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/nv11_overlay.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/types.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/x86_io.h"
    )
    add_custom_target(DDDRAW_C_TARGET ALL DEPENDS ${DDDRAW_C_OBJS})
endif()

set(DDDRAW_LINK_OBJS ${DDDRAW_OBJ_LIST} ${DDDRAW_C_OBJS})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 dddraw.dll 與 dddraw.lib（依賴 dkrnl32 + dgdi32 + vesa32）
# =====================================================================
set(DDDRAW_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dddraw.dll")
set(DDDRAW_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dddraw.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DGDI32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dgdi32.lib")
set(VESA32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/vesa32.lib")

add_custom_command(
    OUTPUT "${DDDRAW_DLL_OUTPUT}" "${DDDRAW_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DDDRAW_LINK_OBJS}
            "${CMAKE_CURRENT_SOURCE_DIR}/DDDRAW.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${DGDI32_LIB_INPUT}"
            "${VESA32_LIB_INPUT}"
            -o "${DDDRAW_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            "-L${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DDDRAW_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DDDRAW_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DDDRAW_LINK_OBJS} "${CMAKE_CURRENT_SOURCE_DIR}/DDDRAW.DEF" "${DKRNL32_LIB_INPUT}" "${DGDI32_LIB_INPUT}" "${VESA32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DDDRAW into dddraw.dll + dddraw.lib and post-processing..."
)

add_custom_target(dddraw_final ALL DEPENDS "${DDDRAW_DLL_OUTPUT}" "${DDDRAW_LIB_OUTPUT}")
add_dependencies(dddraw_final vesa32_final dkrnl32_final dgdi32_final PATCHPE)
