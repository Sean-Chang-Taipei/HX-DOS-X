cmake_minimum_required(VERSION 3.21)
project(PESTUB LANGUAGES NONE)

set(PESTUB_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/obj")
file(MAKE_DIRECTORY "${PESTUB_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

# 產生 out-of-source C shim 供 MinGW CRT 滿足 PESTUB.ASM 的 _setargv 符號參考
set(PESTUB_SHIM_C "${CMAKE_CURRENT_BINARY_DIR}/pestub_crt_shim.c")
file(WRITE "${PESTUB_SHIM_C}" "void _setargv(void) {}\n")

set(PESTUB_AOPTS
    -c -coff -Cx -nologo -nomlib
    -D?FLAT=1
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(PESTUB_OBJ "${PESTUB_OBJ_DIR}/PESTUB.OBJ")
set(PESTUB_EXE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/PEStub.exe")

add_custom_command(
    OUTPUT "${PESTUB_OBJ}"
    COMMAND "${UASM_COMPILER}" ${PESTUB_AOPTS} -Fo "${PESTUB_OBJ}" "${CMAKE_CURRENT_SOURCE_DIR}/PESTUB.ASM"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/PESTUB.ASM" "${CMAKE_CURRENT_SOURCE_DIR}/pe64.inc"
    COMMENT "Assembling PESTUB: PESTUB.ASM -> PESTUB.OBJ"
    VERBATIM
)

add_custom_command(
    OUTPUT "${PESTUB_EXE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${CLANG_COMPILER}" "${PESTUB_OBJ}" "${PESTUB_SHIM_C}"
            -o "${PESTUB_EXE}"
            -lkernel32 -luser32 -lmsvcrt -mconsole -m32
            -Wl,-e,_mainCRTStartup
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${PESTUB_OBJ}" "${PESTUB_SHIM_C}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking PEStub.exe via dynamically injected Clang..."
    VERBATIM
)

add_custom_target(PESTUB ALL DEPENDS "${PESTUB_EXE}")
set(HX_PESTUB_EXE "${PESTUB_EXE}" CACHE INTERNAL "Path to PEStub executable")
