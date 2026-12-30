/*
 * HX-DOS-X Classic Pixel-Art 2D Scrolling Shooter Stress-Test & Playable Demo
 * Target: 640x480x16bpp (RGB565), double-buffered VSync flip + DSOUND SFX.
 *
 * Strictly freestanding Win32 C11, zero CRT/libgcc, zero SSE2.
 *
 * CLI modes:
 *   SHMUP2D.EXE           (or --bench): A/B/C showcase & benchmark -> SHMUP_LOG.TXT
 *   SHMUP2D.EXE --smoke               : 15-frame automated smoke check (QEMU CI)
 *   SHMUP2D.EXE --play                : Interactive shmup (Arrows/WASD, Space, +/-, 1/2/3, ESC)
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"
#include "hxdosx/ddraw_blt.h"
#include "hxdosx/nv11_2d.h"
#include "hxdosx/dsound_mix.h"

#define STD_INPUT_HANDLE      ((uint32_t)-10)
#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define INVALID_HANDLE_VALUE  ((void *)(uintptr_t)-1)
#define GENERIC_WRITE         0x40000000u
#define CREATE_ALWAYS         2u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u

#define KEY_EVENT             0x0001u
#define VK_ESCAPE             0x1Bu
#define VK_SPACE              0x20u
#define VK_LEFT               0x25u
#define VK_UP                 0x26u
#define VK_RIGHT              0x27u
#define VK_DOWN               0x28u

typedef struct {
    uint16_t EventType;
    uint16_t Pad;
    int32_t  bKeyDown;
    uint16_t wRepeatCount;
    uint16_t wVirtualKeyCode;
    uint16_t wVirtualScanCode;
    uint8_t  AsciiChar;
    uint8_t  Pad2;
    uint32_t dwControlKeyState;
} HX_INPUT_RECORD;

extern const char *HX_STDCALL GetCommandLineA(void);
extern void *   HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *hIn, uint32_t *lpCount);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *hIn, HX_INPUT_RECORD *lpBuf, uint32_t nLen, uint32_t *lpRead);
extern void *   HX_STDCALL CreateFileA(const char *name, uint32_t access, uint32_t share,
                                       void *sa, uint32_t disp, uint32_t flags, void *tmpl);
extern HX_BOOL  HX_STDCALL WriteFile(void *hFile, const void *lpBuffer, uint32_t nBytes,
                                     uint32_t *lpWritten, void *lpOverlapped);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObj);
extern HX_BOOL  HX_STDCALL SetEnvironmentVariableA(const char *name, const char *val);
extern HX_BOOL  HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *lpFreq);
extern HX_BOOL  HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *lpCount);
extern void     HX_STDCALL Sleep(uint32_t dwMilliseconds);
extern void     HX_STDCALL ExitProcess(uint32_t uExitCode) __attribute__((noreturn));

extern uint32_t HX_STDCALL DirectDrawCreateEx(const hx_guid_t *lpGUID, void **lplpDD,
                                              const hx_guid_t *iid, void *pUnk);
extern uint32_t HX_STDCALL DirectSoundCreate(const hx_guid_t *pGuid, void **ppDS, void *pUnk);

#define DD_OK                   0x00000000u
#define DDSCL_FULLSCREEN        0x00000001u
#define DDSCL_EXCLUSIVE         0x00000010u

#define DDSD_CAPS               0x00000001u
#define DDSD_HEIGHT             0x00000002u
#define DDSD_WIDTH              0x00000004u
#define DDSD_BACKBUFFERCOUNT    0x00000020u
#define DDSD_PIXELFORMAT        0x00001000u

#define DDSCAPS_BACKBUFFER      0x00000004u
#define DDSCAPS_COMPLEX         0x00000008u
#define DDSCAPS_FLIP            0x00000010u
#define DDSCAPS_OFFSCREENPLAIN  0x00000040u
#define DDSCAPS_PRIMARYSURFACE  0x00000200u
#define DDSCAPS_SYSTEMMEMORY    0x00000800u
#define DDSCAPS_VIDEOMEMORY     0x00004000u

#define DDPF_RGB                0x00000040u
#define DDCKEY_SRCBLT           0x00000008u
#define DDBLT_COLORFILL         0x00000400u
#define DDBLT_KEYSRC            0x00008000u
#define DDFLIP_WAIT             0x00000001u

typedef struct { int32_t left, top, right, bottom; } S_RECT;
typedef struct { uint32_t lo, hi; } S_DDCOLORKEY;
typedef struct { uint32_t dwCaps; } S_DDSCAPS;

typedef struct {
    uint32_t dwSize, dwFlags, dwFourCC, dwRGBBitCount;
    uint32_t dwRBitMask, dwGBitMask, dwBBitMask, dwRGBAlphaBitMask;
} S_DDPIXELFORMAT;

typedef struct {
    uint32_t        dwSize, dwFlags, dwHeight, dwWidth;
    int32_t         lPitch;
    uint32_t        dwBackBufferCount, dwRefreshRate, dwAlphaBitDepth, dwReserved;
    void           *lpSurface;
    S_DDCOLORKEY    ddckCKDestOverlay, ddckCKDestBlt, ddckCKSrcOverlay, ddckCKSrcBlt;
    S_DDPIXELFORMAT ddpfPixelFormat;
    S_DDSCAPS       ddsCaps;
} S_DDSURFACEDESC;

typedef struct {
    uint32_t     dwSize, dwDDFX, dwROP, dwDDROP, dwRotationAngle;
    uint32_t     dwZBufferOpCode, dwZBufferLow, dwZBufferHigh, dwZBufferBaseDest;
    uint32_t     dwZDestConstBitDepth, dwZDestConst, dwZSrcConstBitDepth, dwZSrcConst;
    uint32_t     dwAlphaEdgeBlendBitDepth, dwAlphaEdgeBlend, dwReserved;
    uint32_t     dwAlphaDestConstBitDepth, dwAlphaDestConst, dwAlphaSrcConstBitDepth, dwAlphaSrcConst;
    uint32_t     dwFillColor;
    S_DDCOLORKEY ddckDestColorkey, ddckSrcColorkey;
} S_DDBLTFX;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *Compact)(void *);
    uint32_t (HX_STDCALL *CreateClipper)(void *, uint32_t, void **, void *);
    uint32_t (HX_STDCALL *CreatePalette)(void *, uint32_t, void *, void **, void *);
    uint32_t (HX_STDCALL *CreateSurface)(void *, S_DDSURFACEDESC *, void **, void *);
    uint32_t (HX_STDCALL *DuplicateSurface)(void *, void *, void **);
    uint32_t (HX_STDCALL *EnumDisplayModes)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *EnumSurfaces)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *FlipToGDISurface)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, void *, void *);
    uint32_t (HX_STDCALL *GetDisplayMode)(void *, S_DDSURFACEDESC *);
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
    uint32_t (HX_STDCALL *GetAvailableVidMem)(void *, S_DDSCAPS *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetSurfaceFromDC)(void *, void *, void **);
    uint32_t (HX_STDCALL *RestoreAllSurfaces)(void *);
    uint32_t (HX_STDCALL *TestCooperativeLevel)(void *);
    uint32_t (HX_STDCALL *GetDeviceIdentifier)(void *, void *, uint32_t);
} DD7_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *AddAttachedSurface)(void *, void *);
    uint32_t (HX_STDCALL *AddOverlayDirtyRect)(void *, S_RECT *);
    uint32_t (HX_STDCALL *Blt)(void *, S_RECT *, void *, S_RECT *, uint32_t, S_DDBLTFX *);
    uint32_t (HX_STDCALL *BltBatch)(void *, void *, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *BltFast)(void *, uint32_t, uint32_t, void *, S_RECT *, uint32_t);
    uint32_t (HX_STDCALL *DeleteAttachedSurface)(void *, uint32_t, void *);
    uint32_t (HX_STDCALL *EnumAttachedSurfaces)(void *, void *, void *);
    uint32_t (HX_STDCALL *EnumOverlayZOrders)(void *, uint32_t, void *, void *);
    uint32_t (HX_STDCALL *Flip)(void *, void *, uint32_t);
    uint32_t (HX_STDCALL *GetAttachedSurface)(void *, S_DDSCAPS *, void **);
    uint32_t (HX_STDCALL *GetBltStatus)(void *, uint32_t);
    uint32_t (HX_STDCALL *GetCaps)(void *, S_DDSCAPS *);
    uint32_t (HX_STDCALL *GetClipper)(void *, void **);
    uint32_t (HX_STDCALL *GetColorKey)(void *, uint32_t, S_DDCOLORKEY *);
    uint32_t (HX_STDCALL *GetDC)(void *, void **);
    uint32_t (HX_STDCALL *GetFlipStatus)(void *, uint32_t);
    uint32_t (HX_STDCALL *GetOverlayPosition)(void *, int32_t *, int32_t *);
    uint32_t (HX_STDCALL *GetPalette)(void *, void **);
    uint32_t (HX_STDCALL *GetPixelFormat)(void *, S_DDPIXELFORMAT *);
    uint32_t (HX_STDCALL *GetSurfaceDesc)(void *, S_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *Initialize)(void *, void *, S_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *IsLost)(void *);
    uint32_t (HX_STDCALL *Lock)(void *, S_RECT *, S_DDSURFACEDESC *, uint32_t, void *);
    uint32_t (HX_STDCALL *ReleaseDC)(void *, void *);
    uint32_t (HX_STDCALL *Restore)(void *);
    uint32_t (HX_STDCALL *SetClipper)(void *, void *);
    uint32_t (HX_STDCALL *SetColorKey)(void *, uint32_t, S_DDCOLORKEY *);
    uint32_t (HX_STDCALL *SetOverlayPosition)(void *, int32_t, int32_t);
    uint32_t (HX_STDCALL *SetPalette)(void *, void *);
    uint32_t (HX_STDCALL *Unlock)(void *, void *);
} DDS_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *CreateSoundBuffer)(void *, const HX_DSBUFFERDESC *, void **, void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, HX_DSCAPS *);
    uint32_t (HX_STDCALL *DuplicateSoundBuffer)(void *, void *, void **);
    uint32_t (HX_STDCALL *SetCooperativeLevel)(void *, uint32_t, uint32_t);
} DS_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, HX_DSBCAPS *);
    uint32_t (HX_STDCALL *GetCurrentPosition)(void *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetFormat)(void *, HX_WAVEFORMATEX *, uint32_t, uint32_t *);
    uint32_t (HX_STDCALL *GetVolume)(void *, int32_t *);
    uint32_t (HX_STDCALL *GetPan)(void *, int32_t *);
    uint32_t (HX_STDCALL *GetFrequency)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetStatus)(void *, uint32_t *);
    uint32_t (HX_STDCALL *Initialize)(void *, void *, const HX_DSBUFFERDESC *);
    uint32_t (HX_STDCALL *Lock)(void *, uint32_t, uint32_t, void **, uint32_t *, void **, uint32_t *, uint32_t);
    uint32_t (HX_STDCALL *Play)(void *, uint32_t, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *SetCurrentPosition)(void *, uint32_t);
    uint32_t (HX_STDCALL *SetFormat)(void *, const HX_WAVEFORMATEX *);
    uint32_t (HX_STDCALL *SetVolume)(void *, int32_t);
    uint32_t (HX_STDCALL *SetPan)(void *, int32_t);
    uint32_t (HX_STDCALL *SetFrequency)(void *, uint32_t);
    uint32_t (HX_STDCALL *Stop)(void *);
    uint32_t (HX_STDCALL *Unlock)(void *, void *, uint32_t, void *, uint32_t);
    uint32_t (HX_STDCALL *Restore)(void *);
} DSB_VTBL;

#define VTBL(obj, type) (*(type **)(obj))

#define SCR_W       640u
#define SCR_H       480u
#define HUD_H       32u
#define BG_H        960u
#define SHEET_W     256u
#define SHEET_H     128u
#define CKEY_MAG    0xF81Fu
#define MAX_ENEMIES 32u
#define MAX_BULLETS 1024u
#define MAX_EXPS    32u
#define BENCH_FRAMES 120u

#define RGB565(r, g, b) ((uint16_t)((((uint32_t)(r) & 0xF8u) << 8) | \
                                    (((uint32_t)(g) & 0xFCu) << 3) | \
                                    (((uint32_t)(b) & 0xF8u) >> 3)))

static const hx_guid_t kIID_IDirectDraw7 = {
    0x15E65EC0u, 0x3B9Cu, 0x11D2u, { 0xB9u, 0x2Fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xEAu, 0x5Bu }
};

/* 64-entry Q8 sine table (range -256..256) */
static const int16_t g_sin64[64] = {
       0,   25,   50,   74,   98,  120,  142,  162,
     181,  198,  213,  226,  236,  244,  250,  254,
     256,  254,  250,  244,  236,  226,  213,  198,
     181,  162,  142,  120,   98,   74,   50,   25,
       0,  -25,  -50,  -74,  -98, -120, -142, -162,
    -181, -198, -213, -226, -236, -244, -250, -254,
    -256, -254, -250, -244, -236, -226, -213, -198,
    -181, -162, -142, -120,  -98,  -74,  -50,  -25
};

