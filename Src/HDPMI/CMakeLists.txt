cmake_minimum_required(VERSION 3.21)
project(HDPMI LANGUAGES NONE)

file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

set(HDPMI_LIB_SRCS
    A20GATE.ASM
    CLIENTS.ASM
    EXCEPT.ASM
    HEAP.ASM
    HELPERS.ASM
    I2FHDPMI.ASM
    I31DEB.ASM
    I31DOS.ASM
    I31FPU.ASM
    I31INT.ASM
    I31MEM.ASM
    I31SEL.ASM
    I31SWT.ASM
    INIT.ASM
    INT13API.ASM
    INT21API.ASM
    INT2FAPI.ASM
    INT2XAPI.ASM
    INT31API.ASM
    INT33API.ASM
    INT41API.ASM
    INTXXAPI.ASM
    MOVEHIGH.ASM
    PAGEMGR.ASM
    PUTCHR.ASM
    PUTCHRR.ASM
    SWITCH.ASM
    VXD.ASM
)

set(HDPMI_COMMON_DEPS
    "${CMAKE_CURRENT_SOURCE_DIR}/HDPMI.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/EXTERNAL.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/VERSION.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/INT31API.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/PAGEMGR.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/DEBUGSYS.INC"
    "${CMAKE_CURRENT_SOURCE_DIR}/VXD.INC"
    "${CMAKE_CURRENT_LIST_FILE}"
)

if(HX_ENABLE_HDPMI_SSE)
    set(_HX_ENABLESSE_OPT "-D?ENABLESSE=1")
else()
    set(_HX_ENABLESSE_OPT "-D?ENABLESSE=0")
endif()

