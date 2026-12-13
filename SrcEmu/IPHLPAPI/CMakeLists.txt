cmake_minimum_required(VERSION 3.21)
project(IPHLPAPI LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單
# =====================================================================
set(IPHLPAPI_SOURCES
    IPHLPAPI.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(IPHLPAPI_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D?INGDI=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(IPHLPAPI_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${IPHLPAPI_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(IPHLPAPI_OBJ_LIST "")

foreach(asm_file ${IPHLPAPI_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${IPHLPAPI_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND IPHLPAPI_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${IPHLPAPI_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling IPHLPAPI: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(IPHLPAPI_OBJS ALL DEPENDS ${IPHLPAPI_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 iphlpapi.dll 與 iphlpapi.lib（依賴 dkrnl32.lib）
# =====================================================================
set(IPHLPAPI_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/iphlpapi.dll")
set(IPHLPAPI_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/iphlpapi.lib")
set(DKRNL32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${IPHLPAPI_DLL_OUTPUT}" "${IPHLPAPI_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${IPHLPAPI_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/IPHLPAPI.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${IPHLPAPI_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${IPHLPAPI_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${IPHLPAPI_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${IPHLPAPI_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/IPHLPAPI.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking IPHLPAPI into iphlpapi.dll + iphlpapi.lib and post-processing..."
)

add_custom_target(iphlpapi_final ALL DEPENDS "${IPHLPAPI_DLL_OUTPUT}" "${IPHLPAPI_LIB_OUTPUT}")
add_dependencies(iphlpapi_final dkrnl32_final PATCHPE)