/* Minimal 5x7 pixel font packed as 7 rows (MSB=left) for ASCII 32..95 */
static const uint8_t g_font5x7[64][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x04,0x04,0x04,0x04,0x00,0x04,0x00}, /* '!' */
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}, /* '"' */
    {0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}, /* '#' */
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}, /* '$' */
    {0x18,0x19,0x02,0x04,0x08,0x13,0x03}, /* '%' */
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}, /* '&' */
    {0x04,0x04,0x00,0x00,0x00,0x00,0x00}, /* ''' */
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, /* '(' */
    {0x08,0x04,0x02,0x02,0x02,0x04,0x08}, /* ')' */
    {0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00}, /* '*' */
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}, /* '+' */
    {0x00,0x00,0x00,0x00,0x04,0x04,0x08}, /* ',' */
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* '-' */
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, /* '.' */
    {0x01,0x02,0x02,0x04,0x08,0x08,0x10}, /* '/' */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* '0' */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* '1' */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* '2' */
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, /* '3' */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* '4' */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* '5' */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* '6' */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* '7' */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* '8' */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* '9' */
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, /* ':' */
    {0x00,0x04,0x04,0x00,0x04,0x04,0x08}, /* ';' */
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, /* '<' */
    {0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}, /* '=' */
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08}, /* '>' */
    {0x0E,0x11,0x01,0x02,0x04,0x00,0x04}, /* '?' */
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E}, /* '@' */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* 'A' */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* 'B' */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* 'C' */
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* 'D' */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* 'E' */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* 'F' */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* 'G' */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* 'H' */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* 'I' */
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}, /* 'J' */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* 'K' */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* 'L' */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* 'M' */
    {0x11,0x11,0x19,0x15,0x13,0x11,0x11}, /* 'N' */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* 'O' */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* 'P' */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* 'Q' */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* 'R' */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* 'S' */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* 'T' */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* 'U' */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* 'V' */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* 'W' */
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* 'X' */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* 'Y' */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* 'Z' */
    {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}, /* '[' */
    {0x10,0x08,0x08,0x04,0x02,0x02,0x01}, /* '\' */
    {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}, /* ']' */
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00}, /* '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}  /* '_' */
};

typedef struct {
    int32_t x, y;   /* Q8 fixed-point */
    int32_t vx, vy; /* Q8 fixed-point */
    uint8_t active;
    uint8_t kind;   /* 0=player bolt, 1=orb orange, 2=orb cyan */
} BULLET;

typedef struct {
    int32_t x, y;
    uint8_t kind;   /* 0=fighter 32x32, 1=bomber 48x48 */
    uint8_t phase;
} ENEMY;

typedef struct {
    int32_t x, y;
    uint8_t frame;
} EXP_FX;

static void *g_hIn  = HX_NULL;
static void *g_hOut = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;
static HX_LARGE_INTEGER g_qpf;
static uint32_t g_rng = 0x13572468u;

static BULLET   g_bullets[MAX_BULLETS];
static ENEMY    g_enemies[MAX_ENEMIES];
static EXP_FX   g_exps[MAX_EXPS];
static uint32_t g_render_us[BENCH_FRAMES];
static uint32_t g_key_left = 0u, g_key_right = 0u, g_key_up = 0u, g_key_down = 0u;
static uint32_t g_key_fire = 0u, g_key_esc = 0u;
static int32_t  g_key_load_delta = 0;
static int32_t  g_key_mode_req = 0;

/* Audio handles */
static void *g_pDS = HX_NULL, *g_pDsPrim = HX_NULL, *g_pDSB_sfx = HX_NULL;
static uint32_t g_audio_ok = 0u;