function(hx_add_hdpmi_pe_variant VARIANT_NAME OUT_EXE LIB_BASE IS_HDPMIST)
    set(_VARIANT_AOPTS ${ARGN} ${_HX_ENABLESSE_OPT})
    set(_VARIANT_DIR "${CMAKE_CURRENT_BINARY_DIR}/${VARIANT_NAME}")
    file(MAKE_DIRECTORY "${_VARIANT_DIR}")

    set(_HDPMI_MAIN_OBJ "${_VARIANT_DIR}/HDPMI.OBJ")
    add_custom_command(
        OUTPUT "${_HDPMI_MAIN_OBJ}"
        COMMAND "${UASM_COMPILER}" -nologo -c -Cp -Sg -nomlib ${_VARIANT_AOPTS}
                "-I${CMAKE_SOURCE_DIR}/Include" "-I${CMAKE_CURRENT_SOURCE_DIR}"
                -Fo "${_HDPMI_MAIN_OBJ}" "${CMAKE_CURRENT_SOURCE_DIR}/HDPMI.ASM"
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/HDPMI.ASM" ${HDPMI_COMMON_DEPS}
        COMMENT "Assembling HDPMI (${VARIANT_NAME}): HDPMI.ASM -> HDPMI.OBJ"
        VERBATIM
    )

    set(_LIB_SRCS ${HDPMI_LIB_SRCS})
    if(IS_HDPMIST)
        list(REMOVE_ITEM _LIB_SRCS INIT.ASM)
        list(APPEND _LIB_SRCS HDPMIST.ASM)
    endif()

    set(_LIB_OBJ_PATHS)
    set(_PLUS_OBJS)
    foreach(_ASM_FILE IN LISTS _LIB_SRCS)
        get_filename_component(_STEM "${_ASM_FILE}" NAME_WE)
        set(_OBJ_NAME "${_STEM}.OBJ")
        set(_OBJ_PATH "${_VARIANT_DIR}/${_OBJ_NAME}")
        add_custom_command(
            OUTPUT "${_OBJ_PATH}"
            COMMAND "${UASM_COMPILER}" -nologo -c -Cp -Sg -nomlib ${_VARIANT_AOPTS}
                    "-I${CMAKE_SOURCE_DIR}/Include" "-I${CMAKE_CURRENT_SOURCE_DIR}"
                    -Fo "${_OBJ_PATH}" "${CMAKE_CURRENT_SOURCE_DIR}/${_ASM_FILE}"
            WORKING_DIRECTORY "${_VARIANT_DIR}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_ASM_FILE}" ${HDPMI_COMMON_DEPS}
            COMMENT "Assembling HDPMI (${VARIANT_NAME}): ${_ASM_FILE} -> ${_OBJ_NAME}"
            VERBATIM
        )
        list(APPEND _LIB_OBJ_PATHS "${_OBJ_PATH}")
        list(APPEND _PLUS_OBJS "+${_OBJ_NAME}")
    endforeach()

    set(_LIB_PATH "${_VARIANT_DIR}/${LIB_BASE}.lib")
    add_custom_command(
        OUTPUT "${_LIB_PATH}"
        COMMAND "${JWLIB_COMPILER}" -q -b -n "${LIB_BASE}.lib" ${_PLUS_OBJS}
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS ${_LIB_OBJ_PATHS} "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Archiving HDPMI (${VARIANT_NAME}): ${LIB_BASE}.lib"
        VERBATIM
    )

    set(_RSP_FILE "${_VARIANT_DIR}/link.rsp")
    file(WRITE "${_RSP_FILE}"
        "format win pe hx ru native f HDPMI.OBJ n ${LIB_BASE}.TMP lib ${LIB_BASE}.lib op q, map=${LIB_BASE}.MAP, nodosseg, stack=0, offset=0, align=0x100\n"
    )

    set(_TMP_PATH "${_VARIANT_DIR}/${LIB_BASE}.TMP")
    add_custom_command(
        OUTPUT "${_TMP_PATH}"
        COMMAND "${JWLINK_COMPILER}" "@link.rsp"
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS "${_HDPMI_MAIN_OBJ}" "${_LIB_PATH}" "${_RSP_FILE}" "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Linking HDPMI (${VARIANT_NAME}): ${LIB_BASE}.TMP"
        VERBATIM
    )

    set(_FINAL_EXE "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${OUT_EXE}")
    if(IS_HDPMIST)
        add_custom_command(
            OUTPUT "${_FINAL_EXE}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            COMMAND ${CMAKE_COMMAND} -E env "${HX_EDITPE_EXE}" -q a 3=0 "${LIB_BASE}.TMP" "${OUT_EXE}"
            COMMAND ${CMAKE_COMMAND} -E env "${HX_EDITPE_EXE}" -q x 3 /m:8704 "${OUT_EXE}" "${OUT_EXE}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_VARIANT_DIR}/${OUT_EXE}" "${_FINAL_EXE}"
            WORKING_DIRECTORY "${_VARIANT_DIR}"
            DEPENDS "${_TMP_PATH}" "${HX_EDITPE_EXE}" EDITPE "${CMAKE_CURRENT_LIST_FILE}"
            COMMENT "Post-processing HDPMI (${VARIANT_NAME}): ${OUT_EXE}"
            VERBATIM
        )
    else()
        add_custom_command(
            OUTPUT "${_FINAL_EXE}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            COMMAND ${CMAKE_COMMAND} -E env "${HX_EDITPE_EXE}" -q a 3=0 "${LIB_BASE}.TMP" "${OUT_EXE}"
            COMMAND ${CMAKE_COMMAND} -E env "${HX_EDITPE_EXE}" -q x 3 /m "${OUT_EXE}" stub.bin
            COMMAND ${CMAKE_COMMAND} -E env "${HX_EDITPE_EXE}" -q d 3 "${OUT_EXE}" "${OUT_EXE}"
            COMMAND ${CMAKE_COMMAND} -E env "${HX_EDITPE_EXE}" -q d 3 "${OUT_EXE}" "${OUT_EXE}"
            COMMAND ${CMAKE_COMMAND} -E env "${HX_PESTUB_EXE}" -q -n "${OUT_EXE}" stub.bin
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_VARIANT_DIR}/${OUT_EXE}" "${_FINAL_EXE}"
            WORKING_DIRECTORY "${_VARIANT_DIR}"
            DEPENDS "${_TMP_PATH}" "${HX_EDITPE_EXE}" "${HX_PESTUB_EXE}" EDITPE PESTUB "${CMAKE_CURRENT_LIST_FILE}"
            COMMENT "Post-processing HDPMI (${VARIANT_NAME}): ${OUT_EXE}"
            VERBATIM
        )
    endif()
