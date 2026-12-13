cmake_minimum_required(VERSION 3.21)
project(OLE32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 OLE32.ASM，共 7 個 ASM）
# =====================================================================
set(OLE32_SOURCES
    CLIPBRD.ASM
    COCREATE.ASM
    COINIT.ASM
    COMALLOC.ASM
    STORAGE.ASM
    STRGGUID.ASM
    OLE32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(OLE32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(OLE32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${OLE32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(OLE32_OBJ_LIST "")

foreach(asm_file ${OLE32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${OLE32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND OLE32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${OLE32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling OLE32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(OLE32_OBJS ALL DEPENDS ${OLE32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 ole32.dll 與 ole32.lib（依賴 dkrnl32 + dadvapi + duser32）
# =====================================================================
set(OLE32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ole32.dll")
set(OLE32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/ole32.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DADVAPI_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dadvapi.lib")
set(DUSER32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib")

add_custom_command(
    OUTPUT "${OLE32_DLL_OUTPUT}" "${OLE32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${OLE32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/OLE32.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${DADVAPI_LIB_INPUT}"
            "${DUSER32_LIB_INPUT}"
            -o "${OLE32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${OLE32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${OLE32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${OLE32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/OLE32.DEF" "${DKRNL32_LIB_INPUT}" "${DADVAPI_LIB_INPUT}" "${DUSER32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking OLE32 into ole32.dll + ole32.lib and post-processing..."
)

add_custom_target(ole32_final ALL DEPENDS "${OLE32_DLL_OUTPUT}" "${OLE32_LIB_OUTPUT}")
add_dependencies(ole32_final dkrnl32_final dadvapi_final duser32_final PATCHPE)