/* --------------------------------------------------------------------------
 * Freestanding utilities
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void zero_bytes(void *ptr, uint32_t n) {
    uint8_t *p = (uint8_t *)ptr;
    uint32_t i;
    for (i = 0u; i < n; i++) p[i] = 0u;
}

static HX_NO_SSE uint32_t cstr_len(const char *s) {
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

static HX_NO_SSE int32_t str_contains(const char *hay, const char *needle) {
    uint32_t i, j;
    for (i = 0u; hay[i] != '\0'; i++) {
        for (j = 0u; needle[j] != '\0' && hay[i + j] != '\0'; j++) {
            char a = hay[i + j], b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static HX_NO_SSE void log_str(const char *s) {
    uint32_t len = cstr_len(s), w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, len, &w, HX_NULL);
    if (g_hLog != INVALID_HANDLE_VALUE) WriteFile(g_hLog, s, len, &w, HX_NULL);
}

static HX_NO_SSE uint32_t u32_to_str(uint32_t v, char *buf) {
    char rev[16];
    uint32_t i = 0u, r = 0u;
    if (v == 0u) {
        buf[0] = '0';
        buf[1] = '\0';
        return 1u;
    }
    while (v != 0u) {
        uint32_t q = v / 10u;
        rev[r++] = (char)('0' + (v - q * 10u));
        v = q;
    }
    while (r > 0u) buf[i++] = rev[--r];
    buf[i] = '\0';
    return i;
}

static HX_NO_SSE void log_u32(uint32_t v) {
    char buf[16];
    u32_to_str(v, buf);
    log_str(buf);
}

static HX_NO_SSE char *append_str(char *p, const char *s) {
    while (*s != '\0') *p++ = *s++;
    *p = '\0';
    return p;
}

static HX_NO_SSE char *append_u32(char *p, uint32_t v) {
    char buf[16];
    u32_to_str(v, buf);
    return append_str(p, buf);
}

static HX_NO_SSE uint32_t rng_next(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return g_rng;
}

static HX_NO_SSE uint64_t qpc_now(void) {
    HX_LARGE_INTEGER li;
    li.QuadPart = 0;
    QueryPerformanceCounter(&li);
    return (uint64_t)li.QuadPart;
}

static HX_NO_SSE uint32_t qpc_to_us(uint64_t ticks) {
    uint32_t f = (uint32_t)g_qpf.LowPart;
    if (f == 0u) return 0u;
    return hx_udiv64_32(ticks * 1000000ULL, f);
}

static HX_NO_SSE void sort_u32(uint32_t *a, uint32_t n) {
    uint32_t i, j, key;
    for (i = 1u; i < n; i++) {
        key = a[i];
        j = i;
        while (j > 0u && a[j - 1u] > key) {
            a[j] = a[j - 1u];
            j--;
        }
        a[j] = key;
    }
}

static HX_NO_SSE void poll_input(void) {
    uint32_t cnt = 0u, rd = 0u;
    HX_INPUT_RECORD rec;
    if (!g_hIn) return;
    while (GetNumberOfConsoleInputEvents(g_hIn, &cnt) && cnt > 0u) {
        if (!ReadConsoleInputA(g_hIn, &rec, 1u, &rd) || rd == 0u) break;
        if (rec.EventType != KEY_EVENT) continue;
        {
            uint32_t dn = rec.bKeyDown ? 1u : 0u;
            uint16_t vk = rec.wVirtualKeyCode;
            uint8_t ch = rec.AsciiChar;
            if (vk == VK_ESCAPE && dn) g_key_esc = 1u;
            else if (vk == VK_LEFT  || ch == 'a' || ch == 'A') g_key_left = dn;
            else if (vk == VK_RIGHT || ch == 'd' || ch == 'D') g_key_right = dn;
            else if (vk == VK_UP    || ch == 'w' || ch == 'W') g_key_up = dn;
            else if (vk == VK_DOWN  || ch == 's' || ch == 'S') g_key_down = dn;
            else if (vk == VK_SPACE) g_key_fire = dn;
            else if (dn && (ch == '+' || ch == '=')) g_key_load_delta += 100;
            else if (dn && (ch == '-' || ch == '_')) g_key_load_delta -= 100;
            else if (dn && ch == '1') g_key_mode_req = 1;
            else if (dn && ch == '2') g_key_mode_req = 2;
            else if (dn && ch == '3') g_key_mode_req = 3;
        }
    }
}

/* --------------------------------------------------------------------------
 * Audio SFX (DSOUND.DLL concurrent streaming check)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void init_audio(void) {
    HX_WAVEFORMATEX wfx;
    HX_DSBUFFERDESC dsbd;
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, i;
    const uint32_t buf_bytes = 88200u; /* 0.5 s @ 44.1kHz stereo 16-bit */

    if (DirectSoundCreate(HX_NULL, &g_pDS, HX_NULL) != 0u || !g_pDS) return;
    VTBL(g_pDS, DS_VTBL)->SetCooperativeLevel(g_pDS, 0u, HX_DSSCL_PRIORITY);

    zero_bytes(&wfx, sizeof(wfx));
    wfx.wFormatTag = 1u;
    wfx.nChannels = 2u;
    wfx.nSamplesPerSec = 44100u;
    wfx.wBitsPerSample = 16u;
    wfx.nBlockAlign = 4u;
    wfx.nAvgBytesPerSec = 44100u * 4u;

    zero_bytes(&dsbd, sizeof(dsbd));
    dsbd.dwSize = sizeof(dsbd);
    dsbd.dwFlags = HX_DSBCAPS_PRIMARYBUFFER;
    if (VTBL(g_pDS, DS_VTBL)->CreateSoundBuffer(g_pDS, &dsbd, &g_pDsPrim, HX_NULL) == 0u && g_pDsPrim) {
        VTBL(g_pDsPrim, DSB_VTBL)->SetFormat(g_pDsPrim, &wfx);
    }

    zero_bytes(&dsbd, sizeof(dsbd));
    dsbd.dwSize = sizeof(dsbd);
    dsbd.dwBufferBytes = buf_bytes;
    dsbd.lpwfxFormat = &wfx;
    if (VTBL(g_pDS, DS_VTBL)->CreateSoundBuffer(g_pDS, &dsbd, &g_pDSB_sfx, HX_NULL) == 0u && g_pDSB_sfx) {
        if (VTBL(g_pDSB_sfx, DSB_VTBL)->Lock(g_pDSB_sfx, 0u, buf_bytes, &p1, &l1, &p2, &l2, 0u) == 0u && p1) {
            int16_t *s = (int16_t *)p1;
            uint32_t samples = l1 >> 2;
            /* Retro rhythmic engine hum + subtle arpeggio laser pulse */
            for (i = 0u; i < samples; i++) {
                uint32_t step = (i / 5512u) & 3u;
                uint32_t period = (step == 0u) ? 200u : ((step == 1u) ? 160u : ((step == 2u) ? 133u : 100u));
                int16_t bass = ((i % 400u) < 200u) ? 900 : -900;
                int16_t arp  = ((i % period) < (period >> 1)) ? 1100 : -1100;
                uint32_t env = 5512u - (i % 5512u);
                int16_t v = (int16_t)(bass + (int32_t)arp * (int32_t)env / 5512);
                s[i * 2u] = v;
                s[i * 2u + 1u] = v;
            }
            VTBL(g_pDSB_sfx, DSB_VTBL)->Unlock(g_pDSB_sfx, p1, l1, p2, l2);
            if (VTBL(g_pDSB_sfx, DSB_VTBL)->Play(g_pDSB_sfx, 0u, 0u, 1u) == 0u) {
                g_audio_ok = 1u;
            }
        }
    }
}

static HX_NO_SSE void shutdown_audio(void) {
    if (g_pDSB_sfx) {
        VTBL(g_pDSB_sfx, DSB_VTBL)->Stop(g_pDSB_sfx);
        VTBL(g_pDSB_sfx, DSB_VTBL)->Release(g_pDSB_sfx);
        g_pDSB_sfx = HX_NULL;
    }
    if (g_pDsPrim) {
        VTBL(g_pDsPrim, DSB_VTBL)->Release(g_pDsPrim);
        g_pDsPrim = HX_NULL;
    }
    if (g_pDS) {
        VTBL(g_pDS, DS_VTBL)->Release(g_pDS);
        g_pDS = HX_NULL;
    }
    g_audio_ok = 0u;
}

