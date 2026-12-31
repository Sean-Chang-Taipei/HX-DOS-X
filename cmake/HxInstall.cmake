# ==============================================================================
# cmake/HxInstall.cmake
#
# Defines official 4-package install components (HXRT, HXGUI, HXDEV, HXD16)
# plus convenience targets:
#   cmake --build build --target hx_dist   -> build/dist/{HXRT,HXGUI,HXDEV,HXD16}
#   cmake --build build --target hx_zip    -> build/dist/{HXRT,HXGUI,HXDEV,HXD16}.zip
# ==============================================================================

# ------------------------------------------------------------------------------
# Component 1: HXRT (32-bit HX Runtime)
# ------------------------------------------------------------------------------
foreach(_PAIR
    "dkrnl32.dll:DKRNL32.DLL"
    "dadvapi.dll:DADVAPI.DLL"
    "dgdi32.dll:DGDI32.DLL"
    "duser32.dll:DUSER32.DLL"
    "dddraw.dll:DDDRAW.DLL"
    "vesa32.dll:VESA32.DLL"
    "ole32.dll:OLE32.DLL"
    "oleaut32.dll:OLEAUT32.DLL"
    "version.dll:VERSION.DLL"
)
    string(REPLACE ":" ";" _KV "${_PAIR}")
    list(GET _KV 0 _SRC_NAME)
    list(GET _KV 1 _DST_NAME)
    install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${_SRC_NAME}"
            DESTINATION BIN
            RENAME "${_DST_NAME}"
            COMPONENT HXRT)
endforeach()

install(FILES
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI32.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI16.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI32i.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMI16i.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDPMIST.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD32.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD16.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HXLDR32.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HXDOSLD.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMI.EXE"
    DESTINATION BIN
    COMPONENT HXRT
)

install(FILES "${CMAKE_SOURCE_DIR}/SrcEmu/DADVAPI/Classes"
        DESTINATION BIN
        RENAME CLASSES
        COMPONENT HXRT)

install(FILES
    "${CMAKE_SOURCE_DIR}/SrcEmu/DADVAPI/DADVAPI.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DDDRAW/DDDRAW.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DGDI32/DGDI32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DKRNL32/DKRNL32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DKRNL32/DKRNLHIS.TXT"
    "${CMAKE_SOURCE_DIR}/Src/DPMILDR/DPMILD32.TXT"
    "${CMAKE_SOURCE_DIR}/Src/DPMILDR/DPMILDHS.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DUSER32/DUSER32.TXT"
    "${CMAKE_SOURCE_DIR}/Src/HDPMI/HDPMI.TXT"
    "${CMAKE_SOURCE_DIR}/Src/HDPMI/HDPMIAPI.TXT"
    "${CMAKE_SOURCE_DIR}/Src/HDPMI/HDPMIHIS.TXT"
    "${CMAKE_SOURCE_DIR}/Src/HXLDR32/HXDOSLD.TXT"
    "${CMAKE_SOURCE_DIR}/Src/HXLDR32/HXLDR32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/OLE32/OLE32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/OLEAUT32/OLEAUT32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/VERSION/VERSION.TXT"
    "${CMAKE_SOURCE_DIR}/Src/VESA32/VESA32.TXT"
    DESTINATION DOC
    COMPONENT HXRT
)

install(FILES
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DOSX.EXE"
    "${CMAKE_SOURCE_DIR}/Src/DOSX/DOSX.TXT"
    DESTINATION UNSUPP
    COMPONENT HXRT
)

install(FILES "${HX_DPMILD32_NOLFN_EXE}"
        DESTINATION UNSUPP
        RENAME DPMILD32.EXE
        COMPONENT HXRT)

# ------------------------------------------------------------------------------
# Component 2: HXGUI (GUI, Audio & Network Extensions)
# ------------------------------------------------------------------------------
foreach(_PAIR
    "comctl32.dll:COMCTL32.DLL"
    "comdlg32.dll:COMDLG32.DLL"
    "d3dim700.dll:D3DIM700.DLL"
    "dciman32.dll:DCIMAN32.DLL"
    "dinput.dll:DINPUT.DLL"
    "dsound.dll:DSOUND.DLL"
    "hxguihlp.dll:HXGUIHLP.DLL"
    "iphlpapi.dll:IPHLPAPI.DLL"
    "mpr.dll:MPR.DLL"
    "msacm32.dll:MSACM32.DLL"
    "sb16.dll:SB16.DLL"
    "shell32.dll:SHELL32.DLL"
    "winmm.dll:WINMM.DLL"
    "ws2_32.dll:WS2_32.DLL"
)
    string(REPLACE ":" ";" _KV "${_PAIR}")
    list(GET _KV 0 _SRC_NAME)
    list(GET _KV 1 _DST_NAME)
    install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${_SRC_NAME}"
            DESTINATION BIN
            RENAME "${_DST_NAME}"
            COMPONENT HXGUI)
endforeach()

install(FILES "${CMAKE_SOURCE_DIR}/SrcEmu/WSOCK32/WATTCP.CFG"
        DESTINATION BIN
        COMPONENT HXGUI)

