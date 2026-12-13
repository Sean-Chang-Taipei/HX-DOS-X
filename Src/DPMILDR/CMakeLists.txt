cmake_minimum_required(VERSION 3.21)
project(DPMILDR LANGUAGES NONE)

file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

set(DPMILDR_BASE_AOPTS
    -c -nologo -Sg -nomlib
    "-I${CMAKE_SOURCE_DIR}/Include"
    "-I${CMAKE_CURRENT_SOURCE_DIR}"
)

set(DPMILDR_COMMON_DEPS
    "${CMAKE_CURRENT_SOURCE_DIR}/DPMILDR.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/PELOAD.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/KERNEL16.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/MZHDR32.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/RMSEGM.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/DEBUGSYS.INC"
    "${CMAKE_CURRENT_LIST_FILE}"
)

# ============================================================
# 1. LIB16/LDR16.lib (16-bit helper library for DPMILD16)
# ============================================================
set(DPMILDR_LIB16_DIR "${CMAKE_CURRENT_BINARY_DIR}/LIB16")
file(MAKE_DIRECTORY "${DPMILDR_LIB16_DIR}")

set(DPMILDR_LIB16_SRCS
    HMEMSET.ASM
    LSTRCAT.ASM
    LSTRCPY.ASM
    LSTRLEN.ASM
    PROFSTRG.ASM
)

set(_LIB16_OBJS)
set(_LIB16_PLUS_OBJS)
foreach(_SRC IN LISTS DPMILDR_LIB16_SRCS)
    get_filename_component(_STEM "${_SRC}" NAME_WE)
    set(_OBJ_NAME "${_STEM}.OBJ")
    set(_OBJ_PATH "${DPMILDR_LIB16_DIR}/${_OBJ_NAME}")
    add_custom_command(
        OUTPUT "${_OBJ_PATH}"
        COMMAND "${UASM_COMPILER}" -c -nologo -Sg -nomlib
                "-I${CMAKE_SOURCE_DIR}/Include"
                "-I${CMAKE_CURRENT_SOURCE_DIR}/LIB16"
                "-I${CMAKE_CURRENT_SOURCE_DIR}"
                -Fo "${_OBJ_PATH}" "${CMAKE_CURRENT_SOURCE_DIR}/LIB16/${_SRC}"
        WORKING_DIRECTORY "${DPMILDR_LIB16_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/LIB16/${_SRC}" "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Assembling DPMILDR/LIB16: ${_SRC} -> ${_OBJ_NAME}"
        VERBATIM
    )
    list(APPEND _LIB16_OBJS "${_OBJ_PATH}")
    list(APPEND _LIB16_PLUS_OBJS "+${_OBJ_NAME}")
endforeach()

set(DPMILDR_LDR16_LIB "${DPMILDR_LIB16_DIR}/LDR16.lib")
add_custom_command(
    OUTPUT "${DPMILDR_LDR16_LIB}"
    COMMAND "${JWLIB_COMPILER}" -q -b -n LDR16.lib ${_LIB16_PLUS_OBJS}
    WORKING_DIRECTORY "${DPMILDR_LIB16_DIR}"
    DEPENDS ${_LIB16_OBJS} "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Archiving DPMILDR/LIB16: LDR16.lib"
    VERBATIM
)

# ============================================================
# 2. STD32 -> DPMILD32.EXE
# ============================================================
set(_STD32_DIR "${CMAKE_CURRENT_BINARY_DIR}/STD32")
file(MAKE_DIRECTORY "${_STD32_DIR}")

foreach(_MOD DPMILDR KERNEL16 PELOAD)
    add_custom_command(
        OUTPUT "${_STD32_DIR}/${_MOD}.OBJ"
        COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=1 -D?DEBUG=0
                -Fo "${_STD32_DIR}/${_MOD}.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM"
        WORKING_DIRECTORY "${_STD32_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM" ${DPMILDR_COMMON_DEPS}
        COMMENT "Assembling DPMILDR (STD32): ${_MOD}.ASM"
        VERBATIM
    )
endforeach()

file(WRITE "${_STD32_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ KERNEL16.OBJ PELOAD.OBJ } name DPMILD32.EXE op q, map=DPMILD32.MAP\n"
)