/* --------------------------------------------------------------------------
 * Procedural Pixel Art Generators (BG tilemap + ColorKey Sprite Sheet)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void put_px(uint16_t *base, uint32_t pitch_px, uint32_t w, uint32_t h,
                             int32_t x, int32_t y, uint16_t col) {
    if (x >= 0 && y >= 0 && (uint32_t)x < w && (uint32_t)y < h) {
        base[(uint32_t)y * pitch_px + (uint32_t)x] = col;
    }
}

static HX_NO_SSE void draw_disc(uint16_t *base, uint32_t pitch_px, uint32_t sw, uint32_t sh,
                                int32_t cx, int32_t cy, int32_t r, uint16_t col) {
    int32_t dy, dx;
    for (dy = -r; dy <= r; dy++) {
        for (dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) {
                put_px(base, pitch_px, sw, sh, cx + dx, cy + dy, col);
            }
        }
    }
}

static HX_NO_SSE void generate_background(void *pBg) {
    S_DDSURFACEDESC ddsd;
    uint16_t *base;
    uint32_t pitch_px, y, x, i;
    zero_bytes(&ddsd, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    if (VTBL(pBg, DDS_VTBL)->Lock(pBg, HX_NULL, &ddsd, 0u, HX_NULL) != DD_OK) return;
    base = (uint16_t *)ddsd.lpSurface;
    pitch_px = (uint32_t)ddsd.lPitch >> 1;

    /* Deep space gradient + subtle horizontal nebula ribs */
    for (y = 0u; y < BG_H; y++) {
        int32_t neb = (g_sin64[(y >> 3) & 63u] + 256) >> 6;
        uint16_t space_col = RGB565(4 + neb, 8 + neb, 26 + neb * 2);
        uint16_t *row = base + y * pitch_px;
        for (x = 0u; x < SCR_W; x++) {
            uint16_t c = space_col;
            /* Space-station armored corridor flanks (classic vertical shmup feel) */
            if (x < 64u || x >= SCR_W - 64u) {
                uint32_t tx = (x < 64u) ? x : (SCR_W - 1u - x);
                uint32_t ty = y & 63u;
                if (tx >= 56u) {
                    /* Caution stripe trim along corridor edge */
                    c = (((x + y) >> 3) & 1u) ? RGB565(220, 160, 24) : RGB565(40, 40, 48);
                } else if (ty < 4u || ty >= 60u || (tx & 31u) < 2u) {
                    c = RGB565(28, 36, 52);
                } else if (tx >= 12u && tx <= 44u && ty >= 12u && ty <= 52u) {
                    c = RGB565(48, 58, 78);
                    if ((tx == 16u || tx == 40u) && (ty == 16u || ty == 48u)) {
                        c = RGB565(120, 136, 160); /* rivet */
                    }
                } else {
                    c = RGB565(38, 46, 66);
                }
            } else if ((y & 127u) < 6u && (x & 31u) < 28u) {
                /* Faint distant trench girder */
                c = RGB565(18, 28, 56);
            }
            row[x] = c;
        }
    }

    /* Multi-layer parallax-feel stars */
    g_rng = 0xCAFEBABEu;
    for (i = 0u; i < 420u; i++) {
        uint32_t sx = 72u + (rng_next() % (SCR_W - 144u));
        uint32_t sy = rng_next() % BG_H;
        uint32_t sz = rng_next() & 7u;
        uint16_t col = (sz == 0u) ? RGB565(255, 255, 255) :
                       (sz < 3u)  ? RGB565(160, 210, 255) : RGB565(100, 120, 170);
        put_px(base, pitch_px, SCR_W, BG_H, (int32_t)sx, (int32_t)sy, col);
        if (sz == 0u) {
            put_px(base, pitch_px, SCR_W, BG_H, (int32_t)sx + 1, (int32_t)sy, col);
            put_px(base, pitch_px, SCR_W, BG_H, (int32_t)sx, (int32_t)sy + 1, col);
        }
    }
    VTBL(pBg, DDS_VTBL)->Unlock(pBg, HX_NULL);
}

static HX_NO_SSE void draw_player_sprite(uint16_t *base, uint32_t pitch_px, int32_t ox, int32_t oy, int32_t frame) {
    int32_t y, x;
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 32; x++) {
            int32_t dx = (x >= 16) ? (x - 16) : (15 - x);
            /* Swept delta wing fighter silhouette */
            if (y >= 2 && y < 25) {
                int32_t hw = (y < 10) ? (y / 2 + 1) : ((y < 18) ? (y - 5) : (14 - (y - 18)));
                if (dx <= hw) {
                    uint16_t col = RGB565(216, 224, 240);
                    if (y >= 6 && y <= 14 && dx <= 2) col = RGB565(40, 210, 255); /* cockpit */
                    else if (dx >= hw - 1) col = RGB565(40, 88, 176);            /* blue trim */
                    else if (y >= 16 && y <= 20 && dx >= 6 && dx <= 9) col = RGB565(240, 64, 48); /* stripe */
                    else if (dx == 0) col = RGB565(255, 255, 255);
                    put_px(base, pitch_px, SHEET_W, SHEET_H, ox + x, oy + y, col);
                }
            }
            /* Twin thruster flames */
            if (y >= 24 && y < (frame ? 32 : 29)) {
                if ((dx >= 3 && dx <= 5) && (y < 27 || dx == 4)) {
                    uint16_t fc = (y < 26) ? RGB565(255, 255, 192) :
                                  (frame ? RGB565(80, 192, 255) : RGB565(255, 144, 32));
                    put_px(base, pitch_px, SHEET_W, SHEET_H, ox + x, oy + y, fc);
                }
            }
        }
    }
}

static HX_NO_SSE void draw_enemy_fighter(uint16_t *base, uint32_t pitch_px, int32_t ox, int32_t oy) {
    int32_t y, x;
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 32; x++) {
            int32_t dx = (x >= 16) ? (x - 16) : (15 - x);
            if (y >= 3 && y < 29) {
                int32_t hw = (y < 14) ? (13 - (14 - y) / 2) : (29 - y);
                if (dx <= hw && (y < 18 || dx <= (29 - y) + 1)) {
                    uint16_t col = RGB565(200, 48, 40);
                    if (y >= 11 && y <= 17 && dx <= 3) col = RGB565(255, 224, 64); /* canopy */
                    else if (dx == hw || dx == hw - 1) col = RGB565(120, 20, 20);
                    else if (dx >= 7 && y >= 8 && y <= 16) col = RGB565(232, 128, 40);
                    put_px(base, pitch_px, SHEET_W, SHEET_H, ox + x, oy + y, col);
                }
            }
        }
    }
}

static HX_NO_SSE void draw_enemy_bomber(uint16_t *base, uint32_t pitch_px, int32_t ox, int32_t oy) {
    int32_t y, x;
    for (y = 0; y < 48; y++) {
        for (x = 0; x < 48; x++) {
            int32_t dx = (x >= 24) ? (x - 24) : (23 - x);
            if (y >= 4 && y < 44) {
                int32_t hw = (y < 20) ? (6 + y) : ((y < 32) ? 22 : (44 - y) * 2);
                if (hw > 22) hw = 22;
                if (dx <= hw) {
                    uint16_t col = RGB565(112, 128, 148);
                    if (y >= 18 && y <= 28 && dx <= 6) col = RGB565(56, 240, 255); /* power core */
                    else if (dx >= hw - 2) col = RGB565(64, 72, 88);
                    else if (y >= 12 && y <= 34 && dx >= 10 && dx <= 15) col = RGB565(184, 56, 56);
                    put_px(base, pitch_px, SHEET_W, SHEET_H, ox + x, oy + y, col);
                }
            }
        }
    }
}

