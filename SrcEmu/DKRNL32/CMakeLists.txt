cmake_minimum_required(VERSION 3.21)
project(DKRNL32 LANGUAGES NONE)

# =====================================================================
# 1. 忠實定義所有原始碼檔案清單 (100% 對齊 MODULES.INC)
# =====================================================================
set(DKRNL32_SOURCES
    ALLCCONS.ASM    APIX.ASM        ATOMS.ASM       ATOMSW.ASM
    ATTRIBS.ASM     ATTRIBSW.ASM    BACKUP.ASM      BEEP.ASM
    BOOST.ASM       CANCELIO.ASM    CHECKOS.ASM     CLOSEHDL.ASM
    CMPSTR.ASM      CMPSTRW.ASM     CMPTIME.ASM     COMM.ASM
    CONATTR.ASM     CONFLAGS.ASM    CONTEXT.ASM     CONTITLE.ASM
    CONVWSTR.ASM    COPYFILE.ASM    COPYFILW.ASM    CREFILE.ASM
    CREFILEW.ASM    CRESCBUF.ASM    CRITSECT.ASM    CSALIAS.ASM
    CSRPROCS.ASM    DBGBREAK.ASM    DbgSupp.ASM     DELFILE.ASM
    DELFILEW.ASM    DEVICEIO.ASM    DIRECT.ASM      DIRECTW.ASM
    DISK.ASM        DISKX.ASM       DISTHRLC.ASM    DOSDATE.ASM
    DosDev.ASM      DOSMEM.ASM      DUPLICAT.ASM    dw2a.ASM
    EcDcPtr.ASM     EnumRes.ASM     Event.ASM       EventW.ASM
    EXCEPT.ASM      EXITPROC.ASM    EXPENV.ASM      FATEXIT.ASM
    fileapis.ASM    filemapp.ASM    filetime.ASM    FILLCONS.ASM
    FillMem.ASM     FindRes.ASM     FindResW.ASM    FLUSHFB.ASM
    FLUSHINC.ASM    FNDCHGNT.ASM    FNDFILE.ASM     FNDFILEX.ASM
    FNDFILEW.ASM    Formmsg.ASM     FormmsgW.ASM    FULLPATH.ASM
    FULPATHW.ASM    GETACP.ASM      GETBTYPE.ASM    GETCFSIZ.ASM
    GETCMDL.ASM     GETCMDLW.ASM    GETComNm.ASM    GETCPINF.ASM
    GetCProc.ASM    GetCThrd.ASM    GETCURD.ASM     GETDATE.ASM
    GETDRVTP.ASM    GETENVAR.ASM    GETENVS.ASM     GETENVSW.ASM
    GETENVW.ASM     GETFINFO.ASM    GETFSIZE.ASM    GETFTIME.ASM
    GETFTYPE.ASM    GETLERR.ASM     GETLOCAL.ASM    GETLOCW.ASM
    GETLPATH.ASM    GETMODFN.ASM    GETMODFW.ASM    GETMODH.ASM
    GETMODHW.ASM    GETMODHX.ASM    GETNFORM.ASM    GETOVRES.ASM
    GETPHEAP.ASM    GETSCRPT.ASM    GETSPATH.ASM    GETSTART.ASM
    GETSTARW.ASM    GETSTYPE.ASM    GetSyInf.ASM    GetSysD.ASM
    GETTICKC.ASM    GetTmpNm.ASM    GETVERS.ASM     GETVERSW.ASM
    GetVolum.ASM    GetWinD.ASM     GMEMSTAT.ASM    GROWSEG.ASM
    GSTDHDL.ASM     GTSCRBFI.ASM    HALLOC.ASM      HCREATE.ASM
    HDESTROY.ASM    HeapInfo.ASM    HeapLock.ASM    Heapval.ASM
    heapwalk.ASM    HHEAP.ASM       hlpstack.ASM    IDLEPROC.ASM
    Init.ASM        InitSLst.ASM    InitTls.ASM     Int64.ASM
    ISBADPTR.ASM    ISBADSTR.ASM    KBDQUEUE.ASM    KEYBOARD.ASM
    LCID.ASM        LCLALLOC.ASM    lclose.ASM      LCMAPSTR.ASM
    LCREAT.ASM      LLSEEK.ASM      LOADLIB.ASM     LOADLIBX.ASM
    LOADLIBW.ASM    LOADMOD.ASM     LOADVDD.ASM     LOCK.ASM
    LOCKFILE.ASM    LOCKFILX.ASM    LOPEN.ASM       LREAD.ASM
    LSTRCAT.ASM     LSTRCATW.ASM    lstrcmp.ASM     Lstrcmpi.ASM
    LstrcpiW.ASM    lstrcmpW.ASM    LSTRCPNW.ASM    LSTRCPY.ASM
    LSTRCPYN.ASM    LSTRCPYW.ASM    LSTRLEN.ASM     LSTRLENW.ASM
    MAILSLOT.ASM    MOUSE.ASM       MOVEFILE.ASM    MOVEFILW.ASM
    MULDIV.ASM      mutex.ASM       mutexw.ASM      NMPIPES.ASM
    NTPROCS.ASM     OPENFILE.ASM    OUTDBGST.ASM    OUTDBGSW.ASM
    PEEKCON.ASM     PEEKCONW.ASM    PHYSDRV.ASM     PIPES.ASM
    PrivPrf2.ASM    PrivPrfw.ASM    PrivProf.ASM    PROCESS.ASM
    PROCESSW.ASM    PROCFEAT.ASM    PROCWSS.ASM     PROFILE.ASM
    ProfInt.ASM     QPerfCnt.ASM    QueueAPC.ASM    RDWR16.ASM
    READCONS.ASM    READCONW.ASM    READFILE.ASM    READPMEM.ASM
    RTLUNWIN.ASM    SCRLCONS.ASM    SEARCHSG.ASM    SEMAPHOR.ASM
    SERIALIZ.ASM    SETBGINT.ASM    SETCMODE.ASM    SETCTRLH.ASM
    SETCURD.ASM     SETCWNDI.ASM    setenvar.ASM    SETEOF.ASM
    SETERRM.ASM     SETFPTR.ASM     SETFTIME.ASM    SETHDLCT.ASM
    SETHINFO.ASM    SETVOLBL.ASM    SLEEP.ASM       SOCKET.ASM
    SPRINTF.ASM     SrchPath.ASM    SrchPatW.ASM    TAPE.ASM
    TempPath.ASM    TERMPROC.ASM    THRDLCL.ASM     THREAD.ASM
    THREAD2.ASM     THREAD3.ASM     TIME.ASM        TIME2.ASM
    TIMEHLP.ASM     TIMER.ASM       TIMER2.ASM      TIMERHLP.ASM
    tls.ASM         TOOLHELP.ASM    VALLOC.ASM      VDM.ASM
    VIRTUAL.ASM     VLOCK.ASM       VPROTECT.ASM    VQUERY.ASM
    VWIN32.ASM      VXDCALL.ASM     WAITMULT.ASM    WAITSNGL.ASM
    WAKEUPLT.ASM    WC2MB.ASM       WC2UTF8.ASM     WinExec.ASM     WRCONOCH.ASM
    WRCONOUT.ASM    WRCONOUW.ASM    WRITCON2.ASM    WRITCONS.ASM
    WRITCONW.ASM    WRITFILE.ASM    WRITFILX.ASM    DKRNL32.ASM
)

