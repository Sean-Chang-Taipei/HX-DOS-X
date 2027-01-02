/*
 * HXMPEG.EXE - Freestanding MPEG-1 Video + MP2 Audio Player for HX-DOS-X
 *
 * Uses MIT-licensed single-header pl_mpeg (MPEG-PS demuxer, MPEG-1 video, MP2 audio).
 * Outputs native planar I420 frames into cached-RAM DirectDraw overlay surfaces
 * driven by NVIDIA GeForce2 MX (NV11) PVIDEO hardware bilinear scaling & BT.601 CSC
 * (with automatic software fallback when NV11 hardware is absent).
 *
 * Strictly freestanding Win32 C11, zero CRT/libgcc/libm, zero SSE2 instructions.
 *
 * Usage:
 *   HXMPEG <file.mpg> [--res 640|800|1024] [--bpp 16|32] [--bgm <file.mid>]
 *          [--loop] [--bench] [--max-frames N] [--log <file>] [--no-audio]
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"
#include "hxdosx/ddraw_blt.h"
#include "hxdosx/nv11_2d.h"
#include "hxdosx/dsound_mix.h"

/* Win32 / DirectDraw / DirectSound / WinMM Constants */
#define STD_INPUT_HANDLE      ((uint32_t)-10)
#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define HX_GENERIC_READ       0x80000000u
#define HX_GENERIC_WRITE      0x40000000u
#define HX_FILE_SHARE_RD      0x00000001u
#define HX_OPEN_EXISTING      3u
#define HX_CREATE_ALWAYS      2u
#define HX_FILE_ATTR_NORM     0x00000080u
#define HX_FILE_BEGIN         0u
#define HX_INVALID_HANDLE     ((void *)(intptr_t)-1)
#define HX_MEM_COMMIT         0x00001000u
#define HX_MEM_RELEASE        0x00008000u
#define HX_PAGE_RW            0x00000004u
#define KEY_EVENT             0x0001u
#define VK_ESCAPE             0x1Bu
#define VK_SPACE              0x20u
#define MHDR_DONE             0x00000001u

#define DD_OK                 0x00000000u
#define DDSCL_FULLSCREEN      0x00000001u
#define DDSCL_EXCLUSIVE       0x00000010u
#define DDSD_CAPS             0x00000001u
#define DDSD_HEIGHT           0x00000002u
#define DDSD_WIDTH            0x00000004u
#define DDSD_BACKBUFFERCOUNT  0x00000020u
#define DDSD_PIXELFORMAT      0x00001000u
#define DDSCAPS_BACKBUFFER    0x00000004u
#define DDSCAPS_COMPLEX       0x00000008u
#define DDSCAPS_FLIP          0x00000010u
#define DDSCAPS_OVERLAY       0x00000080u
#define DDSCAPS_PRIMARYSURFACE 0x00000200u
#define DDSCAPS_SYSTEMMEMORY  0x00000800u
#define DDSCAPS_VIDEOMEMORY   0x00004000u
#define DDPF_FOURCC           0x00000004u
#define DDBLT_COLORFILL       0x00000400u
#define DDFLIP_WAIT           0x00000001u
#define DDFLIP_NOVSYNC        0x00000008u
#define DDLOCK_WAIT           0x00000001u
#define DDLOCK_WRITEONLY      0x00000020u

#define DSBPLAY_LOOPING       0x00000001u
#define DSBCAPS_GLOBALFOCUS   0x00008000u

/* DKRNL32 / DDDRAW / DSOUND / WINMM Imports */
extern void *   HX_STDCALL GetStdHandle(uint32_t n);
extern void *   HX_STDCALL GetProcessHeap(void);
extern void *   HX_STDCALL HeapAlloc(void *hHeap, uint32_t dwFlags, uint32_t dwBytes);
extern void *   HX_STDCALL HeapReAlloc(void *hHeap, uint32_t dwFlags, void *lpMem, uint32_t dwBytes);
extern HX_BOOL  HX_STDCALL HeapFree(void *hHeap, uint32_t dwFlags, void *lpMem);
extern char *   HX_STDCALL GetCommandLineA(void);
extern void *   HX_STDCALL CreateFileA(const char *p, uint32_t acc, uint32_t sh, void *sec, uint32_t disp, uint32_t attr, void *tpl);
extern HX_BOOL  HX_STDCALL ReadFile(void *hf, void *b, uint32_t n, uint32_t *nr, void *ov);
extern HX_BOOL  HX_STDCALL WriteFile(void *hf, const void *b, uint32_t n, uint32_t *nw, void *ov);
extern uint32_t HX_STDCALL GetFileSize(void *hf, uint32_t *hi);
extern uint32_t HX_STDCALL SetFilePointer(void *hf, int32_t dist, int32_t *hi, uint32_t method);
extern HX_BOOL  HX_STDCALL CloseHandle(void *h);
extern void *   HX_STDCALL VirtualAlloc(void *a, uint32_t sz, uint32_t t, uint32_t p);
extern HX_BOOL  HX_STDCALL VirtualFree(void *a, uint32_t sz, uint32_t t);
extern HX_BOOL  HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *f);
extern HX_BOOL  HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *c);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *h, uint32_t *c);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *h, void *r, uint32_t l, uint32_t *rd);
extern void     HX_STDCALL Sleep(uint32_t ms);
extern void     HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));

extern uint32_t HX_STDCALL DirectDrawCreateEx(const hx_guid_t *lpGUID, void **lplpDD, const hx_guid_t *iid, void *pUnk);
extern uint32_t HX_STDCALL DirectSoundCreate(const hx_guid_t *pGuid, void **ppDS, void *pUnk);

extern uint32_t HX_STDCALL timeGetTime(void);
extern uint32_t HX_STDCALL midiOutGetNumDevs(void);
extern uint32_t HX_STDCALL midiOutOpen(void **phmo, uint32_t id, uint32_t cb, uint32_t inst, uint32_t fl);
extern uint32_t HX_STDCALL midiOutShortMsg(void *hmo, uint32_t msg);
extern uint32_t HX_STDCALL midiOutPrepareHeader(void *hmo, void *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutLongMsg(void *hmo, void *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutUnprepareHeader(void *hmo, void *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutReset(void *hmo);
extern uint32_t HX_STDCALL midiOutClose(void *hmo);

/* ============================================================================
 * Freestanding Runtime Shims for pl_mpeg.h (zero CRT / libgcc / libm)
 * ============================================================================ */

static void *g_hHeap = HX_NULL;

static void *hx_malloc(uint32_t sz) {
    if (!g_hHeap) g_hHeap = GetProcessHeap();
    return HeapAlloc(g_hHeap, 0u, sz ? sz : 1u);
}

static void *hx_realloc(void *p, uint32_t sz) {
    if (!g_hHeap) g_hHeap = GetProcessHeap();
    if (!p) return HeapAlloc(g_hHeap, 0u, sz ? sz : 1u);
    if (sz == 0u) { HeapFree(g_hHeap, 0u, p); return HX_NULL; }
    return HeapReAlloc(g_hHeap, 0u, p, sz);
}

static void hx_free(void *p) {
    if (!p) return;
    if (!g_hHeap) g_hHeap = GetProcessHeap();
    HeapFree(g_hHeap, 0u, p);
}

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n >= 4u) {
        *(uint32_t *)d = *(const uint32_t *)s;
        d += 4; s += 4; n -= 4u;
    }
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0u) return dst;
    if (d < s) {
        while (n >= 4u) { *(uint32_t *)d = *(const uint32_t *)s; d += 4; s += 4; n -= 4u; }
        while (n--) *d++ = *s++;
    } else {
        d += n; s += n;
        while (n >= 4u) { d -= 4; s -= 4; *(uint32_t *)d = *(const uint32_t *)s; n -= 4u; }
        while (n--) *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t b = (uint8_t)c;
    uint32_t w = (uint32_t)b * 0x01010101u;
    uint8_t *d = (uint8_t *)dst;
    while (n >= 4u) { *(uint32_t *)d = w; d += 4; n -= 4u; }
    while (n--) *d++ = b;
    return dst;
}

int abs(int x) { return (x < 0) ? -x : x; }

/* Pure-C 64-bit integer division helpers (zero libgcc dependency) */
static uint64_t hx_udivmod64(uint64_t n, uint64_t d, uint64_t *rem_out) {
    uint64_t q = 0ULL, r = 0ULL;
    if (d == 0ULL) { if (rem_out) *rem_out = 0ULL; return 0ULL; }
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1ULL);
        if (r >= d) { r -= d; q |= (1ULL << i); }
    }
    if (rem_out) *rem_out = r;
    return q;
}