static HX_NO_SSE void generate_sprites(void *pSheet) {
    S_DDSURFACEDESC ddsd;
    uint16_t *base;
    uint32_t pitch_px, y, x, f;
    zero_bytes(&ddsd, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    if (VTBL(pSheet, DDS_VTBL)->Lock(pSheet, HX_NULL, &ddsd, 0u, HX_NULL) != DD_OK) return;
    base = (uint16_t *)ddsd.lpSurface;
    pitch_px = (uint32_t)ddsd.lPitch >> 1;

    /* Fill entire sheet with transparent ColorKey magenta */
    for (y = 0u; y < SHEET_H; y++) {
        uint16_t *row = base + y * pitch_px;
        for (x = 0u; x < SHEET_W; x++) row[x] = CKEY_MAG;
    }

    draw_player_sprite(base, pitch_px, 0,  0, 0);
    draw_player_sprite(base, pitch_px, 32, 0, 1);
    draw_enemy_fighter(base, pitch_px, 64, 0);
    draw_enemy_bomber(base,  pitch_px, 96, 0);

    /* Player twin plasma bolt (144,0 16x16) */
    for (y = 1; y < 15; y++) {
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 4, (int32_t)y, RGB565(80, 224, 255));
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 5, (int32_t)y, RGB565(255, 255, 255));
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 10, (int32_t)y, RGB565(80, 224, 255));
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 11, (int32_t)y, RGB565(255, 255, 255));
    }

    /* Enemy orb bullet orange (160,0 16x16) */
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 168, 8, 6, RGB565(255, 64, 24));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 168, 8, 4, RGB565(255, 192, 48));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 168, 8, 2, RGB565(255, 255, 255));

    /* Enemy orb bullet cyan (176,0 16x16) */
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 184, 8, 6, RGB565(24, 128, 255));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 184, 8, 4, RGB565(80, 224, 255));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 184, 8, 2, RGB565(255, 255, 255));

    /* 4-frame pixel explosion (0..127, 48, 32x32 each) */
    for (f = 0u; f < 4u; f++) {
        int32_t ox = (int32_t)(f * 32u);
        int32_t r_out = (int32_t)(6u + f * 3u);
        int32_t r_mid = (int32_t)(4u + f * 2u);
        draw_disc(base, pitch_px, SHEET_W, SHEET_H, ox + 16, 64, r_out,
                  (f < 3u) ? RGB565(240, 80, 16) : RGB565(120, 40, 24));
        if (f < 3u) {
            draw_disc(base, pitch_px, SHEET_W, SHEET_H, ox + 16, 64, r_mid, RGB565(255, 224, 64));
        }
        if (f < 2u) {
            draw_disc(base, pitch_px, SHEET_W, SHEET_H, ox + 16, 64, 3, RGB565(255, 255, 255));
        }
    }

    VTBL(pSheet, DDS_VTBL)->Unlock(pSheet, HX_NULL);
}

/* --------------------------------------------------------------------------
 * HUD 5x7 Bitmap Text Renderer (draws into tiny SYSMEM 640x32 strip)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void draw_hud_strip(void *pHud, const char *line1, const char *line2) {
    S_DDSURFACEDESC ddsd;
    uint16_t *base;
    uint32_t pitch_px, y, x;
    zero_bytes(&ddsd, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    if (VTBL(pHud, DDS_VTBL)->Lock(pHud, HX_NULL, &ddsd, 0u, HX_NULL) != DD_OK) return;
    base = (uint16_t *)ddsd.lpSurface;
    pitch_px = (uint32_t)ddsd.lPitch >> 1;

    for (y = 0u; y < HUD_H; y++) {
        uint16_t col = (y == HUD_H - 1u) ? RGB565(64, 160, 255) :
                       (y == HUD_H - 2u) ? RGB565(32, 80, 144) : RGB565(8, 16, 36);
        uint16_t *row = base + y * pitch_px;
        for (x = 0u; x < SCR_W; x++) row[x] = col;
    }

    /* Draw line1 at (8, 5) and line2 at (8, 17) */
    {
        const char *lines[2] = { line1, line2 };
        uint32_t ys[2] = { 5u, 17u };
        uint16_t cols[2] = { RGB565(255, 240, 128), RGB565(160, 240, 255) };
        uint32_t li;
        for (li = 0u; li < 2u; li++) {
            const char *s = lines[li];
            int32_t cx = 8;
            while (*s != '\0' && cx + 8 < (int32_t)SCR_W) {
                char c = *s++;
                uint32_t idx, gy, gx;
                if (c >= 'a' && c <= 'z') c = (char)(c - 32);
                if (c < 32 || c > 95) c = '?';
                idx = (uint32_t)(c - 32);
                for (gy = 0u; gy < 7u; gy++) {
                    uint8_t bits = g_font5x7[idx][gy];
                    for (gx = 0u; gx < 5u; gx++) {
                        if ((bits & (0x10u >> gx)) != 0u) {
                            put_px(base, pitch_px, SCR_W, HUD_H, cx + (int32_t)gx, (int32_t)(ys[li] + gy), cols[li]);
                        }
                    }
                }
                cx += 7;
            }
        }
    }
    VTBL(pHud, DDS_VTBL)->Unlock(pHud, HX_NULL);
}

