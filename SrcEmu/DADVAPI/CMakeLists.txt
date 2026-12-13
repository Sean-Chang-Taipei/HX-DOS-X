cmake_minimum_required(VERSION 3.21)
project(DADVAPI LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 DADVAPI.ASM）
# =====================================================================
set(DADVAPI_SOURCES
    CONVWSTR.ASM
    Crypt.asm
    EventLog.asm
    REGISTRY.ASM
    USERNAME.ASM
    Security.asm
    Service.asm
    DADVAPI.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DADVAPI_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_ADVAPI32_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DADVAPI_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DADVAPI_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DADVAPI_OBJ_LIST "")

foreach(asm_file ${DADVAPI_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DADVAPI_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DADVAPI_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DADVAPI_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DADVAPI.INC"
        COMMENT "Assembling DADVAPI: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(DADVAPI_OBJS ALL DEPENDS ${DADVAPI_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 dadvapi.dll 與 dadvapi.lib（依賴 dkrnl32.lib）
# =====================================================================
set(DADVAPI_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dadvapi.dll")
set(DADVAPI_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dadvapi.lib")
set(DKRNL32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${DADVAPI_DLL_OUTPUT}" "${DADVAPI_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DADVAPI_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/DADVAPI.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${DADVAPI_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DADVAPI_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DADVAPI_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DADVAPI_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/DADVAPI.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DADVAPI into dadvapi.dll + dadvapi.lib and post-processing..."
)

add_custom_target(dadvapi_final ALL DEPENDS "${DADVAPI_DLL_OUTPUT}" "${DADVAPI_LIB_OUTPUT}")
add_dependencies(dadvapi_final dkrnl32_final PATCHPE)