endfunction()

function(hx_add_hdpmi_stub_variant VARIANT_NAME BASE_NAME BIT32_VAL)
    set(_VARIANT_DIR "${CMAKE_CURRENT_BINARY_DIR}/${VARIANT_NAME}")
    file(MAKE_DIRECTORY "${_VARIANT_DIR}")

    set(_VARIANT_AOPTS -D?32BIT=${BIT32_VAL} -D?STUB=1 ${_HX_ENABLESSE_OPT})

    set(_HDPMI_MAIN_OBJ "${_VARIANT_DIR}/HDPMI.OBJ")
    add_custom_command(
        OUTPUT "${_HDPMI_MAIN_OBJ}"
        COMMAND "${UASM_COMPILER}" -nologo -c -Cp -Sg -nomlib ${_VARIANT_AOPTS}
                "-I${CMAKE_SOURCE_DIR}/Include" "-I${CMAKE_CURRENT_SOURCE_DIR}"
                -Fo "${_HDPMI_MAIN_OBJ}" "${CMAKE_CURRENT_SOURCE_DIR}/HDPMI.ASM"
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/HDPMI.ASM" ${HDPMI_COMMON_DEPS}
        COMMENT "Assembling HDPMI (${VARIANT_NAME}): HDPMI.ASM -> HDPMI.OBJ"
        VERBATIM
    )

    set(_LIB_OBJ_PATHS)
    set(_PLUS_OBJS)
    foreach(_ASM_FILE IN LISTS HDPMI_LIB_SRCS)
        get_filename_component(_STEM "${_ASM_FILE}" NAME_WE)
        set(_OBJ_NAME "${_STEM}.OBJ")
        set(_OBJ_PATH "${_VARIANT_DIR}/${_OBJ_NAME}")
        add_custom_command(
            OUTPUT "${_OBJ_PATH}"
            COMMAND "${UASM_COMPILER}" -nologo -c -Cp -Sg -nomlib ${_VARIANT_AOPTS}
                    "-I${CMAKE_SOURCE_DIR}/Include" "-I${CMAKE_CURRENT_SOURCE_DIR}"
                    -Fo "${_OBJ_PATH}" "${CMAKE_CURRENT_SOURCE_DIR}/${_ASM_FILE}"
            WORKING_DIRECTORY "${_VARIANT_DIR}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${_ASM_FILE}" ${HDPMI_COMMON_DEPS}
            COMMENT "Assembling HDPMI (${VARIANT_NAME}): ${_ASM_FILE} -> ${_OBJ_NAME}"
            VERBATIM
        )
        list(APPEND _LIB_OBJ_PATHS "${_OBJ_PATH}")
        list(APPEND _PLUS_OBJS "+${_OBJ_NAME}")
    endforeach()

    set(_LIB_PATH "${_VARIANT_DIR}/${BASE_NAME}.lib")
    add_custom_command(
        OUTPUT "${_LIB_PATH}"
        COMMAND "${JWLIB_COMPILER}" -q -b -n "${BASE_NAME}.lib" ${_PLUS_OBJS}
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS ${_LIB_OBJ_PATHS} "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Archiving HDPMI (${VARIANT_NAME}): ${BASE_NAME}.lib"
        VERBATIM
    )

    set(_RSP_FILE "${_VARIANT_DIR}/link.rsp")
    file(WRITE "${_RSP_FILE}"
        "format DOS file HDPMI.OBJ name ${BASE_NAME}.BIN lib ${BASE_NAME}.lib op q, map=${BASE_NAME}.MAP, stack=0x200\n"
    )

    set(_BIN_PATH "${_VARIANT_DIR}/${BASE_NAME}.BIN")
    add_custom_command(
        OUTPUT "${_BIN_PATH}"
        COMMAND "${JWLINK_COMPILER}" "@link.rsp"
        COMMAND ${CMAKE_COMMAND} -E env "${HX_SETMZHDR_EXE}" -q "${BASE_NAME}.BIN"
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS "${_HDPMI_MAIN_OBJ}" "${_LIB_PATH}" "${_RSP_FILE}" "${HX_SETMZHDR_EXE}" SETMZHDR "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Linking & patching MZ header HDPMI (${VARIANT_NAME}): ${BASE_NAME}.BIN"
        VERBATIM
    )

    set(_INC_PATH "${_VARIANT_DIR}/${BASE_NAME}.INC")
    add_custom_command(
        OUTPUT "${_INC_PATH}"
        COMMAND ${CMAKE_COMMAND} -E env "${HX_EXTRMZ_EXE}" -q -i "${BASE_NAME}.BIN" "${BASE_NAME}.INC"
        WORKING_DIRECTORY "${_VARIANT_DIR}"
        DEPENDS "${_BIN_PATH}" "${HX_EXTRMZ_EXE}" EXTRMZ "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Extracting include HDPMI (${VARIANT_NAME}): ${BASE_NAME}.INC"
        VERBATIM
    )