if(HX_ENABLE_RDTSC)
    list(REMOVE_ITEM DKRNL32_SOURCES QPerfCnt.ASM)
endif()
if(HX_ENABLE_SSE_MEMOPS)
    list(REMOVE_ITEM DKRNL32_SOURCES FillMem.ASM)
endif()

# =====================================================================
# 2. 配置標準組譯參數（剛性繼承外層配置，確保 -nomlib 全域防禦）
# =====================================================================
set(DKRNL32_AOPTS "${DKRNL32_GLOBAL_AOPTS}")
if(HX_ENABLE_FXSR)
    list(APPEND DKRNL32_AOPTS "-D?FXSR=1")
else()
    list(APPEND DKRNL32_AOPTS "-D?FXSR=0")
endif()

set(EXPOSURE_OBJ_DIR "${CMAKE_CURRENT_BINARY_DIR}/exposure_snapshots")
file(MAKE_DIRECTORY "${EXPOSURE_OBJ_DIR}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}" "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# =====================================================================
# 3. 建立實體 OBJ 產出相依鏈 (強迫 CMake 物理組譯)
# =====================================================================
set(DKRNL32_OBJ_LIST "")

foreach(asm_file ${DKRNL32_SOURCES})
    get_filename_component(file_base ${asm_file} NAME_WE)
    set(obj_snapshot "${EXPOSURE_OBJ_DIR}/${file_base}.OBJ")
    list(APPEND DKRNL32_OBJ_LIST "${obj_snapshot}")
    
    add_custom_command(
        OUTPUT "${obj_snapshot}"
        COMMAND "${UASM_COMPILER}" ${DKRNL32_AOPTS} -Fo "${obj_snapshot}" "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${asm_file}" "${CMAKE_CURRENT_SOURCE_DIR}/DKRNL32.INC"
        COMMENT "Assembling: ${asm_file} -> ${file_base}.OBJ"
        VERBATIM
    )
endforeach()

# 靜態連結 NTLFNHLP 的 int21lfn.obj（對齊原版 DKRNL32/MAKEFILE 的 OTHERMODS）
set(INT21LFN_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../NTLFNHLP/int21lfn.asm")
set(INT21LFN_OBJ "${EXPOSURE_OBJ_DIR}/int21lfn.OBJ")
list(APPEND DKRNL32_OBJ_LIST "${INT21LFN_OBJ}")

add_custom_command(
    OUTPUT "${INT21LFN_OBJ}"
    COMMAND "${UASM_COMPILER}" ${DKRNL32_AOPTS} -Fo "${INT21LFN_OBJ}" "${INT21LFN_SRC}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS "${INT21LFN_SRC}"
    COMMENT "Assembling: ../NTLFNHLP/int21lfn.asm -> int21lfn.OBJ"
    VERBATIM
)

# HX-DOS-X Milestone 1 / 1.5: C-based modules (RDTSC timing & Katmai SSE1 memops)
set(DKRNL32_C_SOURCES "")
if(HX_ENABLE_RDTSC)
    list(APPEND DKRNL32_C_SOURCES hx_rdtsc.c)
endif()
if(HX_ENABLE_SSE_MEMOPS)
    list(APPEND DKRNL32_C_SOURCES hx_memops.c)
endif()
if(DKRNL32_C_SOURCES)
    set(DKRNL32_C_OBJS "")
    hx_add_c_objects(
        OUT_OBJS DKRNL32_C_OBJS
        DEPENDS
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/types.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/x86_io.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/timing.h"
            "${CMAKE_SOURCE_DIR}/Include/hxdosx/memops.h"
        SOURCES ${DKRNL32_C_SOURCES}
    )
    list(APPEND DKRNL32_OBJ_LIST ${DKRNL32_C_OBJS})
endif()

# 剛性定義壓測 Target，灌入實體依存清單，迫使組譯命令實體通電
add_custom_target(DKRNL32_EXPOSURE ALL DEPENDS ${DKRNL32_OBJ_LIST})

# =====================================================================
# 4. 終極鏈結串流：融融合實體 dkrnl32.dll
# =====================================================================
set(DKRNL32_DLL_OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/dkrnl32.dll")
set(DKRNL32_LIB_OUTPUT "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}/dkrnl32.lib")

add_custom_command(
    OUTPUT "${DKRNL32_DLL_OUTPUT}" "${DKRNL32_LIB_OUTPUT}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    
    # 核心換將：動態調用全域外部注入的 Clang 進行 32-bit 動態連結
    COMMAND "${CLANG_COMPILER}" ${DKRNL32_OBJ_LIST}
            "${CMAKE_CURRENT_SOURCE_DIR}/DKRNL32.DEF"
            -o "${DKRNL32_DLL_OUTPUT}"
            -shared -m32 -mconsole -nostdlib
            -Wl,-e,_DllMain@12
            -Wl,--out-implib,"${DKRNL32_LIB_OUTPUT}"
            -Wl,--image-base=0x7C800000
            
    # 後期動態封裝
    COMMAND ${CMAKE_COMMAND} -E env "${HX_PATCHPE_EXE}" "${DKRNL32_DLL_OUTPUT}"
    
    WORKING_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
    DEPENDS ${DKRNL32_OBJ_LIST} "${CMAKE_CURRENT_SOURCE_DIR}/DKRNL32.DEF" "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Linking 200+ Objs into dkrnl32.dll and post-processing..."
)

# 宣告最終實體產出目標
add_custom_target(dkrnl32_final ALL DEPENDS "${DKRNL32_DLL_OUTPUT}" "${DKRNL32_LIB_OUTPUT}")
add_dependencies(dkrnl32_final PATCHPE)