set(DPMILD32_EXE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD32.EXE")
add_custom_command(
    OUTPUT "${DPMILD32_EXE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_STD32_DIR}/DPMILD32.EXE" "${DPMILD32_EXE}"
    WORKING_DIRECTORY "${_STD32_DIR}"
    DEPENDS "${_STD32_DIR}/DPMILDR.OBJ" "${_STD32_DIR}/KERNEL16.OBJ" "${_STD32_DIR}/PELOAD.OBJ"
            "${_STD32_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DPMILD32.EXE (STD32)"
    VERBATIM
)

# ============================================================
# 3. STUB32 -> DPMILD32.BIN
# ============================================================
set(_STUB32_DIR "${CMAKE_CURRENT_BINARY_DIR}/STUB32")
file(MAKE_DIRECTORY "${_STUB32_DIR}")

foreach(_MOD DPMILDR PELOAD)
    add_custom_command(
        OUTPUT "${_STUB32_DIR}/${_MOD}.OBJ"
        COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=1 -D?DEBUG=0 -D?STUB=1 -D?KERNEL16=0
                -Fo "${_STUB32_DIR}/${_MOD}.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM"
        WORKING_DIRECTORY "${_STUB32_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM" ${DPMILDR_COMMON_DEPS}
        COMMENT "Assembling DPMILDR (STUB32): ${_MOD}.ASM"
        VERBATIM
    )
endforeach()

file(WRITE "${_STUB32_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ PELOAD.OBJ } name DPMILD32.BIN op q, knoweas, map=DPMILD32.MAP\n"
)

set(DPMILD32_BIN "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD32.BIN")
add_custom_command(
    OUTPUT "${DPMILD32_BIN}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_STUB32_DIR}/DPMILD32.BIN" "${DPMILD32_BIN}"
    WORKING_DIRECTORY "${_STUB32_DIR}"
    DEPENDS "${_STUB32_DIR}/DPMILDR.OBJ" "${_STUB32_DIR}/PELOAD.OBJ"
            "${_STUB32_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DPMILD32.BIN (STUB32)"
    VERBATIM
)

# ============================================================
# 4. STUBX32 -> HDLD32.BIN
# ============================================================
set(_STUBX32_DIR "${CMAKE_CURRENT_BINARY_DIR}/STUBX32")
file(MAKE_DIRECTORY "${_STUBX32_DIR}")

add_custom_command(
    OUTPUT "${_STUBX32_DIR}/DPMILDR.OBJ"
    COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS}
            -D?32BIT=1 -D?DEBUG=0 -D?STUB=1 -D?KERNEL16=0 -D?SERVER=0 -D?HDPMI=1 -D?NEAPPS=0
            "-I${HX_HDPMI_STUB32_DIR}"
            -Fo "${_STUBX32_DIR}/DPMILDR.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/DPMILDR.ASM"
    WORKING_DIRECTORY "${_STUBX32_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/DPMILDR.ASM" "${HX_HDPMI32_INC}" HDPMI ${DPMILDR_COMMON_DEPS}
    COMMENT "Assembling DPMILDR (STUBX32): DPMILDR.ASM"
    VERBATIM
)

add_custom_command(
    OUTPUT "${_STUBX32_DIR}/PELOAD.OBJ"
    COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=1 -D?DEBUG=0 -D?STUB=1 -D?KERNEL16=0
            -Fo "${_STUBX32_DIR}/PELOAD.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/PELOAD.ASM"
    WORKING_DIRECTORY "${_STUBX32_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/PELOAD.ASM" ${DPMILDR_COMMON_DEPS}
    COMMENT "Assembling DPMILDR (STUBX32): PELOAD.ASM"
    VERBATIM
)

file(WRITE "${_STUBX32_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ PELOAD.OBJ } name HDLD32.BIN op q, map=HDLD32.MAP, knoweas\n"
)