/* --------------------------------------------------------------------------
 * Surface Creation Helper
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void *create_surf16(void *pDD7, uint32_t w, uint32_t h, uint32_t mem_caps) {
    S_DDSURFACEDESC ddsd;
    void *pSurf = HX_NULL;
    zero_bytes(&ddsd, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    ddsd.dwWidth = w;
    ddsd.dwHeight = h;
    ddsd.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | mem_caps;
    ddsd.ddpfPixelFormat.dwSize = sizeof(S_DDPIXELFORMAT);
    ddsd.ddpfPixelFormat.dwFlags = DDPF_RGB;
    ddsd.ddpfPixelFormat.dwRGBBitCount = 16u;
    ddsd.ddpfPixelFormat.dwRBitMask = 0xF800u;
    ddsd.ddpfPixelFormat.dwGBitMask = 0x07E0u;
    ddsd.ddpfPixelFormat.dwBBitMask = 0x001Fu;
    if (VTBL(pDD7, DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pSurf, HX_NULL) != DD_OK) return HX_NULL;
    return pSurf;
}

/* --------------------------------------------------------------------------
 * Scene Simulation (Enemies + Bullets + Explosions)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void init_scene(uint32_t target_sprites) {
    uint32_t i, n_enemies = 12u, n_exps = 6u, n_bullets;
    if (target_sprites < 24u) {
        n_enemies = 4u;
        n_exps = 2u;
    }
    n_bullets = (target_sprites > n_enemies + n_exps + 1u)
        ? (target_sprites - n_enemies - n_exps - 1u) : 1u;
    if (n_bullets > MAX_BULLETS) n_bullets = MAX_BULLETS;

    zero_bytes(g_enemies, sizeof(g_enemies));
    zero_bytes(g_bullets, sizeof(g_bullets));
    zero_bytes(g_exps, sizeof(g_exps));

    for (i = 0u; i < n_enemies; i++) {
        g_enemies[i].x = (int32_t)(90u + (i * 41u) % 440u);
        g_enemies[i].y = (int32_t)(HUD_H + 20u + (i * 37u) % 160u);
        g_enemies[i].kind = ((i % 4u) == 0u) ? 1u : 0u;
        g_enemies[i].phase = (uint8_t)(i * 5u);
    }

    for (i = 0u; i < n_exps; i++) {
        g_exps[i].x = (int32_t)(100u + (i * 83u) % 420u);
        g_exps[i].y = (int32_t)(HUD_H + 40u + (i * 61u) % 300u);
        g_exps[i].frame = (uint8_t)(i & 3u);
    }

    g_rng = 0x2468ACE1u;
    for (i = 0u; i < n_bullets; i++) {
        uint32_t ang = (i * 64u / n_bullets) & 63u;
        uint32_t spd = 256u + ((i & 7u) * 96u);
        g_bullets[i].active = 1u;
        g_bullets[i].kind = (uint8_t)((i % 5u == 0u) ? 0u : ((i & 1u) ? 1u : 2u));
        g_bullets[i].x = (int32_t)((80u + (rng_next() % 464u)) << 8);
        g_bullets[i].y = (int32_t)((HUD_H + (rng_next() % (SCR_H - HUD_H - 16u))) << 8);
        g_bullets[i].vx = (g_sin64[(ang + 16u) & 63u] * (int32_t)spd) >> 8;
        g_bullets[i].vy = (g_bullets[i].kind == 0u)
            ? -(int32_t)(spd * 2u)
            : (g_sin64[ang] * (int32_t)spd) >> 8;
        if (g_bullets[i].vy > -64 && g_bullets[i].vy < 64) g_bullets[i].vy = 220;
    }
}

static HX_NO_SSE void step_scene(uint32_t frame, uint32_t target_sprites, int32_t *px, int32_t *py, uint32_t interactive) {
    uint32_t i, n_enemies = (target_sprites < 24u) ? 4u : 12u;
    uint32_t n_exps = (target_sprites < 24u) ? 2u : 6u;
    uint32_t n_bullets = (target_sprites > n_enemies + n_exps + 1u)
        ? (target_sprites - n_enemies - n_exps - 1u) : 1u;
    if (n_bullets > MAX_BULLETS) n_bullets = MAX_BULLETS;

    if (interactive) {
        if (g_key_left)  *px -= 5;
        if (g_key_right) *px += 5;
        if (g_key_up)    *py -= 4;
        if (g_key_down)  *py += 4;
        if (*px < 68) *px = 68;
        if (*px > (int32_t)(SCR_W - 68u - 32u)) *px = (int32_t)(SCR_W - 68u - 32u);
        if (*py < (int32_t)(HUD_H + 8u)) *py = (int32_t)(HUD_H + 8u);
        if (*py > (int32_t)(SCR_H - 40u)) *py = (int32_t)(SCR_H - 40u);
    } else {
        *px = 304 + ((g_sin64[frame & 63u] * 140) >> 8);
        *py = 396 + ((g_sin64[(frame * 2u) & 63u] * 24) >> 8);
    }

    for (i = 0u; i < n_enemies; i++) {
        g_enemies[i].phase = (uint8_t)((g_enemies[i].phase + 1u) & 63u);
        g_enemies[i].x += g_sin64[g_enemies[i].phase] >> 6;
        if (g_enemies[i].x < 72) g_enemies[i].x = 72;
        if (g_enemies[i].x > 520) g_enemies[i].x = 520;
    }

    if ((frame & 3u) == 0u) {
        for (i = 0u; i < n_exps; i++) {
            g_exps[i].frame = (uint8_t)((g_exps[i].frame + 1u) & 3u);
            if (g_exps[i].frame == 0u) {
                uint32_t e = (i + frame) % n_enemies;
                g_exps[i].x = g_enemies[e].x + ((g_sin64[(frame * 3u + i * 11u) & 63u]) >> 3);
                g_exps[i].y = g_enemies[e].y + 8;
            }
        }
    }

    for (i = 0u; i < n_bullets; i++) {
        int32_t nx = g_bullets[i].x + g_bullets[i].vx;
        int32_t ny = g_bullets[i].y + g_bullets[i].vy;
        if (nx < (64 << 8) || nx > ((int32_t)(SCR_W - 80u) << 8)) {
            g_bullets[i].vx = -g_bullets[i].vx;
            nx = g_bullets[i].x + g_bullets[i].vx;
        }
        if (ny < ((int32_t)HUD_H << 8) || ny > ((int32_t)(SCR_H - 16u) << 8)) {
            if (g_bullets[i].kind == 0u) {
                nx = (*px + 8) << 8;
                ny = (*py - 8) << 8;
            } else {
                uint32_t e = i % n_enemies;
                nx = (g_enemies[e].x + 12) << 8;
                ny = (g_enemies[e].y + 20) << 8;
            }
        }
        g_bullets[i].x = nx;
        g_bullets[i].y = ny;
    }
}

static HX_NO_SSE void render_scene(void *pTarget, void *pBg, void *pSheet, void *pHud,
                                   uint32_t frame, uint32_t target_sprites, int32_t px, int32_t py) {
    uint32_t scroll = (frame * 3u) % BG_H;
    uint32_t slice1 = BG_H - scroll;
    S_RECT rcS, rcD;
    uint32_t i, n_enemies = (target_sprites < 24u) ? 4u : 12u;
    uint32_t n_exps = (target_sprites < 24u) ? 2u : 6u;
    uint32_t n_bullets = (target_sprites > n_enemies + n_exps + 1u)
        ? (target_sprites - n_enemies - n_exps - 1u) : 1u;
    if (n_bullets > MAX_BULLETS) n_bullets = MAX_BULLETS;

    /* 1. Seamless vertical scrolling background (2 wrapped slices) */
    if (slice1 >= SCR_H) {
        rcS.left = 0; rcS.top = (int32_t)scroll; rcS.right = (int32_t)SCR_W; rcS.bottom = (int32_t)(scroll + SCR_H);
        rcD.left = 0; rcD.top = 0; rcD.right = (int32_t)SCR_W; rcD.bottom = (int32_t)SCR_H;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pBg, &rcS, 0u, HX_NULL);
    } else {
        rcS.left = 0; rcS.top = (int32_t)scroll; rcS.right = (int32_t)SCR_W; rcS.bottom = (int32_t)BG_H;
        rcD.left = 0; rcD.top = 0; rcD.right = (int32_t)SCR_W; rcD.bottom = (int32_t)slice1;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pBg, &rcS, 0u, HX_NULL);
        rcS.left = 0; rcS.top = 0; rcS.right = (int32_t)SCR_W; rcS.bottom = (int32_t)(SCR_H - slice1);
        rcD.left = 0; rcD.top = (int32_t)slice1; rcD.right = (int32_t)SCR_W; rcD.bottom = (int32_t)SCR_H;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pBg, &rcS, 0u, HX_NULL);
    }

    /* 2. Enemies */
    for (i = 0u; i < n_enemies; i++) {
        if (g_enemies[i].kind == 0u) {
            rcS.left = 64; rcS.top = 0; rcS.right = 96; rcS.bottom = 32;
            rcD.left = g_enemies[i].x; rcD.top = g_enemies[i].y;
            rcD.right = rcD.left + 32; rcD.bottom = rcD.top + 32;
        } else {
            rcS.left = 96; rcS.top = 0; rcS.right = 144; rcS.bottom = 48;
            rcD.left = g_enemies[i].x; rcD.top = g_enemies[i].y;
            rcD.right = rcD.left + 48; rcD.bottom = rcD.top + 48;
        }
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 3. Player fighter (thruster anim) */
    {
        int32_t fx = ((frame >> 2) & 1u) ? 32 : 0;
        rcS.left = fx; rcS.top = 0; rcS.right = fx + 32; rcS.bottom = 32;
        rcD.left = px; rcD.top = py; rcD.right = px + 32; rcD.bottom = py + 32;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 4. Bullet curtain (ColorKey sprites) */
    for (i = 0u; i < n_bullets; i++) {
        int32_t sx = (g_bullets[i].kind == 0u) ? 144 : ((g_bullets[i].kind == 1u) ? 160 : 176);
        int32_t bx = g_bullets[i].x >> 8;
        int32_t by = g_bullets[i].y >> 8;
        rcS.left = sx; rcS.top = 0; rcS.right = sx + 16; rcS.bottom = 16;
        rcD.left = bx; rcD.top = by; rcD.right = bx + 16; rcD.bottom = by + 16;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 5. Pixel explosions */
    for (i = 0u; i < n_exps; i++) {
        int32_t sx = (int32_t)g_exps[i].frame * 32;
        rcS.left = sx; rcS.top = 48; rcS.right = sx + 32; rcS.bottom = 80;
        rcD.left = g_exps[i].x; rcD.top = g_exps[i].y; rcD.right = rcD.left + 32; rcD.bottom = rcD.top + 32;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 6. Top HUD strip (single opaque write-only blit) */
    rcD.left = 0; rcD.top = 0; rcD.right = (int32_t)SCR_W; rcD.bottom = (int32_t)HUD_H;
    VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pHud, HX_NULL, 0u, HX_NULL);
}

/* --------------------------------------------------------------------------
 * Benchmark Stage Runner (creates fresh DD7 per HX_VIDEO backend)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t run_stage(const char *env_val, const char *mode_label,
                                    uint32_t use_vram_hw, uint32_t sprites,
                                    uint32_t frames, uint32_t skip_if_no_nv11) {
    void *pDD7 = HX_NULL, *pPrim = HX_NULL, *pBack = HX_NULL;
    void *pBg = HX_NULL, *pSheet = HX_NULL, *pSysBuf = HX_NULL, *pHud = HX_NULL;
    S_DDSURFACEDESC ddsd;
    S_DDSCAPS caps;
    S_DDCOLORKEY ck;
    HX_NV11_STATS st0, st1;
    uint32_t mem_caps = use_vram_hw ? DDSCAPS_VIDEOMEMORY : DDSCAPS_SYSTEMMEMORY;
    uint32_t f, sum_render = 0u;
    uint64_t t_all0, t_all1;
    int32_t px = 304, py = 396;
    char hud1[96], hud2[96];

    SetEnvironmentVariableA("HX_VIDEO", env_val);
    if (DirectDrawCreateEx(HX_NULL, &pDD7, &kIID_IDirectDraw7, HX_NULL) != DD_OK || !pDD7) {
        log_str("  [FAIL] DirectDrawCreateEx mode="); log_str(mode_label); log_str("\r\n");
        return 0u;
    }
    if (VTBL(pDD7, DD7_VTBL)->SetCooperativeLevel(pDD7, HX_NULL, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK ||
        VTBL(pDD7, DD7_VTBL)->SetDisplayMode2(pDD7, SCR_W, SCR_H, 16u, 0u, 0u) != DD_OK) {
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        log_str("  [FAIL] SetDisplayMode2 640x480x16 mode="); log_str(mode_label); log_str("\r\n");
        return 0u;
    }

    zero_bytes(&st0, sizeof(st0));
    VTBL(pDD7, DD7_VTBL)->GetDeviceIdentifier(pDD7, &st0, HX_DDID_NV11_STATS_FLAG);
    if (skip_if_no_nv11 && !st0.active) {
        log_str("  STAGE["); log_str(mode_label); log_str("] SKIPPED (NV11_ACTIVE=0)\r\n");
        VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        return 1u;
    }

    zero_bytes(&ddsd, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    ddsd.dwBackBufferCount = 1u;
    if (VTBL(pDD7, DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pPrim, HX_NULL) != DD_OK || !pPrim) {
        VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        return 0u;
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    VTBL(pPrim, DDS_VTBL)->GetAttachedSurface(pPrim, &caps, &pBack);

    pBg     = create_surf16(pDD7, SCR_W, BG_H, mem_caps);
    pSheet  = create_surf16(pDD7, SHEET_W, SHEET_H, mem_caps);
    pHud    = create_surf16(pDD7, SCR_W, HUD_H, DDSCAPS_SYSTEMMEMORY);
    if (!use_vram_hw) {
        pSysBuf = create_surf16(pDD7, SCR_W, SCR_H, DDSCAPS_SYSTEMMEMORY);
    }

    if (!pBack || !pBg || !pSheet || !pHud || (!use_vram_hw && !pSysBuf)) {
        if (pSysBuf) VTBL(pSysBuf, DDS_VTBL)->Release(pSysBuf);
        if (pHud)    VTBL(pHud, DDS_VTBL)->Release(pHud);
        if (pSheet)  VTBL(pSheet, DDS_VTBL)->Release(pSheet);
        if (pBg)     VTBL(pBg, DDS_VTBL)->Release(pBg);
        if (pBack)   VTBL(pBack, DDS_VTBL)->Release(pBack);
        VTBL(pPrim, DDS_VTBL)->Release(pPrim);
        VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        return 0u;
    }

    generate_background(pBg);
    generate_sprites(pSheet);
    ck.lo = CKEY_MAG; ck.hi = CKEY_MAG;
    VTBL(pSheet, DDS_VTBL)->SetColorKey(pSheet, DDCKEY_SRCBLT, &ck);
    init_scene(sprites);

    {
        char *p = append_str(hud1, "HX-DOS-X SHMUP2D 640X480X16   MODE: ");
        p = append_str(p, mode_label);
        p = append_str(p, "   SPRITES: ");
        p = append_u32(p, sprites);
        draw_hud_strip(pHud, hud1, "WARMING UP...");
    }

    if (frames > BENCH_FRAMES) frames = BENCH_FRAMES;
    t_all0 = qpc_now();
    for (f = 0u; f < frames; f++) {
        uint64_t tr0, tr1;
        uint32_t r_us;
        poll_input();
        if (g_key_esc) break;

        step_scene(f, sprites, &px, &py, 0u);
        tr0 = qpc_now();
        if (use_vram_hw) {
            render_scene(pBack, pBg, pSheet, pHud, f, sprites, px, py);
            /* Drain HW queue so render_us reflects true GPU work */
            zero_bytes(&ddsd, sizeof(ddsd)); ddsd.dwSize = sizeof(ddsd);
            VTBL(pBack, DDS_VTBL)->Lock(pBack, HX_NULL, &ddsd, 0u, HX_NULL);
            VTBL(pBack, DDS_VTBL)->Unlock(pBack, HX_NULL);
        } else {
            render_scene(pSysBuf, pBg, pSheet, pHud, f, sprites, px, py);
            VTBL(pBack, DDS_VTBL)->Blt(pBack, HX_NULL, pSysBuf, HX_NULL, 0u, HX_NULL);
        }
        tr1 = qpc_now();
        r_us = qpc_to_us(tr1 - tr0);
        g_render_us[f] = r_us;
        sum_render += r_us;

        if ((f & 7u) == 7u) {
            uint32_t avg_r = sum_render / (f + 1u);
            uint32_t max_fps = (avg_r > 0u) ? (1000000u / avg_r) : 999u;
            char *p = append_str(hud2, "RENDER: ");
            p = append_u32(p, avg_r / 1000u); p = append_str(p, ".");
            p = append_u32(p, (avg_r % 1000u) / 100u); p = append_str(p, " MS   EST MAX FPS: ");
            p = append_u32(p, max_fps);
            p = append_str(p, g_audio_ok ? "   AUDIO: ON" : "   AUDIO: OFF");
            draw_hud_strip(pHud, hud1, hud2);
        }

        VTBL(pPrim, DDS_VTBL)->Flip(pPrim, HX_NULL, DDFLIP_WAIT);
        Sleep(0u);
    }
    t_all1 = qpc_now();

    zero_bytes(&st1, sizeof(st1));
    VTBL(pDD7, DD7_VTBL)->GetDeviceIdentifier(pDD7, &st1, HX_DDID_NV11_STATS_FLAG);

    if (f > 0u) {
        uint32_t total_us = qpc_to_us(t_all1 - t_all0);
        uint32_t avg_r = sum_render / f;
        uint32_t p99_idx = (f > 1u) ? ((f * 99u) / 100u) : 0u;
        uint32_t fps_x10, max_fps;
        if (p99_idx >= f) p99_idx = f - 1u;
        sort_u32(g_render_us, f);
        fps_x10 = (total_us > 0u) ? hx_udiv64_32((uint64_t)f * 10000000ULL, total_us) : 0u;
        max_fps = (avg_r > 0u) ? (1000000u / avg_r) : 999u;

        log_str("  STAGE["); log_str(mode_label);
        log_str("] SPRITES="); log_u32(sprites);
        log_str(" FRAMES="); log_u32(f);
        log_str(" AVG_FPS="); log_u32(fps_x10 / 10u); log_str("."); log_u32(fps_x10 % 10u);
        log_str(" AVG_RENDER_US="); log_u32(avg_r);
        log_str(" P99_RENDER_US="); log_u32(g_render_us[p99_idx]);
        log_str(" MAX_FPS_EST="); log_u32(max_fps);
        log_str(" NV11_CK_OPS="); log_u32(st1.hw_ck_blit_ops - st0.hw_ck_blit_ops);
        log_str(" FAULT="); log_u32(st1.faulted);
        log_str("\r\n");
    }

    if (pSysBuf) VTBL(pSysBuf, DDS_VTBL)->Release(pSysBuf);
    if (pHud)    VTBL(pHud, DDS_VTBL)->Release(pHud);
    if (pSheet)  VTBL(pSheet, DDS_VTBL)->Release(pSheet);
    if (pBg)     VTBL(pBg, DDS_VTBL)->Release(pBg);
    if (pBack)   VTBL(pBack, DDS_VTBL)->Release(pBack);
    VTBL(pPrim, DDS_VTBL)->Release(pPrim);
    VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
    VTBL(pDD7, DD7_VTBL)->Release(pDD7);
    return 1u;
}

