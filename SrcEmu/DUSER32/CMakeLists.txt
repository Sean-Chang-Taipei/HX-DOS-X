cmake_minimum_required(VERSION 3.21)
project(DUSER32 LANGUAGES NONE)

# =====================================================================
# 1. 原始碼檔案清單（對齊 MODULES.INC + 入口點 DUSER32.ASM，共 49 個 ASM）
# =====================================================================
set(DUSER32_SOURCES
    ACCEL.ASM       ATEXIT.ASM      BITMAP.ASM      Char2oem.asm
    CharNext.asm    CharUpp.asm     CLIPBOAR.ASM    ConvWStr.ASM
    CURSOR.ASM      DCStuff.ASM     DDE.ASM         Dlgbox.asm
    dispres.asm     EnumWind.asm    EXITWIN.ASM     HOTKEY.ASM
    ICON.ASM        IMAGE.ASM       INIT.ASM        IsChar.asm
    KEYBOARD.ASM    LoadStrg.asm    MALLOC.ASM      Menu.asm
    Message.asm     MESSAGEW.ASM    msgbeep.asm     msgbox.asm
    MSGBOXW.ASM     Property.asm    RECT.ASM        SCRLWIN.ASM
    SYSCLR.asm      SYSTEM.ASM      timer.asm       UpdRgn.ASM
    VesaProc.asm    WINDOWS.ASM     WINDOWSW.ASM    WINHELP.ASM
    WINHOOK.ASM     WINSTAT.ASM     WNDCLASS.ASM    WNDCLASW.ASM
    Wsprintf.asm    WSPRNTFW.ASM    WVSPRNTF.ASM    WVSPRTFW.ASM
    DUSER32.ASM
)

# =====================================================================
# 2. 組譯參數（繼承頂層注入變數，強制 -nomlib，嚴禁硬編碼路徑）
# =====================================================================
set(DUSER32_AOPTS
    -c -coff -Cx -nologo -nomlib -zze
    -D?FLAT=1 -D_USER32_=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DUSER32_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${DUSER32_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 逐一組譯所有 ASM 模組至 build 目錄
# =====================================================================
set(DUSER32_OBJ_LIST "")

foreach(asm_file ${DUSER32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_file "${DUSER32_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DUSER32_OBJ_LIST "${obj_file}")

    add_custom_command(
        OUTPUT "${obj_file}"
        COMMAND "${UASM_COMPILER}" ${DUSER32_AOPTS} -Fo "${obj_file}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/duser32.inc"
        COMMENT "Assembling DUSER32: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

# 編譯游標資源檔 DUSER32.RC -> 32-bit COFF 資源物件
set(DUSER32_RES_OBJ "${DUSER32_OBJ_DIR}/DUSER32_res.OBJ")
add_custom_command(
    OUTPUT "${DUSER32_RES_OBJ}"
    COMMAND "${WINDRES}" --target=pe-i386 -O coff
            -I "${CMAKE_CURRENT_SOURCE_DIR}"
            -i "${CMAKE_CURRENT_SOURCE_DIR}/DUSER32.RC"
            -o "${DUSER32_RES_OBJ}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/DUSER32.RC"
    COMMENT "Compiling DUSER32.RC -> DUSER32_res.OBJ"
    VERBATIM
)

add_custom_target(DUSER32_OBJS ALL DEPENDS ${DUSER32_OBJ_LIST} "${DUSER32_RES_OBJ}")

# =====================================================================
# 4. Clang (-nostdlib) 鏈結 duser32.dll 與 duser32.lib（依賴 dkrnl32.lib + dgdi32.lib）
# =====================================================================
set(DUSER32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/duser32.dll")
set(DUSER32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib")
set(DKRNL32_LIB_INPUT  "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")
set(DGDI32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dgdi32.lib")
set(LIBC32U_INPUT      "${CMAKE_CURRENT_SOURCE_DIR}/LIBCOFF/libc32u.lib")

add_custom_command(
    OUTPUT "${DUSER32_DLL_OUTPUT}" "${DUSER32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${DUSER32_OBJ_LIST}
            "${DUSER32_RES_OBJ}"
            "${CMAKE_CURRENT_SOURCE_DIR}/dUser32.def"
            "${LIBC32U_INPUT}"
            "${DKRNL32_LIB_INPUT}"
            "${DGDI32_LIB_INPUT}"
            -o "${DUSER32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DUSER32_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DUSER32_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DUSER32_OBJ_LIST} "${DUSER32_RES_OBJ}" "${CMAKE_CURRENT_SOURCE_DIR}/dUser32.def" "${LIBC32U_INPUT}" "${DKRNL32_LIB_INPUT}" "${DGDI32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DUSER32 into duser32.dll + duser32.lib and post-processing..."
)

add_custom_target(duser32_final ALL DEPENDS "${DUSER32_DLL_OUTPUT}" "${DUSER32_LIB_OUTPUT}")
add_dependencies(duser32_final dkrnl32_final dgdi32_final PATCHPE)