install(FILES
    "${CMAKE_SOURCE_DIR}/SrcEmu/COMCTL32/COMCTL32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/COMDLG32/COMDLG32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DCIMAN32/DCIMAN32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DINPUT/DINPUT.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/DSOUND/DSOUND.TXT"
    "${CMAKE_SOURCE_DIR}/Src/HXGUIHLP/HXGUIHLP.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/MPR/MPR.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/MSACM32/MSACM32.TXT"
    "${CMAKE_SOURCE_DIR}/Src/SB16/SB16.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/SHELL32/SHELL32.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/WINMM/WINMM.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/WS2_32/WS2_32.TXT"
    DESTINATION DOC
    COMPONENT HXGUI
)

# ------------------------------------------------------------------------------
# Component 3: HXDEV (32-bit Developer SDK)
# ------------------------------------------------------------------------------
install(FILES
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD32.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMIST32.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDLD32.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LOADPE.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LOADPERO.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LOADPEX.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/LOADPXNR.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/PATCHNE.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/SHDPMI.EXE"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/SHDPMIR.EXE"
    DESTINATION BIN
    COMPONENT HXDEV
)

foreach(_PAIR
    "EditPE.exe:EDITPE.EXE"
    "ExtrMZ.exe:EXTRMZ.EXE"
    "PATCHPE.exe:PATCHPE.EXE"
    "PEStub.exe:PESTUB.EXE"
    "SetMZHdr.exe:SETMZHDR.EXE"
    "ShrMZHdr.exe:SHRMZHDR.EXE"
    "mkimp.exe:MKIMP.EXE"
    "ntlfnhlp.dll:NTLFNHLP.DLL"
)
    string(REPLACE ":" ";" _KV "${_PAIR}")
    list(GET _KV 0 _SRC_NAME)
    list(GET _KV 1 _DST_NAME)
    install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${_SRC_NAME}"
            DESTINATION BIN
            RENAME "${_DST_NAME}"
            COMPONENT HXDEV)
endforeach()

install(FILES
    "${CMAKE_SOURCE_DIR}/Src/DPMILDR/DPMILD16.TXT"
    "${CMAKE_SOURCE_DIR}/Src/EDITPE/EDITPE.TXT"
    "${CMAKE_SOURCE_DIR}/Src/MZSUPP/MZSUPP.TXT"
    "${CMAKE_SOURCE_DIR}/Src/PATCHNE/PATCHNE.TXT"
    "${CMAKE_SOURCE_DIR}/Src/PATCHPE/PATCHPE.TXT"
    "${CMAKE_SOURCE_DIR}/Src/PESTUB/PESTUB.TXT"
    "${CMAKE_SOURCE_DIR}/Src/SHDPMI/SHDPMI.TXT"
    "${CMAKE_SOURCE_DIR}/Src/STUBS/STUBS.TXT"
    "${CMAKE_SOURCE_DIR}/SrcEmu/NTLFNHLP/ntlfnhlp.txt"
    DESTINATION DOC
    COMPONENT HXDEV
)

install(DIRECTORY "${CMAKE_SOURCE_DIR}/Include/"
        DESTINATION INCLUDE
        COMPONENT HXDEV)

install(FILES
    "${HX_HDPMI32_INC}"
    "${HX_HDPMI16_INC}"
    DESTINATION INCLUDE
    COMPONENT HXDEV
)

install(FILES
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dadvapi.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dgdi32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/duser32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/vesa32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dddraw.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/d3dim700.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dciman32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dinput.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/comctl32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/comdlg32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/shell32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/ole32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/oleaut32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/sb16.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/hxguihlp.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/winmm.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dsound.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/version.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/mpr.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/msacm32.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/iphlpapi.lib"
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/ws2_32.lib"
    DESTINATION LIB
    COMPONENT HXDEV
)

install(FILES
    "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/JMPPM32.LIB"
    "${CMAKE_BINARY_DIR}/Src/MZSUPP/RELEASE/DEFSTACK.OBJ"
    "${CMAKE_BINARY_DIR}/Src/MZSUPP/RELEASE/DMYMOVE.OBJ"
    "${CMAKE_BINARY_DIR}/Src/MZSUPP/RELEASE/InitPM.OBJ"
    DESTINATION LIBOMF
    COMPONENT HXDEV
)

foreach(_PAIR
    "Jmppm32.OBJ:JMPPM32.OBJ"
    "Loadsrvr.OBJ:LOADSRVR.OBJ"
    "Dmysrvr.OBJ:DMYSRVR.OBJ"
)
    string(REPLACE ":" ";" _KV "${_PAIR}")
    list(GET _KV 0 _SRC_NAME)
    list(GET _KV 1 _DST_NAME)
    install(FILES "${CMAKE_BINARY_DIR}/Src/MZSUPP/RELEASE/${_SRC_NAME}"
            DESTINATION LIBOMF
            RENAME "${_DST_NAME}"
            COMPONENT HXDEV)
endforeach()