set(HDLD32_BIN "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDLD32.BIN")
add_custom_command(
    OUTPUT "${HDLD32_BIN}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_STUBX32_DIR}/HDLD32.BIN" "${HDLD32_BIN}"
    WORKING_DIRECTORY "${_STUBX32_DIR}"
    DEPENDS "${_STUBX32_DIR}/DPMILDR.OBJ" "${_STUBX32_DIR}/PELOAD.OBJ"
            "${_STUBX32_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking HDLD32.BIN (STUBX32)"
    VERBATIM
)

# ============================================================
# 5. STD16 -> DPMILD16.EXE
# ============================================================
set(_STD16_DIR "${CMAKE_CURRENT_BINARY_DIR}/STD16")
file(MAKE_DIRECTORY "${_STD16_DIR}")

foreach(_MOD DPMILDR KERNEL16)
    add_custom_command(
        OUTPUT "${_STD16_DIR}/${_MOD}.OBJ"
        COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=0 -D?DEBUG=0
                -Fo "${_STD16_DIR}/${_MOD}.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM"
        WORKING_DIRECTORY "${_STD16_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM" ${DPMILDR_COMMON_DEPS}
        COMMENT "Assembling DPMILDR (STD16): ${_MOD}.ASM"
        VERBATIM
    )
endforeach()

file(WRITE "${_STD16_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ KERNEL16.OBJ } name DPMILD16.EXE op q, map=DPMILD16.MAP lib ..\\LIB16\\LDR16.lib\n"
)

set(DPMILD16_EXE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD16.EXE")
add_custom_command(
    OUTPUT "${DPMILD16_EXE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_STD16_DIR}/DPMILD16.EXE" "${DPMILD16_EXE}"
    WORKING_DIRECTORY "${_STD16_DIR}"
    DEPENDS "${_STD16_DIR}/DPMILDR.OBJ" "${_STD16_DIR}/KERNEL16.OBJ" "${DPMILDR_LDR16_LIB}"
            "${_STD16_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DPMILD16.EXE (STD16)"
    VERBATIM
)

# ============================================================
# 6. STUB16 -> DPMILD16.BIN
# ============================================================
set(_STUB16_DIR "${CMAKE_CURRENT_BINARY_DIR}/STUB16")
file(MAKE_DIRECTORY "${_STUB16_DIR}")

foreach(_MOD DPMILDR KERNEL16)
    add_custom_command(
        OUTPUT "${_STUB16_DIR}/${_MOD}.OBJ"
        COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=0 -D?DEBUG=0 -D?STUB=1
                -Fo "${_STUB16_DIR}/${_MOD}.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM"
        WORKING_DIRECTORY "${_STUB16_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM" ${DPMILDR_COMMON_DEPS}
        COMMENT "Assembling DPMILDR (STUB16): ${_MOD}.ASM"
        VERBATIM
    )
endforeach()

file(WRITE "${_STUB16_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ KERNEL16.OBJ } name DPMILD16.BIN op q, knoweas, map=DPMILD16.MAP lib ..\\LIB16\\LDR16.lib\n"
)

set(DPMILD16_BIN "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD16.BIN")
add_custom_command(
    OUTPUT "${DPMILD16_BIN}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_STUB16_DIR}/DPMILD16.BIN" "${DPMILD16_BIN}"
    WORKING_DIRECTORY "${_STUB16_DIR}"
    DEPENDS "${_STUB16_DIR}/DPMILDR.OBJ" "${_STUB16_DIR}/KERNEL16.OBJ" "${DPMILDR_LDR16_LIB}"
            "${_STUB16_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DPMILD16.BIN (STUB16)"
    VERBATIM
)

# ============================================================
# 7. STUBX16 -> HDLD16.BIN
# ============================================================
set(_STUBX16_DIR "${CMAKE_CURRENT_BINARY_DIR}/STUBX16")
file(MAKE_DIRECTORY "${_STUBX16_DIR}")

add_custom_command(
    OUTPUT "${_STUBX16_DIR}/DPMILDR.OBJ"
    COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS}
            -D?32BIT=0 -D?DEBUG=0 -D?STUB=1 -D?LOADDBGDLL=0 -D?SERVER=0 -D?HDPMI=1
            "-I${HX_HDPMI_STUB16_DIR}"
            -Fo "${_STUBX16_DIR}/DPMILDR.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/DPMILDR.ASM"
    WORKING_DIRECTORY "${_STUBX16_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/DPMILDR.ASM" "${HX_HDPMI16_INC}" HDPMI ${DPMILDR_COMMON_DEPS}
    COMMENT "Assembling DPMILDR (STUBX16): DPMILDR.ASM"
    VERBATIM
)