uint64_t __udivdi3(uint64_t n, uint64_t d) { return hx_udivmod64(n, d, HX_NULL); }
uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r = 0ULL; hx_udivmod64(n, d, &r); return r; }
int64_t  __divdi3(int64_t a, int64_t b) {
    int neg = ((a < 0) ^ (b < 0));
    uint64_t ua = (a < 0) ? (uint64_t)(-(a + 1)) + 1ULL : (uint64_t)a;
    uint64_t ub = (b < 0) ? (uint64_t)(-(b + 1)) + 1ULL : (uint64_t)b;
    uint64_t q = hx_udivmod64(ua, ub, HX_NULL);
    return neg ? -(int64_t)q : (int64_t)q;
}
int64_t  __moddi3(int64_t a, int64_t b) {
    int neg = (a < 0);
    uint64_t ua = (a < 0) ? (uint64_t)(-(a + 1)) + 1ULL : (uint64_t)a;
    uint64_t ub = (b < 0) ? (uint64_t)(-(b + 1)) + 1ULL : (uint64_t)b;
    uint64_t r = 0ULL;
    hx_udivmod64(ua, ub, &r);
    return neg ? -(int64_t)r : (int64_t)r;
}

#define PLM_NO_STDIO
#define PLM_MALLOC(sz)      hx_malloc((uint32_t)(sz))
#define PLM_REALLOC(p, sz)  hx_realloc((p), (uint32_t)(sz))
#define PLM_FREE(p)         hx_free((p))
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"

/* ============================================================================
 * Minimal COM ABI Definitions (DirectDraw7 & DirectSound)
 * ============================================================================ */

typedef struct { int32_t left, top, right, bottom; } MP_RECT;
typedef struct { uint32_t lo, hi; } MP_DDCOLORKEY;
typedef struct { uint32_t dwCaps; } MP_DDSCAPS;
typedef struct {
    uint32_t dwSize, dwFlags, dwFourCC, dwRGBBitCount;
    uint32_t dwRBitMask, dwGBitMask, dwBBitMask, dwRGBAlphaBitMask;
} MP_DDPIXELFORMAT;
typedef struct {
    uint32_t         dwSize, dwFlags, dwHeight, dwWidth;
    int32_t          lPitch;
    uint32_t         dwBackBufferCount, dwRefreshRate, dwAlphaBitDepth, dwReserved;
    void            *lpSurface;
    MP_DDCOLORKEY    ddckCKDestOverlay, ddckCKDestBlt, ddckCKSrcOverlay, ddckCKSrcBlt;
    MP_DDPIXELFORMAT ddpfPixelFormat;
    MP_DDSCAPS       ddsCaps;
} MP_DDSURFACEDESC;
typedef struct {
    uint32_t      dwSize, dwDDFX, dwROP, dwDDROP, dwRotationAngle;
    uint32_t      dwZBufferOpCode, dwZBufferLow, dwZBufferHigh, dwZBufferBaseDest;
    uint32_t      dwZDestConstBitDepth, dwZDestConst, dwZSrcConstBitDepth, dwZSrcConst;
    uint32_t      dwAlphaEdgeBlendBitDepth, dwAlphaEdgeBlend, dwReserved;
    uint32_t      dwAlphaDestConstBitDepth, dwAlphaDestConst, dwAlphaSrcConstBitDepth, dwAlphaSrcConst;
    uint32_t      dwFillColor;
    MP_DDCOLORKEY ddckDestColorkey, ddckSrcColorkey;
} MP_DDBLTFX;
typedef struct {
    uint32_t      dwSize;
    uint32_t      dwAlphaEdgeConstBitDepth, dwAlphaEdgeConst;
    uint32_t      dwAlphaDestConstBitDepth, dwAlphaDestConst;
    uint32_t      dwAlphaSrcConstBitDepth, dwAlphaSrcConst;
    uint32_t      dwDDFX;
    MP_DDCOLORKEY dckDestColorkey;
    MP_DDCOLORKEY dckSrcColorkey;
    uint32_t      dwFlags;
    uint32_t      dwReserved;
} MP_DDOVERLAYFX;
typedef struct __attribute__((packed)) {
    uint16_t EventType, Pad;
    int32_t  bKeyDown;
    uint16_t wRepeatCount, wVirtualKeyCode, wVirtualScanCode, UnicodeChar;
    uint32_t dwControlKeyState;
} MP_INPUT_RECORD;
typedef struct {
    char    *lpData;
    uint32_t dwBufferLength, dwBytesRecorded, dwUser, dwFlags;
    void    *lpNext;
    uint32_t reserved;
} MP_MIDIHDR;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *Compact)(void *);
    uint32_t (HX_STDCALL *CreateClipper)(void *, uint32_t, void **, void *);
    uint32_t (HX_STDCALL *CreatePalette)(void *, uint32_t, void *, void **, void *);
    uint32_t (HX_STDCALL *CreateSurface)(void *, MP_DDSURFACEDESC *, void **, void *);
    uint32_t (HX_STDCALL *DuplicateSurface)(void *, void *, void **);
    uint32_t (HX_STDCALL *EnumDisplayModes)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *EnumSurfaces)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *FlipToGDISurface)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, void *, void *);
    uint32_t (HX_STDCALL *GetDisplayMode)(void *, MP_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *GetFourCCCodes)(void *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetGDISurface)(void *, void **);
    uint32_t (HX_STDCALL *GetMonitorFrequency)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetScanLine)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetVerticalBlankStatus)(void *, int32_t *);
    uint32_t (HX_STDCALL *Initialize)(void *, const hx_guid_t *);
    uint32_t (HX_STDCALL *RestoreDisplayMode)(void *);
    uint32_t (HX_STDCALL *SetCooperativeLevel)(void *, void *, uint32_t);
    uint32_t (HX_STDCALL *SetDisplayMode2)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *WaitForVerticalBlank)(void *, uint32_t, void *);
    uint32_t (HX_STDCALL *GetAvailableVidMem)(void *, MP_DDSCAPS *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetSurfaceFromDC)(void *, void *, void **);
    uint32_t (HX_STDCALL *RestoreAllSurfaces)(void *);
    uint32_t (HX_STDCALL *TestCooperativeLevel)(void *);
    uint32_t (HX_STDCALL *GetDeviceIdentifier)(void *, void *, uint32_t);
} MP_DD7_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *AddAttachedSurface)(void *, void *);
    uint32_t (HX_STDCALL *AddOverlayDirtyRect)(void *, MP_RECT *);
    uint32_t (HX_STDCALL *Blt)(void *, MP_RECT *, void *, MP_RECT *, uint32_t, MP_DDBLTFX *);
    uint32_t (HX_STDCALL *BltBatch)(void *, void *, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *BltFast)(void *, uint32_t, uint32_t, void *, MP_RECT *, uint32_t);
    uint32_t (HX_STDCALL *DeleteAttachedSurface)(void *, uint32_t, void *);
    uint32_t (HX_STDCALL *EnumAttachedSurfaces)(void *, void *, void *);
    uint32_t (HX_STDCALL *EnumOverlayZOrders)(void *, uint32_t, void *, void *);
    uint32_t (HX_STDCALL *Flip)(void *, void *, uint32_t);
    uint32_t (HX_STDCALL *GetAttachedSurface)(void *, MP_DDSCAPS *, void **);
    uint32_t (HX_STDCALL *GetBltStatus)(void *, uint32_t);
    uint32_t (HX_STDCALL *GetCaps)(void *, MP_DDSCAPS *);
    uint32_t (HX_STDCALL *GetClipper)(void *, void **);
    uint32_t (HX_STDCALL *GetColorKey)(void *, uint32_t, MP_DDCOLORKEY *);
    uint32_t (HX_STDCALL *GetDC)(void *, void **);
    uint32_t (HX_STDCALL *GetFlipStatus)(void *, uint32_t);
    uint32_t (HX_STDCALL *GetOverlayPosition)(void *, int32_t *, int32_t *);
    uint32_t (HX_STDCALL *GetPalette)(void *, void **);
    uint32_t (HX_STDCALL *GetPixelFormat)(void *, MP_DDPIXELFORMAT *);
    uint32_t (HX_STDCALL *GetSurfaceDesc)(void *, MP_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *Initialize)(void *, void *, MP_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *IsLost)(void *);
    uint32_t (HX_STDCALL *Lock)(void *, MP_RECT *, MP_DDSURFACEDESC *, uint32_t, void *);
    uint32_t (HX_STDCALL *ReleaseDC)(void *, void *);
    uint32_t (HX_STDCALL *Restore)(void *);
    uint32_t (HX_STDCALL *SetClipper)(void *, void *);
    uint32_t (HX_STDCALL *SetColorKey)(void *, uint32_t, MP_DDCOLORKEY *);
    uint32_t (HX_STDCALL *SetOverlayPosition)(void *, int32_t, int32_t);
    uint32_t (HX_STDCALL *SetPalette)(void *, void *);
    uint32_t (HX_STDCALL *Unlock)(void *, void *);
    uint32_t (HX_STDCALL *UpdateOverlay)(void *, MP_RECT *, void *, MP_RECT *, uint32_t, MP_DDOVERLAYFX *);
    uint32_t (HX_STDCALL *UpdateOverlayDisplay)(void *, uint32_t);
    uint32_t (HX_STDCALL *UpdateOverlayZOrder)(void *, uint32_t, void *);
} MP_DDS_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *CreateSoundBuffer)(void *, const HX_DSBUFFERDESC *, void **, void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, HX_DSCAPS *);
    uint32_t (HX_STDCALL *DuplicateSoundBuffer)(void *, void *, void **);
    uint32_t (HX_STDCALL *SetCooperativeLevel)(void *, uint32_t, uint32_t);
} MP_DS_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, HX_DSBCAPS *);
    uint32_t (HX_STDCALL *GetCurrentPosition)(void *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetFormat)(void *, void *, uint32_t, uint32_t *);
    uint32_t (HX_STDCALL *GetVolume)(void *, int32_t *);
    uint32_t (HX_STDCALL *GetPan)(void *, int32_t *);
    uint32_t (HX_STDCALL *GetFrequency)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetStatus)(void *, uint32_t *);
    uint32_t (HX_STDCALL *Initialize)(void *, void *, const HX_DSBUFFERDESC *);
    uint32_t (HX_STDCALL *Lock)(void *, uint32_t, uint32_t, void **, uint32_t *, void **, uint32_t *, uint32_t);
    uint32_t (HX_STDCALL *Play)(void *, uint32_t, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *SetCurrentPosition)(void *, uint32_t);
    uint32_t (HX_STDCALL *SetFormat)(void *, const void *);
    uint32_t (HX_STDCALL *SetVolume)(void *, int32_t);
    uint32_t (HX_STDCALL *SetPan)(void *, int32_t);
    uint32_t (HX_STDCALL *SetFrequency)(void *, uint32_t);
    uint32_t (HX_STDCALL *Stop)(void *);
    uint32_t (HX_STDCALL *Unlock)(void *, void *, uint32_t, void *, uint32_t);
} MP_DSB_VTBL;