install(FILES
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HXHELP.EXE"
    "${CMAKE_SOURCE_DIR}/Src/HXHELP/TRAP/hx.trp"
    "${CMAKE_SOURCE_DIR}/Src/HXHELP/HXHELP.TXT"
    DESTINATION OWSUPP/WDSupp
    COMPONENT HXDEV
)

# ------------------------------------------------------------------------------
# Component 4: HXD16 (16-bit DPMI Developer SDK)
# ------------------------------------------------------------------------------
install(FILES
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMILD16.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/DPMIST16.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HDLD16.BIN"
    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/PATCHNE.EXE"
    DESTINATION Bin
    COMPONENT HXD16
)

install(FILES
    "${CMAKE_SOURCE_DIR}/Src/DPMILDR/DPMILD16.TXT"
    "${CMAKE_SOURCE_DIR}/Src/PATCHNE/PATCHNE.TXT"
    DESTINATION Doc
    COMPONENT HXD16
)

install(FILES
    "${CMAKE_BINARY_DIR}/Src/MZSUPP16/RELEASE/JMPPM16.OBJ"
    "${CMAKE_BINARY_DIR}/Src/MZSUPP16/RELEASE/JMPPM16M.OBJ"
    "${CMAKE_BINARY_DIR}/Src/MZSUPP16/RELEASE/JMPPM16W.OBJ"
    "${CMAKE_BINARY_DIR}/Src/MZSUPP16/RELEASE/InitPM16.OBJ"
    "${CMAKE_BINARY_DIR}/Src/NESUPP16/RELEASE/InitApp.OBJ"
    DESTINATION Lib16
    COMPONENT HXD16
)

install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/HXHELP16.EXE"
        DESTINATION OWSupp16
        RENAME HXHP16.EXE
        COMPONENT HXD16)

install(FILES "${CMAKE_SOURCE_DIR}/Src/HXHELP/TRAP/hx16.trp"
        DESTINATION OWSupp16
        COMPONENT HXD16)

# ------------------------------------------------------------------------------
# Convenience Targets: hx_dist & hx_zip
# ------------------------------------------------------------------------------
set(HX_DIST_DIR "${CMAKE_BINARY_DIR}/dist")

add_custom_target(hx_dist
    COMMAND ${CMAKE_COMMAND} -E rm -rf
            "${HX_DIST_DIR}/HXRT"
            "${HX_DIST_DIR}/HXGUI"
            "${HX_DIST_DIR}/HXDEV"
            "${HX_DIST_DIR}/HXD16"
    COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}" --prefix "${HX_DIST_DIR}/HXRT"  --component HXRT
    COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}" --prefix "${HX_DIST_DIR}/HXGUI" --component HXGUI
    COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}" --prefix "${HX_DIST_DIR}/HXDEV" --component HXDEV
    COMMAND ${CMAKE_COMMAND} --install "${CMAKE_BINARY_DIR}" --prefix "${HX_DIST_DIR}/HXD16" --component HXD16
    COMMENT "Assembling 4 HX release folders under build/dist/"
    VERBATIM
)

add_dependencies(hx_dist
    PATCHPE MKIMP vesa32_final sb16_final hxguihlp_final
    EDITPE EXTRMZ PESTUB SETMZHDR SHRMZHDR
    HDPMI STUBS DPMILDR MZSUPP
    DPMI PATCHNE DOSX MZSUPP16 NESUPP16 HXLDR32 SHDPMI HXHELP
    dkrnl32_final dadvapi_final dgdi32_final duser32_final dddraw_final d3dim700_final dciman32_final dinput_final
    comctl32_final comdlg32_final shell32_final ole32_final oleaut32_final
    winmm_final dsound_final ntlfnhlp_final version_final mpr_final msacm32_final iphlpapi_final ws2_32_final
)

add_custom_target(hx_zip
    COMMAND ${CMAKE_COMMAND} -E rm -f
            "${HX_DIST_DIR}/HXRT.zip"
            "${HX_DIST_DIR}/HXGUI.zip"
            "${HX_DIST_DIR}/HXDEV.zip"
            "${HX_DIST_DIR}/HXD16.zip"
    COMMAND ${CMAKE_COMMAND} -E chdir "${HX_DIST_DIR}/HXRT"  "${CMAKE_COMMAND}" -E tar cf "${HX_DIST_DIR}/HXRT.zip"  --format=zip .
    COMMAND ${CMAKE_COMMAND} -E chdir "${HX_DIST_DIR}/HXGUI" "${CMAKE_COMMAND}" -E tar cf "${HX_DIST_DIR}/HXGUI.zip" --format=zip .
    COMMAND ${CMAKE_COMMAND} -E chdir "${HX_DIST_DIR}/HXDEV" "${CMAKE_COMMAND}" -E tar cf "${HX_DIST_DIR}/HXDEV.zip" --format=zip .
    COMMAND ${CMAKE_COMMAND} -E chdir "${HX_DIST_DIR}/HXD16" "${CMAKE_COMMAND}" -E tar cf "${HX_DIST_DIR}/HXD16.zip" --format=zip .
    DEPENDS hx_dist
    COMMENT "Packaging HXRT.zip, HXGUI.zip, HXDEV.zip, and HXD16.zip via CMake tar"
    VERBATIM
)