endfunction()

hx_add_hdpmi_pe_variant(STD32   HDPMI32.EXE  HDPMI32 FALSE -D?32BIT=1 -D?PE -D?WDEB386=1 -D?JHDPMI=1)
hx_add_hdpmi_pe_variant(STD16   HDPMI16.EXE  HDPMI16 FALSE -D?32BIT=0 -D?PE -D?WDEB386=1 -D?JHDPMI=1)
hx_add_hdpmi_pe_variant(IOPL032 HDPMI32i.EXE HDPMI32 FALSE -D?32BIT=1 -D?PMIOPL=0 -D?EMUDRxRD=1 -D?EMUDRxWR=1 -D?PE -D?WDEB386=1 -D?JHDPMI=1)
hx_add_hdpmi_pe_variant(IOPL016 HDPMI16i.EXE HDPMI16 FALSE -D?32BIT=0 -D?PMIOPL=0 -D?PE -D?WDEB386=1 -D?JHDPMI=1)
hx_add_hdpmi_pe_variant(NMI32   HDPMI32n.EXE HDPMI32 FALSE -D?32BIT=1 -D?PMIOPL=3 -D?EMUDRxRD=1 -D?EMUDRxWR=1 -D?PE -D?WDEB386=1 -D?JHDPMI=1 -D?NMISAFE=1)
hx_add_hdpmi_pe_variant(NMI16   HDPMI16n.EXE HDPMI16 FALSE -D?32BIT=0 -D?PMIOPL=3 -D?PE -D?WDEB386=1 -D?JHDPMI=1 -D?NMISAFE=1)
hx_add_hdpmi_pe_variant(HDPMIST HDPMIST.EXE  HDPMIST TRUE  -D?32BIT=1 -D?DOSOUTPUT=1 -D?HDPMISTAT -D?PE)

hx_add_hdpmi_stub_variant(STUB32 HDPMI32 1)
hx_add_hdpmi_stub_variant(STUB16 HDPMI16 0)

set(HX_HDPMI_STUB32_DIR "${CMAKE_CURRENT_BINARY_DIR}/STUB32" CACHE INTERNAL "HDPMI STUB32 binary directory")
set(HX_HDPMI_STUB16_DIR "${CMAKE_CURRENT_BINARY_DIR}/STUB16" CACHE INTERNAL "HDPMI STUB16 binary directory")
set(HX_HDPMI32_INC "${CMAKE_CURRENT_BINARY_DIR}/STUB32/HDPMI32.INC" CACHE INTERNAL "Generated HDPMI32.INC path")
set(HX_HDPMI16_INC "${CMAKE_CURRENT_BINARY_DIR}/STUB16/HDPMI16.INC" CACHE INTERNAL "Generated HDPMI16.INC path")

add_custom_target(HDPMI ALL DEPENDS
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI32.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI16.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI32i.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI16i.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI32n.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI16n.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMIST.EXE"
    "${HX_HDPMI32_INC}"
    "${HX_HDPMI16_INC}"
)
