cmake_minimum_required(VERSION 3.21)
project(MPR LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 MPR.ASM，共 2 個 ASM）
# =====================================================================
set(MPR_SOURCES
    DUMMIES.ASM
    MPR.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(MPR_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(MPR_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${MPR_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(MPR_OBJ_LIST "")

foreach(asm_file ${MPR_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${MPR_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND MPR_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${MPR_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        COMMENT "Assembling MPR: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

add_custom_target(MPR_OBJS ALL DEPENDS ${MPR_OBJ_LIST})

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 mpr.dll 與 mpr.lib（依賴 dkrnl32.lib）
# =====================================================================
set(MPR_DLL_OUTPUT    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mpr.dll")
set(MPR_LIB_OUTPUT    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/mpr.lib")
set(DKRNL32_LIB_INPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${MPR_DLL_OUTPUT}" "${MPR_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${MPR_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/MPR.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${MPR_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${MPR_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${MPR_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${MPR_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/MPR.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking MPR into mpr.dll + mpr.lib and post-processing..."
)

add_custom_target(mpr_final ALL DEPENDS "${MPR_DLL_OUTPUT}" "${MPR_LIB_OUTPUT}")
add_dependencies(mpr_final dkrnl32_final PATCHPE)
