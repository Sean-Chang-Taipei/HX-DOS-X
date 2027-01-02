cmake_minimum_required(VERSION 3.21)
project(D3DIM700 LANGUAGES NONE)

# =====================================================================
# 1. HX-DOS-X Milestone 4A Freestanding Direct3D 7 Runtime
#    - Zero CRT / Zero libgcc / Katmai SSE1 (-m32 -march=pentium3 -msse -mno-sse2)
#    - Strictly out-of-source build via hx_add_c_objects()
# =====================================================================
set(D3DIM700_C_SOURCES
    hx_d3d7_com.c
    hx_d3d7_math.c
    hx_d3d7_clip.c
    hx_d3d7_s3tc.c
    hx_d3d7_sw.c
    hx_d3d7_v2.c
    hx_d3d7_nv11.c
)

file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

set(D3DIM700_C_OBJ_LIST "")
hx_add_c_objects(
    OUT_OBJS D3DIM700_C_OBJ_LIST
    DEPENDS
        "${CMAKE_SOURCE_DIR}/Include/hxdosx/types.h"
        "${CMAKE_SOURCE_DIR}/Include/hxdosx/x86_io.h"
        "${CMAKE_SOURCE_DIR}/Include/hxdosx/ddraw_blt.h"
        "${CMAKE_SOURCE_DIR}/Include/hxdosx/d3d7_abi.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/hx_d3d7_internal.h"
    SOURCES ${D3DIM700_C_SOURCES}
)

add_custom_target(D3DIM700_C_OBJS ALL DEPENDS ${D3DIM700_C_OBJ_LIST})

# =====================================================================
# 2. Clang (-nostdlib) links d3dim700.dll + d3dim700.lib (depends only on dkrnl32)
# =====================================================================
set(D3DIM700_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/d3dim700.dll")
set(D3DIM700_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/d3dim700.lib")
set(DKRNL32_LIB_INPUT   "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${D3DIM700_DLL_OUTPUT}" "${D3DIM700_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"

    COMMAND "${CLANG_COMPILER}" ${D3DIM700_C_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/D3DIM700.DEF"
            "${DKRNL32_LIB_INPUT}"
            -o "${D3DIM700_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${D3DIM700_LIB_OUTPUT}"

    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${D3DIM700_DLL_OUTPUT}"

    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${D3DIM700_C_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/D3DIM700.DEF" "${DKRNL32_LIB_INPUT}" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking D3DIM700 into d3dim700.dll + d3dim700.lib and post-processing..."
)

add_custom_target(d3dim700_final ALL DEPENDS "${D3DIM700_DLL_OUTPUT}" "${D3DIM700_LIB_OUTPUT}")
add_dependencies(d3dim700_final dkrnl32_final PATCHPE)