#define VTBL(obj, T) (*(T **)(obj))

static const hx_guid_t kIID_IDirectDraw7 = {
    0x15E65EC0u, 0x3B9Cu, 0x11D2u, { 0xB9u, 0x2Fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xEAu, 0x5Bu }
};

/* ============================================================================
 * Logging & CLI Helpers
 * ============================================================================ */

static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;
static void *g_hLog = HX_INVALID_HANDLE;
static uint64_t g_qpf = 1ULL;

static uint32_t c_len(const char *s) { uint32_t n = 0u; while (s[n]) n++; return n; }
static void log_raw(const char *s, uint32_t n) {
    uint32_t w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, n, &w, HX_NULL);
    if (g_hLog != HX_INVALID_HANDLE) WriteFile(g_hLog, s, n, &w, HX_NULL);
}
static void log_str(const char *s) { log_raw(s, c_len(s)); }
static void log_u32(uint32_t v) {
    char b[16], r[16]; int i = 0, j = 0;
    if (!v) b[i++] = '0';
    else {
        while (v) { uint32_t q = v / 10u; r[j++] = (char)('0' + (v - q * 10u)); v = q; }
        while (j) b[i++] = r[--j];
    }
    b[i] = '\0';
    log_str(b);
}
static void log_fps_x10(uint32_t frames, uint32_t elapsed_us) {
    if (elapsed_us == 0u) { log_str("0.0"); return; }
    uint32_t f10 = hx_udiv64_32((uint64_t)frames * 10000000ULL, elapsed_us);
    log_u32(f10 / 10u); log_str("."); log_u32(f10 % 10u);
}
static int32_t c_strieq(const char *a, const char *b) {
    while (*a && *b) {
        uint8_t ca = (uint8_t)*a++, cb = (uint8_t)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return (*a == '\0' && *b == '\0');
}
static const char *next_arg(const char **pp, char *out, uint32_t out_sz) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') { *pp = p; return HX_NULL; }
    uint8_t quoted = 0u;
    if (*p == '"') { quoted = 1u; p++; }
    uint32_t i = 0u;
    while (*p && (quoted ? (*p != '"') : (*p != ' ' && *p != '\t'))) {
        if (i + 1u < out_sz) out[i++] = *p;
        p++;
    }
    if (quoted && *p == '"') p++;
    out[i] = '\0';
    *pp = p;
    return out;
}
static uint32_t parse_u32(const char *s) {
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s - '0'); s++; }
    return v;
}
static uint64_t qpc_now(void) {
    HX_LARGE_INTEGER li; li.QuadPart = 0;
    QueryPerformanceCounter(&li);
    return (uint64_t)li.QuadPart;
}
static uint32_t qpc_to_us(uint64_t ticks) {
    return (uint32_t)hx_udivmod64(ticks * 1000000ULL, g_qpf ? g_qpf : 1ULL, HX_NULL);
}

static int32_t poll_key(void) {
    if (!g_hIn) return 0;
    uint32_t cnt = 0u;
    if (!GetNumberOfConsoleInputEvents(g_hIn, &cnt) || cnt == 0u) return 0;
    MP_INPUT_RECORD rec; uint32_t rd = 0u;
    while (cnt > 0u) {
        if (!ReadConsoleInputA(g_hIn, &rec, 1u, &rd) || rd == 0u) break;
        cnt--;
        if (rec.EventType == KEY_EVENT && rec.bKeyDown) {
            uint16_t vk = rec.wVirtualKeyCode;
            if (vk == VK_ESCAPE || vk == 'Q' || vk == 'q') return 1;
            if (vk == VK_SPACE) return 2;
        }
    }
    return 0;
}

/* ============================================================================
 * Streaming File Callback Source (for MPEG files > 16 MB)
 * ============================================================================ */

#define STREAM_CHUNK_SZ (128u * 1024u)
typedef struct {
    void    *hf;
    uint32_t file_size;
    uint32_t file_pos;
    uint8_t *chunk;
} mpg_file_ctx_t;

static void mpg_load_cb(plm_buffer_t *buf, void *user) {
    mpg_file_ctx_t *ctx = (mpg_file_ctx_t *)user;
    uint32_t nr = 0u;
    if (ctx->file_pos >= ctx->file_size) {
        plm_buffer_signal_end(buf);
        return;
    }
    if (!ReadFile(ctx->hf, ctx->chunk, STREAM_CHUNK_SZ, &nr, HX_NULL) || nr == 0u) {
        plm_buffer_signal_end(buf);
        return;
    }
    ctx->file_pos += nr;
    plm_buffer_write(buf, ctx->chunk, nr);
    if (ctx->file_pos >= ctx->file_size) {
        plm_buffer_signal_end(buf);
    }
}

