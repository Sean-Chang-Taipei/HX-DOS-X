cmake_minimum_required(VERSION 3.21)
project(DOSX LANGUAGES NONE)

file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

set(DOSX_TARGETS)

function(hx_add_dosx_target OUT_NAME)
    set(_OUT_EXE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${OUT_NAME}")
    add_custom_command(
        OUTPUT "${_OUT_EXE}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND "${UASM_COMPILER}" -c -mz -nologo -Sg -nomlib ${ARGN}
                "-I${CMAKE_SOURCE_DIR}/Include"
                "-I${CMAKE_CURRENT_SOURCE_DIR}"
                -Fo "${_OUT_EXE}" "${CMAKE_CURRENT_SOURCE_DIR}/DOSX.ASM"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/DOSX.ASM"
                "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Assembling DOS MZ: ${OUT_NAME}"
        VERBATIM
    )
    list(APPEND DOSX_TARGETS "${_OUT_EXE}")
    set(DOSX_TARGETS "${DOSX_TARGETS}" PARENT_SCOPE)
endfunction()

hx_add_dosx_target(DOSX.EXE)
hx_add_dosx_target(DOSXv.EXE  -D?LOADHOST=0)
hx_add_dosx_target(WIN386.EXE -DENHANCED=1)

add_custom_target(DOSX ALL DEPENDS ${DOSX_TARGETS})