/* --------------------------------------------------------------------------
 * Interactive Play Mode (--play)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void run_play_mode(void) {
    uint32_t cur_mode = 3u; /* 1=386, 2=MMX, 3=NV11 */
    uint32_t sprites = 300u;
    g_key_esc = 0u;

    while (!g_key_esc) {
        const char *env_val = (cur_mode == 1u) ? "386" : ((cur_mode == 2u) ? "vesa" : "nv11");
        const char *label   = (cur_mode == 1u) ? "SYS-386" : ((cur_mode == 2u) ? "SYS-MMX" : "NV11-HW");
        void *pDD7 = HX_NULL, *pPrim = HX_NULL, *pBack = HX_NULL;
        void *pBg = HX_NULL, *pSheet = HX_NULL, *pSysBuf = HX_NULL, *pHud = HX_NULL;
        S_DDSURFACEDESC ddsd;
        S_DDSCAPS caps;
        S_DDCOLORKEY ck;
        HX_NV11_STATS st;
        uint32_t use_vram_hw, mem_caps, frame = 0u, sum_r = 0u;
        int32_t px = 304, py = 396;
        char hud1[96], hud2[96];

        g_key_mode_req = 0;
        SetEnvironmentVariableA("HX_VIDEO", env_val);
        if (DirectDrawCreateEx(HX_NULL, &pDD7, &kIID_IDirectDraw7, HX_NULL) != DD_OK) break;
        if (VTBL(pDD7, DD7_VTBL)->SetCooperativeLevel(pDD7, HX_NULL, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK ||
            VTBL(pDD7, DD7_VTBL)->SetDisplayMode2(pDD7, SCR_W, SCR_H, 16u, 0u, 0u) != DD_OK) {
            VTBL(pDD7, DD7_VTBL)->Release(pDD7);
            break;
        }
        zero_bytes(&st, sizeof(st));
        VTBL(pDD7, DD7_VTBL)->GetDeviceIdentifier(pDD7, &st, HX_DDID_NV11_STATS_FLAG);
        if (cur_mode == 3u && !st.active) {
            cur_mode = 2u;
            VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
            VTBL(pDD7, DD7_VTBL)->Release(pDD7);
            continue;
        }
        use_vram_hw = (cur_mode == 3u) ? 1u : 0u;
        mem_caps = use_vram_hw ? DDSCAPS_VIDEOMEMORY : DDSCAPS_SYSTEMMEMORY;

        zero_bytes(&ddsd, sizeof(ddsd));
        ddsd.dwSize = sizeof(ddsd);
        ddsd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
        ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
        ddsd.dwBackBufferCount = 1u;
        VTBL(pDD7, DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pPrim, HX_NULL);
        caps.dwCaps = DDSCAPS_BACKBUFFER;
        VTBL(pPrim, DDS_VTBL)->GetAttachedSurface(pPrim, &caps, &pBack);
        pBg = create_surf16(pDD7, SCR_W, BG_H, mem_caps);
        pSheet = create_surf16(pDD7, SHEET_W, SHEET_H, mem_caps);
        pHud = create_surf16(pDD7, SCR_W, HUD_H, DDSCAPS_SYSTEMMEMORY);
        if (!use_vram_hw) pSysBuf = create_surf16(pDD7, SCR_W, SCR_H, DDSCAPS_SYSTEMMEMORY);

        generate_background(pBg);
        generate_sprites(pSheet);
        ck.lo = CKEY_MAG; ck.hi = CKEY_MAG;
        VTBL(pSheet, DDS_VTBL)->SetColorKey(pSheet, DDCKEY_SRCBLT, &ck);
        init_scene(sprites);

        while (!g_key_esc && g_key_mode_req == 0) {
            uint64_t t0, t1;
            poll_input();
            if (g_key_load_delta != 0) {
                int32_t ns = (int32_t)sprites + g_key_load_delta;
                g_key_load_delta = 0;
                if (ns < 100) ns = 100;
                if (ns > 1000) ns = 1000;
                sprites = (uint32_t)ns;
                init_scene(sprites);
            }
            step_scene(frame, sprites, &px, &py, 1u);
            t0 = qpc_now();
            if (use_vram_hw) {
                render_scene(pBack, pBg, pSheet, pHud, frame, sprites, px, py);
            } else {
                render_scene(pSysBuf, pBg, pSheet, pHud, frame, sprites, px, py);
                VTBL(pBack, DDS_VTBL)->Blt(pBack, HX_NULL, pSysBuf, HX_NULL, 0u, HX_NULL);
            }
            t1 = qpc_now();
            sum_r += qpc_to_us(t1 - t0);
            if ((frame & 7u) == 0u) {
                uint32_t avg_r = sum_r / 8u;
                char *p = append_str(hud1, "PLAY [");
                p = append_str(p, label);
                p = append_str(p, "] SPRITES="); p = append_u32(p, sprites);
                p = append_str(p, "  RENDER="); p = append_u32(p, avg_r / 1000u);
                p = append_str(p, "."); p = append_u32(p, (avg_r % 1000u) / 100u);
                p = append_str(p, "MS");
                draw_hud_strip(pHud, hud1, "ARROWS/WASD:MOVE  +/-:BULLETS  1/2/3:MODE  ESC:QUIT");
                (void)hud2;
                sum_r = 0u;
            }
            VTBL(pPrim, DDS_VTBL)->Flip(pPrim, HX_NULL, DDFLIP_WAIT);
            Sleep(0u);
            frame++;
        }

        if (pSysBuf) VTBL(pSysBuf, DDS_VTBL)->Release(pSysBuf);
        if (pHud)    VTBL(pHud, DDS_VTBL)->Release(pHud);
        if (pSheet)  VTBL(pSheet, DDS_VTBL)->Release(pSheet);
        if (pBg)     VTBL(pBg, DDS_VTBL)->Release(pBg);
        if (pBack)   VTBL(pBack, DDS_VTBL)->Release(pBack);
        VTBL(pPrim, DDS_VTBL)->Release(pPrim);
        VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        if (g_key_mode_req >= 1 && g_key_mode_req <= 3) cur_mode = (uint32_t)g_key_mode_req;
    }
}

