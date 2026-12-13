cmake_minimum_required(VERSION 3.21)
project(DGDI32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 DGDI32.ASM，共 46 個 ASM）
# =====================================================================
set(DGDI32_SOURCES
    ARC.ASM         ATEXIT.ASM      BITBLT.ASM      BITMAP.ASM
    BITMAP2.ASM     BRUSH.ASM       CLIPPING.ASM    COLSPACE.ASM
    COLTRANS.ASM    COMPDC.ASM      CONVWSTR.ASM    CREATEDC.ASM
    CREATEIC.ASM    DEVCAPS.ASM     DIBITMAP.ASM    DISPLYDC.ASM
    ESCAPE.ASM      FLFILL.ASM      FONT.ASM        FONTW.ASM
    GAMMA.ASM       GETBMDIM.ASM    LINE.ASM        MALLOC.ASM
    MAPPING.ASM     MASKBLT.ASM     METAFILE.ASM    METAFIL2.ASM
    MOUSE.ASM       OBJECT.ASM      PALETTE.ASM     PATBLT.ASM
    PEN.ASM         PIXEL.ASM       PIXFORM.ASM     POLYGON.ASM
    PRINT.ASM       REGION.ASM      RESETDC.ASM     SAVEDC.ASM
    STOCKOBJ.ASM    STRETCH.ASM     TEXTOUT.ASM     VIEWPORT.ASM
    WINDOW.ASM      DGDI32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DGDI32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_GDI32_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DGDI32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DGDI32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DGDI32_OBJ_LIST "")

foreach(asm_file ${DGDI32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DGDI32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DGDI32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DGDI32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DGDI32.INC"
        COMMENT "Assembling DGDI32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(DGDI32_OBJS ALL DEPENDS ${DGDI32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 dgdi32.dll 與 dgdi32.lib（依賴 dkrnl32.lib）
# =====================================================================
set(DGDI32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dgdi32.dll")
set(DGDI32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dgdi32.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${DGDI32_DLL_OUTPUT}" "${DGDI32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DGDI32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/DGDI32.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${DGDI32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DGDI32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DGDI32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DGDI32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/DGDI32.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DGDI32 into dgdi32.dll + dgdi32.lib and post-processing..."
)

add_custom_target(dgdi32_final ALL DEPENDS "${DGDI32_DLL_OUTPUT}" "${DGDI32_LIB_OUTPUT}")
add_dependencies(dgdi32_final dkrnl32_final PATCHPE)