static void mpg_seek_cb(plm_buffer_t *buf, size_t offset, void *user) {
    mpg_file_ctx_t *ctx = (mpg_file_ctx_t *)user;
    (void)buf;
    if (offset > ctx->file_size) offset = ctx->file_size;
    SetFilePointer(ctx->hf, (int32_t)offset, HX_NULL, HX_FILE_BEGIN);
    ctx->file_pos = (uint32_t)offset;
}

static size_t mpg_tell_cb(plm_buffer_t *buf, void *user) {
    mpg_file_ctx_t *ctx = (mpg_file_ctx_t *)user;
    (void)buf;
    return (size_t)ctx->file_pos;
}

/* ============================================================================
 * Optional Background SMF MIDI Player (--bgm <file.mid>)
 * ============================================================================ */

#define MAX_MIDI_TRACKS 32u
typedef struct {
    const uint8_t *start, *cur, *end;
    uint64_t       next_tick;
    uint8_t        run_status, done;
} bgm_track_t;

typedef struct {
    void        *hmo;
    uint8_t     *buf;
    bgm_track_t  trks[MAX_MIDI_TRACKS];
    uint32_t     ntrks, ppqn, tempo_us, last_ms;
    uint64_t     cur_tick, us_acc;
    uint8_t      active, sysex[512];
} bgm_midi_t;

static bgm_midi_t g_bgm;
static uint16_t be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t read_vlq(bgm_track_t *t) {
    uint32_t v = 0u;
    for (int i = 0; i < 4 && t->cur < t->end; i++) {
        uint8_t b = *t->cur++;
        v = (v << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0u) break;
    }
    return v;
}

static int32_t bgm_load(const char *path) {
    memset(&g_bgm, 0, sizeof(g_bgm));
    if (midiOutGetNumDevs() == 0u) return 0;
    void *hf = CreateFileA(path, HX_GENERIC_READ, HX_FILE_SHARE_RD, HX_NULL,
                           HX_OPEN_EXISTING, HX_FILE_ATTR_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) return 0;
    uint32_t fsz = GetFileSize(hf, HX_NULL);
    if (fsz < 14u || fsz > 4u * 1024u * 1024u) { CloseHandle(hf); return 0; }
    uint8_t *buf = (uint8_t *)VirtualAlloc(HX_NULL, fsz, HX_MEM_COMMIT, HX_PAGE_RW);
    uint32_t nr = 0u;
    if (!buf || !ReadFile(hf, buf, fsz, &nr, HX_NULL) || nr != fsz) {
        if (buf) VirtualFree(buf, 0u, HX_MEM_RELEASE);
        CloseHandle(hf); return 0;
    }
    CloseHandle(hf);
    if (buf[0]!='M' || buf[1]!='T' || buf[2]!='h' || buf[3]!='d') {
        VirtualFree(buf, 0u, HX_MEM_RELEASE); return 0;
    }
    uint32_t hlen = be32(buf + 4u);
    uint16_t nt   = be16(buf + 10u);
    uint16_t ppqn = be16(buf + 12u);
    if (ppqn == 0u || (ppqn & 0x8000u)) ppqn = 480u;
    if (nt > MAX_MIDI_TRACKS) nt = MAX_MIDI_TRACKS;
    uint32_t pos = 8u + hlen;
    uint32_t loaded = 0u;
    for (uint32_t i = 0u; i < nt && pos + 8u <= fsz; i++) {
        uint32_t tl = be32(buf + pos + 4u);
        if (buf[pos]=='M' && buf[pos+1]=='T' && buf[pos+2]=='r' && buf[pos+3]=='k' && pos + 8u + tl <= fsz) {
            bgm_track_t *t = &g_bgm.trks[loaded++];
            t->start = buf + pos + 8u; t->cur = t->start; t->end = t->start + tl;
            t->run_status = 0u; t->done = 0u;
            t->next_tick = (t->cur < t->end) ? (uint64_t)read_vlq(t) : 0ULL;
        }
        pos += 8u + tl;
    }
    if (loaded == 0u) { VirtualFree(buf, 0u, HX_MEM_RELEASE); return 0; }
    g_bgm.buf = buf; g_bgm.ntrks = loaded; g_bgm.ppqn = ppqn; g_bgm.tempo_us = 500000u;
    return 1;
}

static void bgm_start(void) {
    if (!g_bgm.buf || g_bgm.active) return;
    if (midiOutOpen(&g_bgm.hmo, 0u, 0u, 0u, 0u) != 0u || !g_bgm.hmo) return;
    g_bgm.last_ms = timeGetTime();
    g_bgm.active = 1u;
}

static void bgm_tick(void) {
    if (!g_bgm.active || !g_bgm.hmo) return;
    uint32_t now = timeGetTime();
    uint32_t dt = now - g_bgm.last_ms;
    g_bgm.last_ms = now;
    g_bgm.us_acc += (uint64_t)dt * 1000ULL;
    uint32_t upt = g_bgm.tempo_us / g_bgm.ppqn;
    if (upt == 0u) upt = 1u;
    uint64_t adv = hx_udivmod64(g_bgm.us_acc, (uint64_t)upt, HX_NULL);
    g_bgm.us_acc -= adv * (uint64_t)upt;
    g_bgm.cur_tick += adv;
    uint32_t alive = 0u;
    for (uint32_t i = 0u; i < g_bgm.ntrks; i++) {
        bgm_track_t *t = &g_bgm.trks[i];
        if (t->done) continue;
        alive++;
        while (!t->done && t->next_tick <= g_bgm.cur_tick) {
            if (t->cur >= t->end) { t->done = 1u; break; }
            uint8_t st = *t->cur;
            if (st & 0x80u) { t->cur++; if (st < 0xF0u) t->run_status = st; }
            else st = t->run_status;
            if (st == 0xFFu) {
                if (t->cur >= t->end) { t->done = 1u; break; }
                uint8_t meta = *t->cur++; uint32_t ml = read_vlq(t);
                if (t->cur + ml > t->end) { t->done = 1u; break; }
                if (meta == 0x2Fu) { t->done = 1u; break; }
                if (meta == 0x51u && ml == 3u)
                    g_bgm.tempo_us = ((uint32_t)t->cur[0] << 16) | ((uint32_t)t->cur[1] << 8) | t->cur[2];
                t->cur += ml;
            } else if (st == 0xF0u || st == 0xF7u) {
                uint32_t sl = read_vlq(t);
                if (t->cur + sl > t->end) { t->done = 1u; break; }
                if (st == 0xF0u && sl + 1u <= sizeof(g_bgm.sysex)) {
                    g_bgm.sysex[0] = 0xF0u;
                    memcpy(g_bgm.sysex + 1u, t->cur, sl);
                    MP_MIDIHDR mh; memset(&mh, 0, sizeof(mh));
                    mh.lpData = (char *)g_bgm.sysex; mh.dwBufferLength = sl + 1u;
                    if (midiOutPrepareHeader(g_bgm.hmo, &mh, sizeof(mh)) == 0u) {
                        (void)midiOutLongMsg(g_bgm.hmo, &mh, sizeof(mh));
                        uint32_t t0 = timeGetTime();
                        while ((timeGetTime() - t0) < 200u && !(mh.dwFlags & MHDR_DONE)) Sleep(1u);
                        (void)midiOutUnprepareHeader(g_bgm.hmo, &mh, sizeof(mh));
                    }
                }
                t->cur += sl;
            } else if ((st & 0xF0u) >= 0x80u && (st & 0xF0u) <= 0xE0u) {
                uint8_t hi = (uint8_t)(st & 0xF0u);
                uint8_t d1 = (t->cur < t->end) ? *t->cur++ : 0u;
                uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && t->cur < t->end) ? *t->cur++ : 0u;
                (void)midiOutShortMsg(g_bgm.hmo, (uint32_t)st | ((uint32_t)d1 << 8) | ((uint32_t)d2 << 16));
            } else {
                t->cur++;
            }
            if (t->cur >= t->end) t->done = 1u;
            else t->next_tick += (uint64_t)read_vlq(t);
        }
    }
    if (!alive) {
        g_bgm.cur_tick = 0ULL; g_bgm.us_acc = 0ULL; g_bgm.tempo_us = 500000u;
        for (uint32_t i = 0u; i < g_bgm.ntrks; i++) {
            bgm_track_t *t = &g_bgm.trks[i];
            t->cur = t->start; t->run_status = 0u; t->done = 0u;
            t->next_tick = (t->cur < t->end) ? (uint64_t)read_vlq(t) : 0ULL;
        }
    }
}