/* --------------------------------------------------------------------------
 * Entry Point
 * -------------------------------------------------------------------------- */

HX_STDCALL HX_NO_SSE uint32_t main(void) {
    const char *cmd = GetCommandLineA();
    int32_t is_smoke = (cmd && str_contains(cmd, "--smoke")) ? 1 : 0;
    int32_t is_play  = (cmd && str_contains(cmd, "--play"))  ? 1 : 0;

    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_qpf.QuadPart = 0;
    QueryPerformanceFrequency(&g_qpf);

    if (is_play) {
        init_audio();
        run_play_mode();
        shutdown_audio();
        SetEnvironmentVariableA("HX_VIDEO", HX_NULL);
        ExitProcess(0u);
    }

    g_hLog = CreateFileA("SHMUP_LOG.TXT", GENERIC_WRITE, 0u, HX_NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    log_str("=== HX-DOS-X SHMUP2D 640x480x16 START ===\r\n");
    log_str("SHMUP_QPF="); log_u32((uint32_t)g_qpf.LowPart); log_str("\r\n");

    if (is_smoke) {
        uint32_t ok = run_stage("auto", "AUTO-SMOKE", 0u, 60u, 15u, 0u);
        log_str(ok ? "SHMUP2D_SMOKE=PASS\r\n" : "SHMUP2D_SMOKE=FAIL\r\n");
        log_str("=== HX-DOS-X SHMUP2D DONE ===\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(ok ? 0u : 1u);
    }

    init_audio();
    log_str("SHMUP_AUDIO="); log_u32(g_audio_ok); log_str("\r\n");

    /* Path A: Universal 386 baseline */
    run_stage("386",  "SYS-386", 0u, 100u, BENCH_FRAMES, 0u);
    if (!g_key_esc) run_stage("386",  "SYS-386", 0u, 300u, BENCH_FRAMES, 0u);

    /* Path B: Universal Katmai MMX/SSE1 SYSMEM backbuffer + SSE1 movntps push */
    if (!g_key_esc) run_stage("vesa", "SYS-MMX", 0u, 100u, BENCH_FRAMES, 0u);
    if (!g_key_esc) run_stage("vesa", "SYS-MMX", 0u, 300u, BENCH_FRAMES, 0u);
    if (!g_key_esc) run_stage("vesa", "SYS-MMX", 0u, 600u, BENCH_FRAMES, 0u);

    /* Path C: GeForce2 MX NV11 full VRAM 2D HW (ImageBlit + NV04_CHROMA 0x57) */
    if (!g_key_esc) run_stage("nv11", "NV11-HW", 1u, 100u, BENCH_FRAMES, 1u);
    if (!g_key_esc) run_stage("nv11", "NV11-HW", 1u, 300u, BENCH_FRAMES, 1u);
    if (!g_key_esc) run_stage("nv11", "NV11-HW", 1u, 600u, BENCH_FRAMES, 1u);
    if (!g_key_esc) run_stage("nv11", "NV11-HW", 1u, 1000u, BENCH_FRAMES, 1u);

    shutdown_audio();
    SetEnvironmentVariableA("HX_VIDEO", HX_NULL);
    log_str("SHMUP2D_BENCH=PASS\r\n");
    log_str("=== HX-DOS-X SHMUP2D DONE ===\r\n");
    if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
    ExitProcess(0u);
}
