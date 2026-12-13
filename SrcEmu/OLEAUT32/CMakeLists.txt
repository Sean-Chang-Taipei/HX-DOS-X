cmake_minimum_required(VERSION 3.21)
project(OLEAUT32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 OLEAUT32.ASM，共 7 個 ASM）
# =====================================================================
set(OLEAUT32_SOURCES
    ERRINFO.ASM
    OBJECT.ASM
    SAFEARAY.ASM
    SYSSTR.ASM
    TYPELIB.ASM
    VARIANT.ASM
    OLEAUT32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(OLEAUT32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(OLEAUT32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${OLEAUT32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(OLEAUT32_OBJ_LIST "")

foreach(asm_file ${OLEAUT32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${OLEAUT32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND OLEAUT32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${OLEAUT32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling OLEAUT32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(OLEAUT32_OBJS ALL DEPENDS ${OLEAUT32_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 oleaut32.dll 與 oleaut32.lib（依賴 dkrnl32 + duser32）
# =====================================================================
set(OLEAUT32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/oleaut32.dll")
set(OLEAUT32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/oleaut32.lib")
set(DKRNL32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DUSER32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib")

add_custom_command(
    OUTPUT "${OLEAUT32_DLL_OUTPUT}" "${OLEAUT32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${OLEAUT32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/OLEAUT32.DEF"
            "${DKRNL32_LIB_INPUT}"
            "${DUSER32_LIB_INPUT}"
            -o "${OLEAUT32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${OLEAUT32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${OLEAUT32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${OLEAUT32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/OLEAUT32.DEF" "${DKRNL32_LIB_INPUT}" "${DUSER32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking OLEAUT32 into oleaut32.dll + oleaut32.lib and post-processing..."
)

add_custom_target(oleaut32_final ALL DEPENDS "${OLEAUT32_DLL_OUTPUT}" "${OLEAUT32_LIB_OUTPUT}")
add_dependencies(oleaut32_final dkrnl32_final duser32_final PATCHPE)