add_custom_command(
    OUTPUT "${_STUBX16_DIR}/KERNEL16.OBJ"
    COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=0 -D?DEBUG=0 -D?STUB=1
            -Fo "${_STUBX16_DIR}/KERNEL16.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/KERNEL16.ASM"
    WORKING_DIRECTORY "${_STUBX16_DIR}"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/KERNEL16.ASM" ${DPMILDR_COMMON_DEPS}
    COMMENT "Assembling DPMILDR (STUBX16): KERNEL16.ASM"
    VERBATIM
)

file(WRITE "${_STUBX16_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ KERNEL16.OBJ } name HDLD16.BIN op q, knoweas, map=HDLD16.MAP lib ..\\LIB16\\LDR16.lib\n"
)

set(HDLD16_BIN "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDLD16.BIN")
add_custom_command(
    OUTPUT "${HDLD16_BIN}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_STUBX16_DIR}/HDLD16.BIN" "${HDLD16_BIN}"
    WORKING_DIRECTORY "${_STUBX16_DIR}"
    DEPENDS "${_STUBX16_DIR}/DPMILDR.OBJ" "${_STUBX16_DIR}/KERNEL16.OBJ" "${DPMILDR_LDR16_LIB}"
            "${_STUBX16_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking HDLD16.BIN (STUBX16)"
    VERBATIM
)

# ============================================================
# 8. NOLFN32 -> build/Src/DPMILDR/NOLFN32/DPMILD32.EXE
# ============================================================
set(_NOLFN32_DIR "${CMAKE_CURRENT_BINARY_DIR}/NOLFN32")
file(MAKE_DIRECTORY "${_NOLFN32_DIR}")

foreach(_MOD DPMILDR KERNEL16 PELOAD)
    add_custom_command(
        OUTPUT "${_NOLFN32_DIR}/${_MOD}.OBJ"
        COMMAND "${UASM_COMPILER}" ${DPMILDR_BASE_AOPTS} -D?32BIT=1 -D?DEBUG=0 -D?LFN=0
                -Fo "${_NOLFN32_DIR}/${_MOD}.OBJ" "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM"
        WORKING_DIRECTORY "${_NOLFN32_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_MOD}.ASM" ${DPMILDR_COMMON_DEPS}
        COMMENT "Assembling DPMILDR (NOLFN32): ${_MOD}.ASM"
        VERBATIM
    )
endforeach()

file(WRITE "${_NOLFN32_DIR}/link.rsp"
    "format dos file { DPMILDR.OBJ KERNEL16.OBJ PELOAD.OBJ } name DPMILD32.EXE op q, map=DPMILD32.MAP\n"
)

set(HX_DPMILD32_NOLFN_EXE "${_NOLFN32_DIR}/DPMILD32.EXE" CACHE INTERNAL "Path to NOLFN32 DPMILD32.EXE")
add_custom_command(
    OUTPUT "${HX_DPMILD32_NOLFN_EXE}"
    COMMAND "${JWLINK_COMPILER}" "@link.rsp"
    WORKING_DIRECTORY "${_NOLFN32_DIR}"
    DEPENDS "${_NOLFN32_DIR}/DPMILDR.OBJ" "${_NOLFN32_DIR}/KERNEL16.OBJ" "${_NOLFN32_DIR}/PELOAD.OBJ"
            "${_NOLFN32_DIR}/link.rsp" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking DPMILD32.EXE (NOLFN32)"
    VERBATIM
)

add_custom_target(DPMILDR ALL DEPENDS
    "${DPMILD32_EXE}"
    "${DPMILD32_BIN}"
    "${HDLD32_BIN}"
    "${DPMILD16_EXE}"
    "${DPMILD16_BIN}"
    "${HDLD16_BIN}"
    "${HX_DPMILD32_NOLFN_EXE}"
)
