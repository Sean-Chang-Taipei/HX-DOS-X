# ==============================================================================
# cmake/HxMixedBuild.cmake
#
# Freestanding C/ASM mixed-build support for HX-DOS-X DLLs targeting:
#   Intel Pentium III 500MHz (Katmai: MMX + SSE1, strictly NO SSE2)
#
# Enforces strict out-of-source isolation (no build artifacts in Src/ or SrcEmu/)
# and inherits top-level CLANG_COMPILER with zero find_program calls.
# ==============================================================================

if(NOT DEFINED HX_TARGET_CPU_FLAGS)
    set(HX_TARGET_CPU_FLAGS
        -m32
        -march=pentium3
        -msse
        -mno-sse2
        CACHE STRING "Target CPU ISA flags for HX-DOS-X C modules"
    )
endif()

set(HX_DLL_C_COMMON_FLAGS
    ${HX_TARGET_CPU_FLAGS}
    -O2
    -std=c11
    -ffreestanding
    -fno-builtin
    -fno-stack-protector
    -fno-exceptions
    -fno-asynchronous-unwind-tables
    -fno-unwind-tables
    -mno-stack-arg-probe
    -mstackrealign
    -Wall
    -Wextra
    -Wno-unused-parameter
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_SOURCE_DIR}/Include/hxdosx"
)

# Compile freestanding C source files to COFF .OBJ files under ${CMAKE_CURRENT_BINARY_DIR}
# so they can be linked alongside UASM64-assembled .OBJ files into HX DLLs.
#
# Usage:
#   hx_add_c_objects(
#       OUT_OBJS <var_name>
#       [OBJ_DIR <dir>]
#       [EXTRA_FLAGS <flag1> ...]
#       [DEPENDS <header1> ...]
#       SOURCES <file1.c> ...
#   )
function(hx_add_c_objects)
    set(_options)
    set(_oneValueArgs OUT_OBJS OBJ_DIR)
    set(_multiValueArgs EXTRA_FLAGS DEPENDS SOURCES)
    cmake_parse_arguments(ARG "${_options}" "${_oneValueArgs}" "${_multiValueArgs}" ${ARGN})

    if(NOT ARG_OUT_OBJS)
        message(FATAL_ERROR "hx_add_c_objects requires OUT_OBJS")
    endif()
    if(NOT ARG_SOURCES)
        return()
    endif()

    if(ARG_OBJ_DIR)
        set(_obj_dir "${ARG_OBJ_DIR}")
    else()
        set(_obj_dir "${CMAKE_CURRENT_BINARY_DIR}/c_obj")
    endif()
    file(MAKE_DIRECTORY "${_obj_dir}")

    set(_result_objs ${${ARG_OUT_OBJS}})

    foreach(_c_file IN LISTS ARG_SOURCES)
        get_filename_component(_c_src "${_c_file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        get_filename_component(_c_stem "${_c_file}" NAME_WE)
        set(_c_obj "${_obj_dir}/${_c_stem}.OBJ")

        add_custom_command(
            OUTPUT "${_c_obj}"
            COMMAND "${CLANG_COMPILER}"
                    -c
                    ${HX_DLL_C_COMMON_FLAGS}
                    ${ARG_EXTRA_FLAGS}
                    -o "${_c_obj}"
                    "${_c_src}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            DEPENDS "${_c_src}" ${ARG_DEPENDS} "${CMAKE_CURRENT_LIST_FILE}"
            COMMENT "Compiling C (${PROJECT_NAME}): ${_c_file} -> ${_c_stem}.OBJ"
            VERBATIM
        )

        list(APPEND _result_objs "${_c_obj}")
    endforeach()

    set(${ARG_OUT_OBJS} "${_result_objs}" PARENT_SCOPE)
endfunction()

# Attach a valid 16-bit DOS MZ stub (default: DPMIST32.BIN) to a Clang/LLD PE32
# binary using HX's PEStub.exe so direct DOS execution never hits Invalid Opcode.
#
# Usage:
#   hx_attach_dos_stub(
#       EXE_PATH <path/to/app.exe>
#       [STUB_PATH <path/to/stub.bin>]
#       [TARGET <custom_target_name>]
#   )
function(hx_attach_dos_stub)
    set(_options)
    set(_oneValueArgs EXE_PATH STUB_PATH TARGET)
    set(_multiValueArgs)
    cmake_parse_arguments(ARG "${_options}" "${_oneValueArgs}" "${_multiValueArgs}" ${ARGN})

    if(NOT ARG_EXE_PATH)
        message(FATAL_ERROR "hx_attach_dos_stub requires EXE_PATH")
    endif()
    if(NOT ARG_STUB_PATH)
        set(_stub_path "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMIST32.BIN")
    else()
        set(_stub_path "${ARG_STUB_PATH}")
    endif()
    if(NOT HX_PESTUB_EXE)
        message(FATAL_ERROR "hx_attach_dos_stub requires HX_PESTUB_EXE inherited from top-level CMakeLists.txt")
    endif()

    if(ARG_TARGET)
        add_custom_command(
            TARGET "${ARG_TARGET}" POST_BUILD
            COMMAND "${HX_PESTUB_EXE}" -q -n -s "${ARG_EXE_PATH}" "${_stub_path}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            COMMENT "Attaching DOS MZ stub to ${ARG_EXE_PATH}"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT "${ARG_EXE_PATH}"
            COMMAND "${HX_PESTUB_EXE}" -q -n -s "${ARG_EXE_PATH}" "${_stub_path}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
            APPEND
            VERBATIM
        )
    endif()
endfunction()
