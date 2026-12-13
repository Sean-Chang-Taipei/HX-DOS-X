cmake_minimum_required(VERSION 3.21)
project(HX_VERSION LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 VERSION.ASM，共 2 個 ASM）
# =====================================================================
set(VERSION_SOURCES
    STUBS.ASM
    VERSION.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(VERSION_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_VERSION_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(VERSION_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${VERSION_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(VERSION_OBJ_LIST "")

foreach(asm_file ${VERSION_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${VERSION_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND VERSION_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${VERSION_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling VERSION: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(VERSION_OBJS ALL DEPENDS ${VERSION_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 version.dll 與 version.lib（依賴 dkrnl32.lib）
# =====================================================================
set(VERSION_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/version.dll")
set(VERSION_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/version.lib")
set(DKRNL32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

# 規避 ld.lld 將 .DEF 中未引號的 LIBRARY VERSION 誤判為 VERSION 保留字
set(VERSION_LLD_DEF "${CMAKE_CURRENT_BINARY_DIR}/VERSION_lld.DEF")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.DEF" _version_def_content)
string(REPLACE "LIBRARY VERSION" "LIBRARY \"VERSION.DLL\"" _version_def_content "${_version_def_content}")
file(WRITE "${VERSION_LLD_DEF}" "${_version_def_content}")

add_custom_command(
    OUTPUT "${VERSION_DLL_OUTPUT}" "${VERSION_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${VERSION_OBJ_LIST}
            "${VERSION_LLD_DEF}"
            "${DKRNL32_LIB_INPUT}"
            -o "${VERSION_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${VERSION_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${VERSION_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${VERSION_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.DEF" "${VERSION_LLD_DEF}" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking VERSION into version.dll + version.lib and post-processing..."
)

add_custom_target(version_final ALL DEPENDS "${VERSION_DLL_OUTPUT}" "${VERSION_LIB_OUTPUT}")
add_dependencies(version_final dkrnl32_final PATCHPE)