static void bgm_stop(void) {
    if (g_bgm.hmo) {
        (void)midiOutReset(g_bgm.hmo);
        (void)midiOutClose(g_bgm.hmo);
        g_bgm.hmo = HX_NULL;
    }
    if (g_bgm.buf) { VirtualFree(g_bgm.buf, 0u, HX_MEM_RELEASE); g_bgm.buf = HX_NULL; }
    g_bgm.active = 0u;
}

/* ============================================================================
 * DirectSound Circular Ring Buffer for MP2 Audio
 * ============================================================================ */

#define AUDIO_RING_BYTES (64u * 1024u)
static int16_t g_pcm_stage[PLM_AUDIO_SAMPLES_PER_FRAME * 2u];

typedef struct {
    void    *pDS;
    void    *pDSB;
    uint32_t write_pos;
    uint32_t last_play_cur;
    uint64_t played_bytes;
    uint64_t written_bytes;
    uint32_t samplerate;
    uint32_t aud_frames;
    uint32_t underruns;
    uint32_t silence_written;
    uint8_t  started;
    uint8_t  eof;
} mp2_audio_t;

static int16_t f32_to_i16(float x) {
    if (x > 1.0f) x = 1.0f;
    if (x < -1.0f) x = -1.0f;
    int32_t v = (int32_t)(x * 32767.0f);
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

static int32_t mp2_audio_init(mp2_audio_t *a, uint32_t sr) {
    memset(a, 0, sizeof(*a));
    if (sr < 8000u || sr > 48000u) return 0;
    if (DirectSoundCreate(HX_NULL, &a->pDS, HX_NULL) != 0u || !a->pDS) return 0;
    (void)VTBL(a->pDS, MP_DS_VTBL)->SetCooperativeLevel(a->pDS, 0u, 2u);

    HX_WAVEFORMATEX wfx; memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag      = 1u;
    wfx.nChannels       = 2u;
    wfx.nSamplesPerSec  = sr;
    wfx.wBitsPerSample  = 16u;
    wfx.nBlockAlign     = 4u;
    wfx.nAvgBytesPerSec = sr * 4u;

    HX_DSBUFFERDESC bd; memset(&bd, 0, sizeof(bd));
    bd.dwSize        = sizeof(bd);
    bd.dwFlags       = DSBCAPS_GLOBALFOCUS;
    bd.dwBufferBytes = AUDIO_RING_BYTES;
    bd.lpwfxFormat   = &wfx;

    if (VTBL(a->pDS, MP_DS_VTBL)->CreateSoundBuffer(a->pDS, &bd, &a->pDSB, HX_NULL) != 0u || !a->pDSB) {
        VTBL(a->pDS, MP_DS_VTBL)->Release(a->pDS);
        a->pDS = HX_NULL;
        return 0;
    }
    a->samplerate = sr;
    return 1;
}

static void mp2_audio_pump(mp2_audio_t *a, plm_t *plm, uint8_t can_start) {
    if (!a->pDSB) return;
    uint32_t play_cur = 0u, write_cur = 0u;
    uint32_t chunk_bytes = PLM_AUDIO_SAMPLES_PER_FRAME * 4u;

    if (a->started) {
        (void)VTBL(a->pDSB, MP_DSB_VTBL)->GetCurrentPosition(a->pDSB, &play_cur, &write_cur);
        uint32_t delta = (play_cur + AUDIO_RING_BYTES - a->last_play_cur) % AUDIO_RING_BYTES;
        a->played_bytes += (uint64_t)delta;
        a->last_play_cur = play_cur;
    }

    int64_t lead = (int64_t)a->written_bytes - (int64_t)a->played_bytes;
    if (a->started && lead < 0) {
        /* Unambiguous underrun recovery: snap write head 8 KB ahead of live play cursor */
        a->write_pos = (play_cur + 8192u) % AUDIO_RING_BYTES;
        a->written_bytes = a->played_bytes + 8192ULL;
        lead = 8192;
        a->underruns++;
    }

    for (int iter = 0; iter < 8; iter++) {
        if (lead + (int64_t)chunk_bytes > (int64_t)(AUDIO_RING_BYTES - 4096u)) break;

        if (a->eof) {
            if (a->silence_written >= AUDIO_RING_BYTES) break;
            uint32_t zbytes = chunk_bytes;
            void *p1 = HX_NULL, *p2 = HX_NULL;
            uint32_t l1 = 0u, l2 = 0u;
            if (VTBL(a->pDSB, MP_DSB_VTBL)->Lock(a->pDSB, a->write_pos, zbytes, &p1, &l1, &p2, &l2, 0u) == 0u) {
                if (p1 && l1) memset(p1, 0, l1);
                if (p2 && l2) memset(p2, 0, l2);
                (void)VTBL(a->pDSB, MP_DSB_VTBL)->Unlock(a->pDSB, p1, l1, p2, l2);
                a->write_pos = (a->write_pos + zbytes) % AUDIO_RING_BYTES;
                a->written_bytes += (uint64_t)zbytes;
                lead += (int64_t)zbytes;
                a->silence_written += zbytes;
            } else {
                break;
            }
            continue;
        }

        plm_samples_t *s = plm_decode_audio(plm);
        if (!s || s->count == 0u) {
            a->eof = 1u;
            continue;
        }

        uint32_t bytes = s->count * 4u;
        for (uint32_t i = 0u; i < s->count * 2u; i++) {
            g_pcm_stage[i] = f32_to_i16(s->interleaved[i]);
        }

        void *p1 = HX_NULL, *p2 = HX_NULL;
        uint32_t l1 = 0u, l2 = 0u;
        if (VTBL(a->pDSB, MP_DSB_VTBL)->Lock(a->pDSB, a->write_pos, bytes, &p1, &l1, &p2, &l2, 0u) == 0u) {
            if (p1 && l1) memcpy(p1, g_pcm_stage, l1);
            if (p2 && l2) memcpy(p2, (const uint8_t *)g_pcm_stage + l1, l2);
            (void)VTBL(a->pDSB, MP_DSB_VTBL)->Unlock(a->pDSB, p1, l1, p2, l2);
            a->write_pos = (a->write_pos + bytes) % AUDIO_RING_BYTES;
            a->written_bytes += (uint64_t)bytes;
            lead += (int64_t)bytes;
            a->aud_frames++;
        } else {
            break;
        }
    }
    if (!a->started && can_start && a->written_bytes > 0ULL) {
        a->last_play_cur = 0u;
        a->played_bytes = 0ULL;
        (void)VTBL(a->pDSB, MP_DSB_VTBL)->Play(a->pDSB, 0u, 0u, DSBPLAY_LOOPING);
        a->started = 1u;
    }
}

static uint64_t mp2_audio_clock_us(mp2_audio_t *a) {
    if (!a->started || a->samplerate == 0u) return 0ULL;
    uint32_t play_cur = 0u, write_cur = 0u;
    (void)VTBL(a->pDSB, MP_DSB_VTBL)->GetCurrentPosition(a->pDSB, &play_cur, &write_cur);
    uint32_t delta = (play_cur + AUDIO_RING_BYTES - a->last_play_cur) % AUDIO_RING_BYTES;
    a->played_bytes += (uint64_t)delta;
    a->last_play_cur = play_cur;
    return hx_udivmod64((a->played_bytes >> 2) * 1000000ULL, (uint64_t)a->samplerate, HX_NULL);
}

static void mp2_audio_close(mp2_audio_t *a) {
    if (a->pDSB) {
        (void)VTBL(a->pDSB, MP_DSB_VTBL)->Stop(a->pDSB);
        (void)VTBL(a->pDSB, MP_DSB_VTBL)->Release(a->pDSB);
        a->pDSB = HX_NULL;
    }
    if (a->pDS) {
        (void)VTBL(a->pDS, MP_DS_VTBL)->Release(a->pDS);
        a->pDS = HX_NULL;
    }
}

/* ============================================================================
 * DirectDraw Surface Copy & Letterbox Helpers
 * ============================================================================ */

static void draw_colorkey_bg(void *pPrim, uint32_t scr_w, uint32_t scr_h, uint32_t bpp,
                             const MP_RECT *dst, uint32_t ck_color) {
    MP_DDBLTFX fx;
    MP_RECT full = { 0, 0, (int32_t)scr_w, (int32_t)scr_h };
    memset(&fx, 0, sizeof(fx));
    fx.dwSize = sizeof(fx);
    fx.dwFillColor = 0u;
    (void)VTBL(pPrim, MP_DDS_VTBL)->Blt(pPrim, &full, HX_NULL, HX_NULL, DDBLT_COLORFILL, &fx);
    (void)bpp;
    fx.dwFillColor = ck_color;
    (void)VTBL(pPrim, MP_DDS_VTBL)->Blt(pPrim, (MP_RECT *)dst, HX_NULL, HX_NULL, DDBLT_COLORFILL, &fx);
}

/* Pure Katmai MMX 32-byte unrolled memcpy (ZERO SSE2); call emms once after batch */
HX_TARGET_SSE1 static void hx_memcpy_mmx(uint8_t *dst, const uint8_t *src, uint32_t n) {
    uint32_t chunks = n >> 5;
    if (chunks > 0u) {
        __asm__ volatile(
            "1:\n\t"
            "movq (%1), %%mm0\n\t"
            "movq 8(%1), %%mm1\n\t"
            "movq 16(%1), %%mm2\n\t"
            "movq 24(%1), %%mm3\n\t"
            "movq %%mm0, (%0)\n\t"
            "movq %%mm1, 8(%0)\n\t"
            "movq %%mm2, 16(%0)\n\t"
            "movq %%mm3, 24(%0)\n\t"
            "addl $32, %0\n\t"
            "addl $32, %1\n\t"
            "decl %2\n\t"
            "jnz 1b\n\t"
            : "+r"(dst), "+r"(src), "+r"(chunks)
            :
            : "mm0", "mm1", "mm2", "mm3", "cc", "memory"
        );
    }
    uint32_t rem = n & 31u;
    if (rem) memcpy(dst, src, rem);
}

static void copy_i420_frame(void *pSurf, const plm_frame_t *f) {
    MP_DDSURFACEDESC desc;
    memset(&desc, 0, sizeof(desc));
    desc.dwSize = sizeof(desc);
    if (VTBL(pSurf, MP_DDS_VTBL)->Lock(pSurf, HX_NULL, &desc, DDLOCK_WAIT | DDLOCK_WRITEONLY, HX_NULL) != DD_OK ||
        !desc.lpSurface) {
        return;
    }
    uint8_t *base = (uint8_t *)desc.lpSurface;
    uint32_t dp = (uint32_t)desc.lPitch;
    uint32_t duvp = dp >> 1;
    uint32_t y_w = f->y.width;
    uint32_t y_h = f->y.height;
    uint32_t c_w = f->cb.width;
    uint32_t c_h = f->cb.height;
    if (y_w > dp) y_w = dp;
    if (c_w > duvp) c_w = duvp;

    for (uint32_t r = 0u; r < y_h; r++) {
        hx_memcpy_mmx(base + r * dp, f->y.data + r * f->y.width, y_w);
    }
    uint8_t *u_dst = base + dp * y_h;
    uint8_t *v_dst = u_dst + duvp * c_h;
    for (uint32_t r = 0u; r < c_h; r++) {
        hx_memcpy_mmx(u_dst + r * duvp, f->cb.data + r * f->cb.width, c_w);
        hx_memcpy_mmx(v_dst + r * duvp, f->cr.data + r * f->cr.width, c_w);
    }
    __asm__ volatile("emms" ::: "memory");
    (void)VTBL(pSurf, MP_DDS_VTBL)->Unlock(pSurf, HX_NULL);
}

/* ============================================================================
 * Entrypoint
 * ============================================================================ */

void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);
    g_hHeap = GetProcessHeap();

    HX_LARGE_INTEGER qpf_li; qpf_li.QuadPart = 1;
    QueryPerformanceFrequency(&qpf_li);
    g_qpf = (uint64_t)(qpf_li.QuadPart > 0 ? qpf_li.QuadPart : 1);

    const char *cmd = GetCommandLineA();
    char tok[160], mpg_path[160], bgm_path[160], log_path[160];
    mpg_path[0] = '\0'; bgm_path[0] = '\0';
    memcpy(log_path, "MPEG_LOG.TXT", 13u);

    uint32_t req_res = 0u, req_bpp = 16u, max_frames = 0u, settle_ms = 0u;
    uint8_t  loop = 0u, bench = 0u, no_audio = 0u, has_settle_arg = 0u;

    (void)next_arg(&cmd, tok, sizeof(tok));
    while (next_arg(&cmd, tok, sizeof(tok))) {
        if (c_strieq(tok, "--res") && next_arg(&cmd, tok, sizeof(tok))) req_res = parse_u32(tok);
        else if (c_strieq(tok, "--bpp") && next_arg(&cmd, tok, sizeof(tok))) req_bpp = parse_u32(tok);
        else if (c_strieq(tok, "--max-frames") && next_arg(&cmd, tok, sizeof(tok))) max_frames = parse_u32(tok);
        else if (c_strieq(tok, "--settle") && next_arg(&cmd, tok, sizeof(tok))) { settle_ms = parse_u32(tok); has_settle_arg = 1u; }
        else if (c_strieq(tok, "--bgm") && next_arg(&cmd, tok, sizeof(tok))) memcpy(bgm_path, tok, c_len(tok) + 1u);
        else if (c_strieq(tok, "--log") && next_arg(&cmd, tok, sizeof(tok))) memcpy(log_path, tok, c_len(tok) + 1u);
        else if (c_strieq(tok, "--loop")) loop = 1u;
        else if (c_strieq(tok, "--bench")) bench = 1u;
        else if (c_strieq(tok, "--no-audio")) no_audio = 1u;
        else if (mpg_path[0] == '\0') memcpy(mpg_path, tok, c_len(tok) + 1u);
    }
    if (!has_settle_arg) settle_ms = bench ? 0u : 1500u;

    g_hLog = CreateFileA(log_path, HX_GENERIC_WRITE, HX_FILE_SHARE_RD, HX_NULL,
                         HX_CREATE_ALWAYS, HX_FILE_ATTR_NORM, HX_NULL);

    log_str("=== HXMPEG (HX-DOS-X MPEG-1 + NV11 PVIDEO Player) ===\r\n");
    if (mpg_path[0] == '\0') {
        log_str("Usage: HXMPEG <file.mpg> [--res 640|800|1024] [--bpp 16|32] [--bgm file.mid] [--loop] [--bench] [--max-frames N]\r\n");
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    /* Open MPEG-1 file (in-memory for <=16MB, streaming callbacks for larger files) */
    void *hf = CreateFileA(mpg_path, HX_GENERIC_READ, HX_FILE_SHARE_RD, HX_NULL,
                           HX_OPEN_EXISTING, HX_FILE_ATTR_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) {
        log_str("ERROR: cannot open "); log_str(mpg_path); log_str("\r\nHXMPEG_RESULT=FAIL\r\n");
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    uint32_t fsz = GetFileSize(hf, HX_NULL);
    uint8_t *file_mem = HX_NULL;
    mpg_file_ctx_t sctx;
    memset(&sctx, 0, sizeof(sctx));
    plm_t *plm = HX_NULL;

    if (fsz <= 16u * 1024u * 1024u) {
        file_mem = (uint8_t *)VirtualAlloc(HX_NULL, fsz, HX_MEM_COMMIT, HX_PAGE_RW);
        uint32_t nr = 0u;
        if (!file_mem || !ReadFile(hf, file_mem, fsz, &nr, HX_NULL) || nr != fsz) {
            CloseHandle(hf);
            log_str("ERROR: ReadFile failed\r\nHXMPEG_RESULT=FAIL\r\n");
            if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
            ExitProcess(1u);
        }
        CloseHandle(hf);
        hf = HX_INVALID_HANDLE;
        plm = plm_create_with_memory(file_mem, fsz, 0);
    } else {
        sctx.hf = hf;
        sctx.file_size = fsz;
        sctx.chunk = (uint8_t *)hx_malloc(STREAM_CHUNK_SZ);
        plm_buffer_t *pbuf = plm_buffer_create_with_callbacks(
            mpg_load_cb, mpg_seek_cb, mpg_tell_cb, fsz, &sctx);
        plm = pbuf ? plm_create_with_buffer(pbuf, 1) : HX_NULL;
    }

    if (!plm || !plm_has_headers(plm)) {
        log_str("ERROR: invalid MPEG-1 PS file\r\nHXMPEG_RESULT=FAIL\r\n");
        if (plm) plm_destroy(plm);
        if (sctx.chunk) hx_free(sctx.chunk);
        if (hf != HX_INVALID_HANDLE) CloseHandle(hf);
        if (file_mem) VirtualFree(file_mem, 0u, HX_MEM_RELEASE);
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    uint32_t vid_w = (uint32_t)plm_get_width(plm);
    uint32_t vid_h = (uint32_t)plm_get_height(plm);
    double   fps   = plm_get_framerate(plm);
    if (fps < 1.0 || fps > 120.0) fps = 29.97;
    uint32_t num_aud = (uint32_t)plm_get_num_audio_streams(plm);
    uint32_t aud_sr  = (num_aud > 0u) ? (uint32_t)plm_get_samplerate(plm) : 0u;

    plm_set_loop(plm, loop ? 1 : 0);
    if (no_audio || num_aud == 0u) plm_set_audio_enabled(plm, 0);

    uint32_t scr_w = 640u, scr_h = 480u;
    if (req_res == 800u)      { scr_w = 800u; scr_h = 600u; }
    else if (req_res == 1024u){ scr_w = 1024u; scr_h = 768u; }
    else if (req_res == 0u) {
        if (vid_w > 800u || vid_h > 600u)      { scr_w = 1024u; scr_h = 768u; }
        else if (vid_w > 640u || vid_h > 480u) { scr_w = 800u; scr_h = 600u; }
    }
    if (req_bpp != 32u) req_bpp = 16u;

    log_str("  FILE="); log_str(mpg_path);
    log_str(" SIZE="); log_u32(fsz);
    log_str(" VID="); log_u32(vid_w); log_str("x"); log_u32(vid_h);
    log_str(" FPS_X10="); log_u32((uint32_t)(fps * 10.0 + 0.5));
    log_str(" AUD_STREAMS="); log_u32(num_aud);
    log_str(" SR="); log_u32(aud_sr);
    log_str(" MODE="); log_u32(scr_w); log_str("x"); log_u32(scr_h); log_str("x"); log_u32(req_bpp);
    log_str("\r\n");

    /* Optional MIDI BGM (loaded before display init; started AFTER Frame 0!) */
    uint8_t has_bgm = 0u;
    if (bgm_path[0] != '\0') {
        has_bgm = (uint8_t)bgm_load(bgm_path);
        log_str(has_bgm ? "  BGM=READY\r\n" : "  BGM=SKIPPED\r\n");
    }

    /* Decode Frame 0 first so we know exact macroblock plane dimensions */
    uint64_t t_dec0 = qpc_now();
    plm_frame_t *frame = plm_decode_video(plm);
    uint64_t decode_ticks = qpc_now() - t_dec0;
    if (!frame) {
        log_str("ERROR: no decodable video frames\r\nHXMPEG_RESULT=FAIL\r\n");
        plm_destroy(plm);
        if (sctx.chunk) hx_free(sctx.chunk);
        if (hf != HX_INVALID_HANDLE) CloseHandle(hf);
        if (file_mem) VirtualFree(file_mem, 0u, HX_MEM_RELEASE);
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    /* Initialize DirectDraw7 */
    void *pDD7 = HX_NULL, *pPrim = HX_NULL, *pOvl = HX_NULL, *pBack = HX_NULL;
    mp2_audio_t mp2;
    memset(&mp2, 0, sizeof(mp2));
    if (DirectDrawCreateEx(HX_NULL, &pDD7, &kIID_IDirectDraw7, HX_NULL) != DD_OK || !pDD7) {
        log_str("ERROR: DirectDrawCreateEx failed\r\nHXMPEG_RESULT=FAIL\r\n");
        goto cleanup_fail;
    }
    (void)VTBL(pDD7, MP_DD7_VTBL)->SetCooperativeLevel(pDD7, HX_NULL, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE);
    if (VTBL(pDD7, MP_DD7_VTBL)->SetDisplayMode2(pDD7, scr_w, scr_h, req_bpp, 0u, 0u) != DD_OK) {
        /* Fallback to 640x480x16 if requested mode unavailable */
        scr_w = 640u; scr_h = 480u; req_bpp = 16u;
        if (VTBL(pDD7, MP_DD7_VTBL)->SetDisplayMode2(pDD7, scr_w, scr_h, req_bpp, 0u, 0u) != DD_OK) {
            log_str("ERROR: SetDisplayMode failed\r\nHXMPEG_RESULT=FAIL\r\n");
            goto cleanup_fail;
        }
    }

    MP_DDSURFACEDESC ddsd; memset(&ddsd, 0, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd); ddsd.dwFlags = DDSD_CAPS;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (VTBL(pDD7, MP_DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pPrim, HX_NULL) != DD_OK || !pPrim) {
        log_str("ERROR: CreatePrimary failed\r\nHXMPEG_RESULT=FAIL\r\n");
        goto cleanup_fail;
    }

    memset(&ddsd, 0, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_BACKBUFFERCOUNT | DDSD_PIXELFORMAT;
    ddsd.dwWidth  = frame->y.width;
    ddsd.dwHeight = frame->y.height;
    ddsd.dwBackBufferCount = 1u;
    ddsd.ddsCaps.dwCaps = DDSCAPS_OVERLAY | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    ddsd.ddpfPixelFormat.dwSize   = sizeof(MP_DDPIXELFORMAT);
    ddsd.ddpfPixelFormat.dwFlags  = DDPF_FOURCC;
    ddsd.ddpfPixelFormat.dwFourCC = HX_FOURCC_I420;
    if (VTBL(pDD7, MP_DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pOvl, HX_NULL) != DD_OK || !pOvl) {
        log_str("ERROR: CreateOverlay(I420) failed\r\nHXMPEG_RESULT=FAIL\r\n");
        goto cleanup_fail;
    }
    MP_DDSCAPS bcaps; bcaps.dwCaps = DDSCAPS_BACKBUFFER;
    (void)VTBL(pOvl, MP_DDS_VTBL)->GetAttachedSurface(pOvl, &bcaps, &pBack);

    /* Compute aspect-ratio-preserving centered destination rectangle */
    uint32_t dst_w = scr_w;
    uint32_t dst_h = hx_udiv64_32((uint64_t)scr_w * vid_h, vid_w ? vid_w : 1u);
    if (dst_h > scr_h) {
        dst_h = scr_h;
        dst_w = hx_udiv64_32((uint64_t)scr_h * vid_w, vid_h ? vid_h : 1u);
    }
    dst_w &= ~1u; dst_h &= ~1u;
    MP_RECT rcSrc = { 0, 0, (int32_t)vid_w, (int32_t)vid_h };
    MP_RECT rcDst = {
        (int32_t)((scr_w - dst_w) / 2u),
        (int32_t)((scr_h - dst_h) / 2u),
        (int32_t)((scr_w + dst_w) / 2u),
        (int32_t)((scr_h + dst_h) / 2u)
    };
    uint32_t ck = (req_bpp == 16u) ? 0xF81Fu : 0x00FF00FFu;
    draw_colorkey_bg(pPrim, scr_w, scr_h, req_bpp, &rcDst, ck);

    /* === FIRST-FRAME BARRIER + MONITOR MODE-SWITCH SETTLE DELAY === */
    uint64_t t_flip0 = qpc_now();
    copy_i420_frame(pOvl, frame);
    MP_DDOVERLAYFX ovlfx; memset(&ovlfx, 0, sizeof(ovlfx));
    ovlfx.dwSize = sizeof(ovlfx);
    ovlfx.dckDestColorkey.lo = ck;
    ovlfx.dckDestColorkey.hi = ck;
    (void)VTBL(pOvl, MP_DDS_VTBL)->UpdateOverlay(
        pOvl, &rcSrc, pPrim, &rcDst, HX_DDOVER_SHOW | HX_DDOVER_KEYDESTOVERRIDE, &ovlfx);
    uint64_t flip_ticks = qpc_now() - t_flip0;
    uint32_t frames_done = 1u;
    uint32_t frames_dropped = 0u;
    uint8_t  user_quit = 0u;

    /* Pre-fill MP2 buffer silently while waiting for monitor mode switch to settle */
    if (!no_audio && num_aud > 0u) {
        if (mp2_audio_init(&mp2, aud_sr)) {
            mp2_audio_pump(&mp2, plm, 0u);
        }
    }
    if (settle_ms > 0u) {
        uint32_t waited = 0u;
        while (waited < settle_ms) {
            if (poll_key() == 1) { user_quit = 1u; break; }
            Sleep(20u);
            waited += 20u;
        }
    }

    /* Start audio strictly AFTER Frame 0 is visible on the physical monitor */
    if (!user_quit) {
        if (mp2.pDSB) mp2_audio_pump(&mp2, plm, 1u);
        if (has_bgm)  bgm_start();
    }

    uint64_t t_start = qpc_now();
    uint64_t frame_period_us = hx_udivmod64(1000000000ULL, (uint64_t)(fps * 1000.0 + 0.5), HX_NULL);
    if (frame_period_us == 0ULL) frame_period_us = 33367ULL;
    uint8_t  paused = 0u;
    uint64_t pause_us_acc = 0ULL;

    while (!user_quit && (max_frames == 0u || frames_done < max_frames)) {
        int32_t k = poll_key();
        if (k == 1) break;
        if (k == 2) {
            uint64_t tp0 = qpc_now();
            paused ^= 1u;
            while (paused) {
                int32_t pk = poll_key();
                if (pk == 1) { user_quit = 1u; break; }
                if (pk == 2) { paused = 0u; break; }
                Sleep(10u);
            }
            pause_us_acc += (uint64_t)qpc_to_us(qpc_now() - tp0);
            if (user_quit) break;
        }

        if (mp2.pDSB) mp2_audio_pump(&mp2, plm, 1u);
        if (has_bgm)  bgm_tick();

        uint64_t td0 = qpc_now();
        frame = plm_decode_video(plm);
        decode_ticks += (qpc_now() - td0);
        if (!frame) break;

        /* Yield right after heavy decode so DSOUND mixer thread never starves */
        if (mp2.pDSB) mp2_audio_pump(&mp2, plm, 1u);
        Sleep(0u);

        uint64_t target_pts_us = (frame->time > 0.0)
            ? (uint64_t)(frame->time * 1000000.0)
            : ((uint64_t)frames_done * frame_period_us);

        /* Audio-master-clock A/V sync (falls back to QPC after audio EOF or on video-only clips) */
        if (!bench) {
            for (;;) {
                int32_t wk = poll_key();
                if (wk == 1) { user_quit = 1u; break; }
                if (mp2.pDSB) mp2_audio_pump(&mp2, plm, 1u);
                if (has_bgm)  bgm_tick();

                uint64_t clk_us = (mp2.started && !mp2.eof && mp2.samplerate > 0u)
                    ? mp2_audio_clock_us(&mp2)
                    : ((uint64_t)qpc_to_us(qpc_now() - t_start) - pause_us_acc);
                if (clk_us >= target_pts_us) break;
                uint64_t rem = target_pts_us - clk_us;
                if (rem > 2000ULL) Sleep(1u);
            }
            if (user_quit) break;

            uint64_t clk_now = (mp2.started && !mp2.eof && mp2.samplerate > 0u)
                ? mp2_audio_clock_us(&mp2)
                : ((uint64_t)qpc_to_us(qpc_now() - t_start) - pause_us_acc);
            if (clk_now > target_pts_us + 100000ULL) {
                /* Over 100 ms behind audio: keep decoded reference frame, skip present to catch up */
                frames_dropped++;
                frames_done++;
                continue;
            }
        }

        uint64_t tf0 = qpc_now();
        void *target = pBack ? pBack : pOvl;
        copy_i420_frame(target, frame);
        if (pBack) {
            /* Always DDFLIP_NOVSYNC: NV11 PVIDEO latches atomically at VBlank without 60Hz quantization stalls */
            (void)VTBL(pOvl, MP_DDS_VTBL)->Flip(pOvl, HX_NULL, DDFLIP_NOVSYNC);
        } else {
            (void)VTBL(pOvl, MP_DDS_VTBL)->UpdateOverlay(
                pOvl, &rcSrc, pPrim, &rcDst, HX_DDOVER_SHOW | HX_DDOVER_KEYDESTOVERRIDE, &ovlfx);
        }
        flip_ticks += (qpc_now() - tf0);
        frames_done++;
        Sleep(0u);
    }

    uint32_t total_us = qpc_to_us(qpc_now() - t_start);
    HX_NV11_OVL_STATS ovl_st; memset(&ovl_st, 0, sizeof(ovl_st));
    (void)VTBL(pDD7, MP_DD7_VTBL)->GetDeviceIdentifier(pDD7, &ovl_st, HX_DDID_NV11_OVL_STATS_FLAG);

    (void)VTBL(pOvl, MP_DDS_VTBL)->UpdateOverlay(pOvl, HX_NULL, pPrim, HX_NULL, HX_DDOVER_HIDE, HX_NULL);
    mp2_audio_close(&mp2);
    bgm_stop();
    if (pBack) VTBL(pBack, MP_DDS_VTBL)->Release(pBack);
    VTBL(pOvl, MP_DDS_VTBL)->Release(pOvl);
    VTBL(pPrim, MP_DDS_VTBL)->Release(pPrim);
    VTBL(pDD7, MP_DD7_VTBL)->RestoreDisplayMode(pDD7);
    VTBL(pDD7, MP_DD7_VTBL)->Release(pDD7);

    plm_destroy(plm);
    if (sctx.chunk) hx_free(sctx.chunk);
    if (hf != HX_INVALID_HANDLE) CloseHandle(hf);
    if (file_mem) VirtualFree(file_mem, 0u, HX_MEM_RELEASE);

    log_str("  OVL_HW="); log_u32(ovl_st.ovl_hw_active);
    log_str(" SSE1_PACK="); log_u32(ovl_st.sse1_pack_active);
    log_str(" FRAMES="); log_u32(frames_done);
    log_str(" DROPPED="); log_u32(frames_dropped);
    log_str(" AUD_FRAMES="); log_u32(mp2.aud_frames);
    log_str(" UNDERRUNS="); log_u32(mp2.underruns);
    log_str(" AVG_DEC_US="); log_u32(qpc_to_us(decode_ticks) / frames_done);
    log_str(" AVG_FLIP_US="); log_u32(qpc_to_us(flip_ticks) / frames_done);
    log_str(" FPS="); log_fps_x10(frames_done > 1u ? frames_done - 1u : 1u, total_us);
    log_str("\r\nHXMPEG_RESULT=PASS\r\n");
    if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
    ExitProcess(0u);

cleanup_fail:
    mp2_audio_close(&mp2);
    bgm_stop();
    if (pBack) VTBL(pBack, MP_DDS_VTBL)->Release(pBack);
    if (pOvl)  VTBL(pOvl, MP_DDS_VTBL)->Release(pOvl);
    if (pPrim) VTBL(pPrim, MP_DDS_VTBL)->Release(pPrim);
    if (pDD7)  { VTBL(pDD7, MP_DD7_VTBL)->RestoreDisplayMode(pDD7); VTBL(pDD7, MP_DD7_VTBL)->Release(pDD7); }
    if (plm)   plm_destroy(plm);
    if (sctx.chunk) hx_free(sctx.chunk);
    if (hf != HX_INVALID_HANDLE) CloseHandle(hf);
    if (file_mem) VirtualFree(file_mem, 0u, HX_MEM_RELEASE);
    if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
    ExitProcess(1u);
}
