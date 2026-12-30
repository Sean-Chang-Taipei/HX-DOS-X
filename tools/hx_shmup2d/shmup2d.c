/*
 * HX-DOS-X Phase 3C: Fixed-Mode 2D A/V Integration & Stability Gate
 * Target: 640x480x16bpp (RGB565), single fixed display mode per run
 *         (zero mid-run INT 10h mode switches).
 *
 * Inspired by classic DOS shmups (Raptor / Tyrian 2000 / Stargunner):
 *   - 2-layer parallax scrolling background + pixel-art sprites (ColorKey 0xF81F)
 *   - 3 enemy wave AI types (Scout, Heavy Bomber, Interceptor) + AABB collision
 *   - Smart Bomb multi-explosion bursts + continuous input polling
 *   - Multi-channel 44.1 kHz 16-bit stereo audio:
 *       --bgm pcm  (default): 8s synth BGM + 10-voice DuplicateSoundBuffer SFX pool
 *       --bgm midi          : GUS HW wavetable MIDI BGM + 10-voice DSOUND SFX pool
 *       --bgm off           : SFX pool only
 *
 * CLI usage:
 *   SHMUP2D.EXE [--mode 386|sse|nv11] [--bgm pcm|midi|off] [--midi path]
 *               [--sprites N] [--sec S] [--play] [--smoke] [--log file.txt]
 *
 * Strictly freestanding Win32 C11, zero CRT/libgcc, zero SSE2.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"
#include "hxdosx/ddraw_blt.h"
#include "hxdosx/nv11_2d.h"
#include "hxdosx/dsound_mix.h"

/* --------------------------------------------------------------------------
 * Win32 / WINMM / DirectDraw Constants & Structs
 * -------------------------------------------------------------------------- */

#define STD_INPUT_HANDLE      ((uint32_t)-10)
#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define INVALID_HANDLE_VALUE  ((void *)(uintptr_t)-1)
#define GENERIC_READ          0x80000000u
#define GENERIC_WRITE         0x40000000u
#define FILE_SHARE_READ       0x00000001u
#define CREATE_ALWAYS         2u
#define OPEN_EXISTING         3u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u
#define MEM_COMMIT            0x00001000u
#define MEM_RELEASE           0x00008000u
#define PAGE_READWRITE        0x00000004u

#define KEY_EVENT             0x0001u
#define VK_ESCAPE             0x1Bu
#define VK_SPACE              0x20u
#define VK_LEFT               0x25u
#define VK_UP                 0x26u
#define VK_RIGHT              0x27u
#define VK_DOWN               0x28u
#define MHDR_DONE             0x00000001u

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

typedef struct {
    char    *lpData;
    uint32_t dwBufferLength;
    uint32_t dwBytesRecorded;
    uint32_t dwUser;
    uint32_t dwFlags;
    void    *lpNext;
    uint32_t reserved;
} HX_MIDIHDR;

extern const char *HX_STDCALL GetCommandLineA(void);
extern void *   HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *hIn, uint32_t *lpCount);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *hIn, HX_INPUT_RECORD *lpBuf, uint32_t nLen, uint32_t *lpRead);
extern void *   HX_STDCALL CreateFileA(const char *name, uint32_t access, uint32_t share,
                                       void *sa, uint32_t disp, uint32_t flags, void *tmpl);
extern HX_BOOL  HX_STDCALL ReadFile(void *hFile, void *lpBuffer, uint32_t nBytes,
                                    uint32_t *lpRead, void *lpOverlapped);
extern HX_BOOL  HX_STDCALL WriteFile(void *hFile, const void *lpBuffer, uint32_t nBytes,
                                     uint32_t *lpWritten, void *lpOverlapped);
extern uint32_t HX_STDCALL GetFileSize(void *hFile, uint32_t *lpHigh);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObj);
extern void *   HX_STDCALL VirtualAlloc(void *addr, uint32_t sz, uint32_t type, uint32_t prot);
extern HX_BOOL  HX_STDCALL VirtualFree(void *addr, uint32_t sz, uint32_t type);
extern HX_BOOL  HX_STDCALL SetEnvironmentVariableA(const char *name, const char *val);
extern HX_BOOL  HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *lpFreq);
extern HX_BOOL  HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *lpCount);
extern void     HX_STDCALL Sleep(uint32_t dwMilliseconds);
extern void     HX_STDCALL ExitProcess(uint32_t uExitCode) __attribute__((noreturn));

extern uint32_t HX_STDCALL midiOutGetNumDevs(void);
extern uint32_t HX_STDCALL midiOutOpen(void **phmo, uint32_t id, uint32_t cb, uint32_t inst, uint32_t fl);
extern uint32_t HX_STDCALL midiOutShortMsg(void *hmo, uint32_t msg);
extern uint32_t HX_STDCALL midiOutPrepareHeader(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutLongMsg(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutUnprepareHeader(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutReset(void *hmo);
extern uint32_t HX_STDCALL midiOutClose(void *hmo);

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

/* --------------------------------------------------------------------------
 * Game & Audio Configuration
 * -------------------------------------------------------------------------- */

#define SCR_W           640u
#define SCR_H           480u
#define HUD_H           32u
#define BG_H            960u
#define SHEET_W         256u
#define SHEET_H         128u
#define CKEY_MAG        0xF81Fu

#define MAX_ENEMIES     24u
#define MAX_PBOLTS      32u
#define MAX_EBULLETS    1024u
#define MAX_EXPS        32u
#define MAX_SPARKS      48u
#define NUM_FG_STARS    32u
#define MAX_TIMING_N    4096u

#define AUDIO_RATE      44100u
#define BGM_FRAMES      352800u                  /* 8.0 s @ 44.1 kHz */
#define BGM_BYTES       (BGM_FRAMES * 4u)        /* 1,411,200 B stereo 16-bit */
#define BGM_VOL_MB             (-1100)           /* -11 dB headroom so SFX cut cleanly above BGM */
#define MIDI_BGM_CC7_DEFAULT   68u               /* match ~-11 dB MIDI BGM headroom below PCM SFX */
#define MIDI_BGM_CC7_SCALE_NUM 60u
#define SFX_SHOT_VOICES 4u
#define SFX_HIT_VOICES  2u
#define SFX_EXP_VOICES  4u
#define SFX_SHOT_FRAMES 3748u                    /* ~85 ms */
#define SFX_HIT_FRAMES  2425u                    /* ~55 ms */
#define SFX_EXP_FRAMES  16758u                   /* ~380 ms */

#define MODE_386        1u
#define MODE_SSE        2u
#define MODE_NV11       3u

#define BGM_OFF         0u
#define BGM_PCM         1u
#define BGM_MIDI        2u

#define MAX_MIDI_TRACKS 32u

#define RGB565(r, g, b) ((uint16_t)((((uint32_t)(r) & 0xF8u) << 8) | \
                                    (((uint32_t)(g) & 0xFCu) << 3) | \
                                    (((uint32_t)(b) & 0xF8u) >> 3)))

static const hx_guid_t kIID_IDirectDraw7 = {
    0x15E65EC0u, 0x3B9Cu, 0x11D2u, { 0xB9u, 0x2Fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xEAu, 0x5Bu }
};

/* 256-entry Q14 sine table (range -16384..16384) for smooth audio & motion */
static const int16_t g_sin256[256] = {
        0,    402,    804,   1205,   1606,   2006,   2404,   2801,
     3196,   3590,   3981,   4370,   4756,   5139,   5520,   5897,
     6270,   6639,   7005,   7366,   7723,   8076,   8423,   8765,
     9102,   9434,   9760,  10080,  10394,  10702,  11003,  11297,
    11585,  11866,  12140,  12406,  12665,  12916,  13160,  13395,
    13623,  13842,  14053,  14256,  14449,  14635,  14811,  14978,
    15137,  15286,  15426,  15557,  15679,  15791,  15893,  15986,
    16069,  16143,  16207,  16261,  16305,  16340,  16364,  16379,
    16384,  16379,  16364,  16340,  16305,  16261,  16207,  16143,
    16069,  15986,  15893,  15791,  15679,  15557,  15426,  15286,
    15137,  14978,  14811,  14635,  14449,  14256,  14053,  13842,
    13623,  13395,  13160,  12916,  12665,  12406,  12140,  11866,
    11585,  11297,  11003,  10702,  10394,  10080,   9760,   9434,
     9102,   8765,   8423,   8076,   7723,   7366,   7005,   6639,
     6270,   5897,   5520,   5139,   4756,   4370,   3981,   3590,
     3196,   2801,   2404,   2006,   1606,   1205,    804,    402,
        0,   -402,   -804,  -1205,  -1606,  -2006,  -2404,  -2801,
    -3196,  -3590,  -3981,  -4370,  -4756,  -5139,  -5520,  -5897,
    -6270,  -6639,  -7005,  -7366,  -7723,  -8076,  -8423,  -8765,
    -9102,  -9434,  -9760, -10080, -10394, -10702, -11003, -11297,
   -11585, -11866, -12140, -12406, -12665, -12916, -13160, -13395,
   -13623, -13842, -14053, -14256, -14449, -14635, -14811, -14978,
   -15137, -15286, -15426, -15557, -15679, -15791, -15893, -15986,
   -16069, -16143, -16207, -16261, -16305, -16340, -16364, -16379,
   -16384, -16379, -16364, -16340, -16305, -16261, -16207, -16143,
   -16069, -15986, -15893, -15791, -15679, -15557, -15426, -15286,
   -15137, -14978, -14811, -14635, -14449, -14256, -14053, -13842,
   -13623, -13395, -13160, -12916, -12665, -12406, -12140, -11866,
   -11585, -11297, -11003, -10702, -10394, -10080,  -9760,  -9434,
    -9102,  -8765,  -8423,  -8076,  -7723,  -7366,  -7005,  -6639,
    -6270,  -5897,  -5520,  -5139,  -4756,  -4370,  -3981,  -3590,
    -3196,  -2801,  -2404,  -2006,  -1606,  -1205,   -804,   -402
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
    uint8_t kind;   /* 1=orb orange, 2=orb cyan */
    uint8_t is_curtain;
} EBULLET;

typedef struct {
    int32_t x, y;   /* Q8 fixed-point */
    int32_t vy;
    uint8_t active;
} PBOLT;

typedef struct {
    int32_t x, y;       /* Q8 fixed-point */
    int32_t vx, vy;
    int32_t hp;
    uint8_t active;
    uint8_t kind;       /* 0=scout 32x32, 1=bomber 48x48, 2=interceptor 32x32 */
    uint8_t phase;
    uint8_t fire_cd;
    uint8_t hit_flash;
} ENEMY;

typedef struct {
    int32_t x, y;
    uint8_t active;
    uint8_t frame;
    uint8_t timer;
} EXP_FX;

typedef struct {
    int32_t x, y;   /* Q8 */
    int32_t vx, vy;
    uint8_t life;
} SPARK;

typedef struct {
    int32_t x, y;
    uint8_t spd;
} FG_STAR;

typedef struct {
    const uint8_t *start;
    const uint8_t *cur;
    const uint8_t *end;
    uint64_t       next_tick;
    uint8_t        run_status;
    uint8_t        done;
} SMF_TRACK;

/* --------------------------------------------------------------------------
 * Global State
 * -------------------------------------------------------------------------- */

static void *g_hIn  = HX_NULL;
static void *g_hOut = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;
static HX_LARGE_INTEGER g_qpf;
static uint32_t g_rng = 0x13572468u;

static ENEMY    g_enemies[MAX_ENEMIES];
static PBOLT    g_pbolts[MAX_PBOLTS];
static EBULLET  g_ebullets[MAX_EBULLETS];
static EXP_FX   g_exps[MAX_EXPS];
static SPARK    g_sparks[MAX_SPARKS];
static FG_STAR  g_fg_stars[NUM_FG_STARS];
static uint32_t g_render_us[MAX_TIMING_N];
static uint32_t g_ai_us[MAX_TIMING_N];

/* Input flags */
static uint32_t g_key_left = 0u, g_key_right = 0u, g_key_up = 0u, g_key_down = 0u;
static uint32_t g_key_fire = 0u, g_key_esc = 0u;
static uint32_t g_key_bomb_req = 0u, g_key_mute_req = 0u;
static int32_t  g_key_load_delta = 0;

/* Gameplay state */
static int32_t  g_px = 304, g_py = 396;
static uint32_t g_score = 0u;
static uint32_t g_kills = 0u;
static uint32_t g_shield_timer = 0u;
static uint32_t g_fire_cd = 0u;
static uint32_t g_bomb_pending = 0u;
static uint32_t g_bomb_delay = 0u;
static uint32_t g_target_sprites = 300u;

/* Audio state */
static void    *g_pDS = HX_NULL;
static void    *g_pDsPrim = HX_NULL;
static void    *g_pBgmBuf = HX_NULL;
static void    *g_pSfxShot[SFX_SHOT_VOICES];
static void    *g_pSfxHit[SFX_HIT_VOICES];
static void    *g_pSfxExp[SFX_EXP_VOICES];
static uint32_t g_idx_shot = 0u, g_idx_hit = 0u, g_idx_exp = 0u;
static uint32_t g_sfx_shots = 0u, g_sfx_hits = 0u, g_sfx_exps = 0u;
static uint32_t g_peak_voices = 0u;
static uint32_t g_audio_ok = 0u;
static uint32_t g_bgm_mode = BGM_PCM;
static uint32_t g_bgm_muted = 0u;
static uint32_t g_bgm_prev_pos = 0u;
static uint64_t g_bgm_total_bytes = 0u;

/* MIDI state */
static void     *g_hmo = HX_NULL;
static uint8_t  *g_midi_buf = HX_NULL;
static uint8_t   g_sysex[1024];
static SMF_TRACK g_midi_tracks[MAX_MIDI_TRACKS];
static uint32_t  g_midi_ntrks = 0u;
static uint32_t  g_midi_ppqn = 480u;
static uint32_t  g_midi_tempo_us = 500000u;
static uint64_t  g_midi_cur_tick = 0u;
static uint64_t  g_midi_tick_acc_us = 0u;
static uint32_t  g_midi_events = 0u;
static uint32_t  g_midi_preload_ms = 0u;
static uint32_t  g_midi_ok = 0u;

/* --------------------------------------------------------------------------
 * Freestanding Utilities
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

static HX_NO_SSE char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static HX_NO_SSE int32_t str_ieq(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        if (to_lower(*a++) != to_lower(*b++)) return 0;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static HX_NO_SSE void copy_cstr(char *dst, const char *src, uint32_t max_len) {
    uint32_t i = 0u;
    if (max_len == 0u) return;
    while (i + 1u < max_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static HX_NO_SSE const char *next_arg(const char **pp, char *out, uint32_t out_sz) {
    const char *p = *pp;
    uint8_t quoted = 0u;
    uint32_t i = 0u;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') {
        *pp = p;
        return HX_NULL;
    }
    if (*p == '"') {
        quoted = 1u;
        p++;
    }
    while (*p != '\0' && (quoted ? (*p != '"') : (*p != ' ' && *p != '\t'))) {
        if (i + 1u < out_sz) out[i++] = *p;
        p++;
    }
    if (quoted && *p == '"') p++;
    out[i] = '\0';
    *pp = p;
    return out;
}

static HX_NO_SSE uint32_t parse_u32(const char *s) {
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++;
    }
    return v;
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

static HX_NO_SSE int32_t q14_sin(uint32_t phase_u8) {
    return (int32_t)g_sin256[phase_u8 & 255u];
}

static HX_NO_SSE int32_t q14_cos(uint32_t phase_u8) {
    return (int32_t)g_sin256[(phase_u8 + 64u) & 255u];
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

/* Shell sort: O(n^1.3), instant for 4096 entries on Pentium III / 386 */
static HX_NO_SSE void sort_u32(uint32_t *a, uint32_t n) {
    uint32_t gap = n >> 1;
    while (gap > 0u) {
        uint32_t i;
        for (i = gap; i < n; i++) {
            uint32_t tmp = a[i];
            uint32_t j = i;
            while (j >= gap && a[j - gap] > tmp) {
                a[j] = a[j - gap];
                j -= gap;
            }
            a[j] = tmp;
        }
        gap >>= 1;
    }
}

static HX_NO_SSE int32_t pan_from_x(int32_t x_px) {
    int32_t pan;
    if (x_px < 0) x_px = 0;
    if (x_px > (int32_t)SCR_W) x_px = (int32_t)SCR_W;
    pan = ((x_px - (int32_t)(SCR_W >> 1)) * 1600) / (int32_t)(SCR_W >> 1);
    if (pan < -1600) pan = -1600;
    if (pan > 1600)  pan = 1600;
    return pan;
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
            else if (dn && (ch == 'b' || ch == 'B')) g_key_bomb_req = 1u;
            else if (dn && (ch == 'm' || ch == 'M')) g_key_mute_req = 1u;
            else if (dn && (ch == '+' || ch == '=')) g_key_load_delta += 100;
            else if (dn && (ch == '-' || ch == '_')) g_key_load_delta -= 100;
        }
    }
}

/* --------------------------------------------------------------------------
 * Audio Engine: Soft Synth PCM BGM + 10-Voice SFX Pool + Optional MIDI BGM
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void *create_ds_buf(uint32_t frames, uint32_t flags) {
    HX_WAVEFORMATEX wfx;
    HX_DSBUFFERDESC dsbd;
    void *pBuf = HX_NULL;
    if (!g_pDS) return HX_NULL;

    zero_bytes(&wfx, sizeof(wfx));
    wfx.wFormatTag      = 1u;
    wfx.nChannels       = 2u;
    wfx.nSamplesPerSec  = AUDIO_RATE;
    wfx.wBitsPerSample  = 16u;
    wfx.nBlockAlign     = 4u;
    wfx.nAvgBytesPerSec = AUDIO_RATE * 4u;

    zero_bytes(&dsbd, sizeof(dsbd));
    dsbd.dwSize        = sizeof(dsbd);
    dsbd.dwFlags       = flags;
    dsbd.dwBufferBytes = frames * 4u;
    dsbd.lpwfxFormat   = &wfx;

    if (VTBL(g_pDS, DS_VTBL)->CreateSoundBuffer(g_pDS, &dsbd, &pBuf, HX_NULL) != 0u) {
        return HX_NULL;
    }
    return pBuf;
}

static HX_NO_SSE int16_t clamp_i16(int32_t v) {
    if (v > 32767)  return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

/* Smooth 120 BPM Am-F-C-G space-shooter theme (8.0 s loop, -6 dB headroom) */
static HX_NO_SSE void synth_bgm_pcm(void *pBuf) {
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, i;
    /* Phase increments in Q16.16 (step = hz * 65536 / 44100 * 256 / 256 -> idx = ph >> 8)
     * Use 16-bit table phase (0..65535 = full cycle): inc = (hz * 65536) / 44100. */
    static const uint16_t bass_inc[4] = { 163u, 130u, 194u, 146u }; /* A2=110, F2=87.3, C3=130.8, G2=98 */
    static const uint16_t arp_inc[4][4] = {
        { 327u, 389u, 490u, 654u }, /* Am: A3 C4 E4 A4 */
        { 260u, 327u, 389u, 519u }, /* F : F3 A3 C4 F4 */
        { 389u, 490u, 583u, 777u }, /* C : C4 E4 G4 C5 */
        { 291u, 367u, 437u, 583u }  /* G : G3 B3 D4 G4 */
    };
    static const uint16_t lead_inc[16] = {
        654u, 654u, 777u, 734u,  /* A4 A4 C5 B4 */
        519u, 0u,   654u, 777u,  /* F4 -  A4 C5 */
        873u, 777u, 654u, 734u,  /* D5 C5 A4 B4 */
        583u, 0u,   734u, 654u   /* G4 -  B4 A4 */
    };
    uint32_t ph_lead = 0u, ph_arp_l = 0u, ph_arp_r = 0u, ph_bass = 0u, ph_kick = 0u;
    uint32_t hat_lp = 0u;
    uint32_t lcg = 0x9E3779B9u;

    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, BGM_BYTES, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) {
        return;
    }
    {
        int16_t *out = (int16_t *)p1;
        uint32_t frames = l1 >> 2;
        for (i = 0u; i < frames; i++) {
            uint32_t bar     = i / 88200u;           /* 2.0 s per bar */
            uint32_t bar_pos = i - bar * 88200u;
            uint32_t beat    = bar_pos / 22050u;     /* 0.5 s per beat */
            uint32_t beat_p  = bar_pos - beat * 22050u;
            uint32_t eighth  = bar_pos / 11025u;
            uint32_t e_pos   = bar_pos - eighth * 11025u;
            uint32_t step16  = bar_pos / 5512u;
            uint32_t s_pos   = bar_pos - step16 * 5512u;
            if (bar > 3u) bar = 3u;

            /* 1. Bass (warm fundamental + gentle 2nd harmonic) */
            uint32_t b_inc = bass_inc[bar];
            ph_bass += b_inc;
            int32_t bass_env = 128 - (int32_t)((e_pos * 80u) / 11025u);
            if ((eighth & 1u) == 0u) bass_env = 160 - (int32_t)((e_pos * 96u) / 11025u);
            int32_t bass = (q14_sin(ph_bass >> 8) * 3 + q14_sin((ph_bass * 2u) >> 8)) >> 2;
            bass = (bass * bass_env * 2800) / (160 * 16384);

            /* 2. Stereo-spread soft arpeggio */
            uint32_t ai_l = arp_inc[bar][step16 & 3u];
            uint32_t ai_r = arp_inc[bar][(step16 + 2u) & 3u];
            ph_arp_l += ai_l;
            ph_arp_r += ai_r;
            int32_t arp_env = (s_pos < 220u) ? (int32_t)((s_pos * 128u) / 220u)
                                             : (128 - (int32_t)(((s_pos - 220u) * 110u) / 5292u));
            if (arp_env < 0) arp_env = 0;
            int32_t arp_l = (q14_sin(ph_arp_l >> 8) * arp_env * 1600) / (128 * 16384);
            int32_t arp_r = (q14_sin(ph_arp_r >> 8) * arp_env * 1600) / (128 * 16384);

            /* 3. Smooth lead melody (half-note per slot, 4 slots per bar) */
            uint32_t li = lead_inc[(bar * 4u + (beat & 3u)) & 15u];
            int32_t lead = 0;
            if (li != 0u) {
                ph_lead += li;
                int32_t lenv = (beat_p < 1200u) ? (int32_t)((beat_p * 128u) / 1200u)
                                                : (128 - (int32_t)(((beat_p - 1200u) * 90u) / 20850u));
                if (lenv < 0) lenv = 0;
                int32_t wave = (q14_sin(ph_lead >> 8) * 3 + q14_sin((ph_lead * 2u) >> 8)) >> 2;
                lead = (wave * lenv * 2800) / (128 * 16384);
            }

            /* 4. Soft kick drum on every beat */
            int32_t kick = 0;
            if (beat_p < 6000u) {
                uint32_t kinc = 68u + ((6000u - beat_p) * 160u) / 6000u; /* ~150 -> 46 Hz */
                ph_kick += kinc;
                int32_t kenv = (int32_t)(6000u - beat_p);
                kick = (q14_sin(ph_kick >> 8) * kenv * 3000) / (6000 * 16384);
            } else {
                ph_kick = 0u;
            }

            /* 5. Soft filtered hi-hat on off-beats */
            int32_t hat = 0;
            if ((eighth & 1u) != 0u && e_pos < 1800u) {
                lcg = lcg * 1664525u + 1013904223u;
                int32_t n = (int32_t)(lcg >> 16) - 32768;
                int32_t hp = n - (int32_t)hat_lp;
                hat_lp = (uint32_t)((int32_t)hat_lp + (hp >> 2));
                int32_t henv = (int32_t)(1800u - e_pos);
                hat = (hp * henv * 650) / (1800 * 32768);
            }

            /* Slight loop-boundary fade (first/last 256 samples) for zero click */
            int32_t l_val = bass + arp_l + lead + kick + hat;
            int32_t r_val = bass + arp_r + lead + kick + hat;
            if (i < 256u) {
                l_val = (l_val * (int32_t)i) >> 8;
                r_val = (r_val * (int32_t)i) >> 8;
            } else if (i >= frames - 256u) {
                int32_t g = (int32_t)(frames - 1u - i);
                l_val = (l_val * g) >> 8;
                r_val = (r_val * g) >> 8;
            }
            out[i * 2u]      = clamp_i16(l_val);
            out[i * 2u + 1u] = clamp_i16(r_val);
        }
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void synth_shot_sfx(void *pBuf) {
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, i, ph = 0u;
    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, SFX_SHOT_FRAMES * 4u, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) return;
    {
        int16_t *out = (int16_t *)p1;
        uint32_t frames = l1 >> 2;
        for (i = 0u; i < frames; i++) {
            uint32_t inc = 535u + ((frames - i) * 1430u) / frames; /* ~1320 -> 360 Hz */
            ph += inc;
            int32_t env = (i < 120u) ? (int32_t)((i * 256u) / 120u)
                                     : (int32_t)(((frames - i) * 256u) / frames);
            int32_t w = (q14_sin(ph >> 8) * 3 + q14_sin((ph * 2u) >> 8)) >> 2;
            int16_t s = clamp_i16((w * env * 13500) / (256 * 16384));
            out[i * 2u]      = s;
            out[i * 2u + 1u] = s;
        }
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void synth_hit_sfx(void *pBuf) {
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, i, ph1 = 0u, ph2 = 0u;
    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, SFX_HIT_FRAMES * 4u, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) return;
    {
        int16_t *out = (int16_t *)p1;
        uint32_t frames = l1 >> 2;
        for (i = 0u; i < frames; i++) {
            ph1 += 1300u; /* ~875 Hz */
            ph2 += 2050u; /* ~1380 Hz */
            int32_t env = (int32_t)(((frames - i) * 256u) / frames);
            int32_t w = (q14_sin(ph1 >> 8) + q14_sin(ph2 >> 8)) >> 1;
            int16_t s = clamp_i16((w * env * 12500) / (256 * 16384));
            out[i * 2u]      = s;
            out[i * 2u + 1u] = s;
        }
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void synth_exp_sfx(void *pBuf) {
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, i, ph = 0u;
    int32_t lp1 = 0, lp2 = 0;
    uint32_t lcg = 0xDEADBEEFu;
    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, SFX_EXP_FRAMES * 4u, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) return;
    {
        int16_t *out = (int16_t *)p1;
        uint32_t frames = l1 >> 2;
        for (i = 0u; i < frames; i++) {
            uint32_t rem = frames - i;
            uint32_t env = (rem * 256u) / frames;
            uint32_t env2 = (env * env) >> 8;
            /* Low-end boom: 130 -> 36 Hz */
            uint32_t b_inc = 53u + (rem * 140u) / frames;
            ph += b_inc;
            int32_t boom = (q14_sin(ph >> 8) * (int32_t)env * 14500) / (256 * 16384);
            /* 2-pole low-pass filtered noise burst */
            lcg = lcg * 1664525u + 1013904223u;
            int32_t noise = (int32_t)(lcg >> 16) - 32768;
            lp1 += (noise - lp1) >> 2;
            lp2 += (lp1 - lp2) >> 2;
            int32_t crackle = (lp2 * (int32_t)env2 * 15000) / (256 * 32768);
            int16_t s = clamp_i16(boom + crackle);
            out[i * 2u]      = s;
            out[i * 2u + 1u] = s;
        }
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void trigger_sfx_pool(void **pool, uint32_t pool_sz, uint32_t *idx,
                                       int32_t pan_mb, uint32_t freq_hz, int32_t vol_mb) {
    void *buf;
    if (!g_audio_ok || !pool_sz) return;
    buf = pool[*idx];
    *idx = (*idx + 1u) % pool_sz;
    if (!buf) return;
    VTBL(buf, DSB_VTBL)->Stop(buf);
    VTBL(buf, DSB_VTBL)->SetCurrentPosition(buf, 0u);
    VTBL(buf, DSB_VTBL)->SetPan(buf, pan_mb);
    VTBL(buf, DSB_VTBL)->SetFrequency(buf, freq_hz);
    VTBL(buf, DSB_VTBL)->SetVolume(buf, vol_mb);
    VTBL(buf, DSB_VTBL)->Play(buf, 0u, 0u, 0u);
}

static HX_NO_SSE void play_shot_sfx(int32_t x_px) {
    uint32_t freq = 42500u + (rng_next() % 3800u);
    trigger_sfx_pool(g_pSfxShot, SFX_SHOT_VOICES, &g_idx_shot, pan_from_x(x_px), freq, -100);
    g_sfx_shots++;
}

static HX_NO_SSE void play_hit_sfx(int32_t x_px) {
    uint32_t freq = 41000u + (rng_next() % 6000u);
    trigger_sfx_pool(g_pSfxHit, SFX_HIT_VOICES, &g_idx_hit, pan_from_x(x_px), freq, -100);
    g_sfx_hits++;
}

static HX_NO_SSE void play_exp_sfx(int32_t x_px, uint32_t is_big) {
    uint32_t freq = is_big ? (36000u + (rng_next() % 4000u)) : (40500u + (rng_next() % 4200u));
    trigger_sfx_pool(g_pSfxExp, SFX_EXP_VOICES, &g_idx_exp, pan_from_x(x_px), freq, is_big ? 0 : -100);
    g_sfx_exps++;
}

/* --------------------------------------------------------------------------
 * Optional GUS Hardware Wavetable MIDI BGM (--bgm midi)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint16_t be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static HX_NO_SSE uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static HX_NO_SSE uint32_t read_vlq(SMF_TRACK *t) {
    uint32_t v = 0u, i;
    for (i = 0u; i < 4u && t->cur < t->end; i++) {
        uint8_t b = *t->cur++;
        v = (v << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0u) break;
    }
    return v;
}

static HX_NO_SSE void reset_midi_tracks(void) {
    uint32_t i;
    g_midi_cur_tick = 0u;
    g_midi_tick_acc_us = 0u;
    g_midi_tempo_us = 500000u;
    for (i = 0u; i < g_midi_ntrks; i++) {
        SMF_TRACK *t = &g_midi_tracks[i];
        t->cur = t->start;
        t->run_status = 0u;
        t->done = 0u;
        t->next_tick = (t->cur < t->end) ? (uint64_t)read_vlq(t) : 0u;
    }
    if (g_hmo) {
        uint32_t ch;
        for (ch = 0u; ch < 16u; ch++) {
            (void)midiOutShortMsg(g_hmo, (0xB0u | ch) | (7u << 8) | (MIDI_BGM_CC7_DEFAULT << 16));
        }
    }
}

static HX_NO_SSE void send_sysex_bounded(const uint8_t *data, uint32_t len) {
    HX_MIDIHDR mh;
    uint32_t i, spin;
    if (!g_hmo || len == 0u || len > sizeof(g_sysex)) return;
    for (i = 0u; i < len; i++) g_sysex[i] = data[i];
    zero_bytes(&mh, sizeof(mh));
    mh.lpData = (char *)g_sysex;
    mh.dwBufferLength = len;
    if (midiOutPrepareHeader(g_hmo, &mh, sizeof(mh)) != 0u) return;
    if (midiOutLongMsg(g_hmo, &mh, sizeof(mh)) == 0u) {
        for (spin = 0u; spin < 50u; spin++) {
            if ((mh.dwFlags & MHDR_DONE) != 0u) break;
            Sleep(1u);
        }
    }
    (void)midiOutUnprepareHeader(g_hmo, &mh, sizeof(mh));
}

/*
 * Pre-scan all SMF tracks and silently pre-load referenced GF1 .PAT files
 * BEFORE gameplay and PCM DMA begin, eliminating opening Note-On stalls.
 */
static HX_NO_SSE void preload_midi_patches(void) {
    uint32_t seen_prog[4];
    uint32_t seen_drum[4];
    uint32_t i;
    uint64_t t0 = qpc_now();

    if (!g_hmo || g_midi_ntrks == 0u) return;
    zero_bytes(seen_prog, sizeof(seen_prog));
    zero_bytes(seen_drum, sizeof(seen_drum));

    for (i = 0u; i < g_midi_ntrks; i++) {
        SMF_TRACK tmp = g_midi_tracks[i];
        tmp.cur = tmp.start;
        tmp.run_status = 0u;
        tmp.done = 0u;
        if (tmp.cur < tmp.end) (void)read_vlq(&tmp);

        while (tmp.cur < tmp.end) {
            uint8_t status = *tmp.cur;
            if ((status & 0x80u) != 0u) {
                tmp.cur++;
                if (status < 0xF0u) tmp.run_status = status;
            } else {
                status = tmp.run_status;
            }

            if (status == 0xFFu) {
                uint8_t meta;
                uint32_t mlen;
                if (tmp.cur >= tmp.end) break;
                meta = *tmp.cur++;
                mlen = read_vlq(&tmp);
                if (tmp.cur + mlen > tmp.end) break;
                tmp.cur += mlen;
                if (meta == 0x2Fu) break;
            } else if (status == 0xF0u || status == 0xF7u) {
                uint32_t slen = read_vlq(&tmp);
                if (tmp.cur + slen > tmp.end) break;
                if (status == 0xF0u && slen + 1u <= sizeof(g_sysex)) {
                    uint32_t j;
                    g_sysex[0] = 0xF0u;
                    for (j = 0u; j < slen; j++) g_sysex[j + 1u] = tmp.cur[j];
                    send_sysex_bounded(g_sysex, slen + 1u);
                }
                tmp.cur += slen;
            } else if ((status & 0xF0u) >= 0x80u && (status & 0xF0u) <= 0xE0u) {
                uint8_t hi = (uint8_t)(status & 0xF0u);
                uint8_t ch = (uint8_t)(status & 0x0Fu);
                uint8_t d1 = (tmp.cur < tmp.end) ? *tmp.cur++ : 0u;
                uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && tmp.cur < tmp.end) ? *tmp.cur++ : 0u;
                if (hi == 0xC0u && ch != 9u) {
                    uint32_t bit = 1u << (d1 & 31u);
                    if ((seen_prog[d1 >> 5] & bit) == 0u) {
                        seen_prog[d1 >> 5] |= bit;
                        (void)midiOutShortMsg(g_hmo, (uint32_t)status | ((uint32_t)d1 << 8));
                    }
                } else if (hi == 0x90u && ch == 9u && d2 > 0u) {
                    uint32_t bit = 1u << (d1 & 31u);
                    if ((seen_drum[d1 >> 5] & bit) == 0u) {
                        seen_drum[d1 >> 5] |= bit;
                        (void)midiOutShortMsg(g_hmo, 0xA9u | ((uint32_t)d1 << 8));
                    }
                }
            } else {
                tmp.cur++;
            }
            if (tmp.cur < tmp.end) (void)read_vlq(&tmp);
        }
    }

    (void)midiOutReset(g_hmo);
    reset_midi_tracks();
    g_midi_preload_ms = qpc_to_us(qpc_now() - t0) / 1000u;
}

static HX_NO_SSE void init_midi_bgm(const char *path) {
    void *hf;
    uint32_t fsz, nr = 0u, hdr_len, pos, i;
    uint16_t ntrks, ppqn;

    if (midiOutGetNumDevs() == 0u) {
        log_str("MIDI_WARN=NO_DEVICE\r\n");
        return;
    }
    hf = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, HX_NULL,
                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    if (hf == INVALID_HANDLE_VALUE) {
        log_str("MIDI_WARN=OPEN_FAILED FILE="); log_str(path); log_str("\r\n");
        return;
    }
    fsz = GetFileSize(hf, HX_NULL);
    if (fsz < 14u || fsz > 2u * 1024u * 1024u) {
        CloseHandle(hf);
        log_str("MIDI_WARN=BAD_SIZE\r\n");
        return;
    }
    g_midi_buf = (uint8_t *)VirtualAlloc(HX_NULL, fsz, MEM_COMMIT, PAGE_READWRITE);
    if (!g_midi_buf || !ReadFile(hf, g_midi_buf, fsz, &nr, HX_NULL) || nr != fsz) {
        CloseHandle(hf);
        if (g_midi_buf) { VirtualFree(g_midi_buf, 0u, MEM_RELEASE); g_midi_buf = HX_NULL; }
        log_str("MIDI_WARN=READ_FAILED\r\n");
        return;
    }
    CloseHandle(hf);

    if (g_midi_buf[0] != 'M' || g_midi_buf[1] != 'T' || g_midi_buf[2] != 'h' || g_midi_buf[3] != 'd') {
        VirtualFree(g_midi_buf, 0u, MEM_RELEASE);
        g_midi_buf = HX_NULL;
        log_str("MIDI_WARN=NOT_SMF\r\n");
        return;
    }
    hdr_len = be32(g_midi_buf + 4u);
    ntrks   = be16(g_midi_buf + 10u);
    ppqn    = be16(g_midi_buf + 12u);
    if (ppqn == 0u || (ppqn & 0x8000u)) ppqn = 480u;
    if (ntrks > MAX_MIDI_TRACKS) ntrks = MAX_MIDI_TRACKS;
    g_midi_ppqn = ppqn;
    g_midi_ntrks = 0u;
    pos = 8u + hdr_len;
    for (i = 0u; i < ntrks && pos + 8u <= fsz; i++) {
        uint32_t tlen = be32(g_midi_buf + pos + 4u);
        if (g_midi_buf[pos] == 'M' && g_midi_buf[pos + 1u] == 'T' &&
            g_midi_buf[pos + 2u] == 'r' && g_midi_buf[pos + 3u] == 'k' &&
            pos + 8u + tlen <= fsz) {
            SMF_TRACK *t = &g_midi_tracks[g_midi_ntrks++];
            t->start = g_midi_buf + pos + 8u;
            t->end   = t->start + tlen;
        }
        pos += 8u + tlen;
    }
    if (g_midi_ntrks == 0u || midiOutOpen(&g_hmo, 0u, 0u, 0u, 0u) != 0u || !g_hmo) {
        VirtualFree(g_midi_buf, 0u, MEM_RELEASE);
        g_midi_buf = HX_NULL;
        g_hmo = HX_NULL;
        log_str("MIDI_WARN=OPEN_OUT_FAILED\r\n");
        return;
    }
    reset_midi_tracks();
    preload_midi_patches();
    g_midi_ok = 1u;
}

static HX_NO_SSE void step_midi_bgm(uint32_t dt_us) {
    uint32_t us_per_tick, advance, active = 0u, i;
    if (!g_midi_ok || !g_hmo || g_bgm_muted) return;
    if (dt_us > 100000u) dt_us = 100000u; /* clamp stall spikes */
    g_midi_tick_acc_us += (uint64_t)dt_us;
    us_per_tick = hx_udiv64_32((uint64_t)g_midi_tempo_us, g_midi_ppqn);
    if (us_per_tick == 0u) us_per_tick = 1u;
    advance = hx_udiv64_32(g_midi_tick_acc_us, us_per_tick);
    g_midi_tick_acc_us -= (uint64_t)advance * (uint64_t)us_per_tick;
    g_midi_cur_tick += (uint64_t)advance;

    for (i = 0u; i < g_midi_ntrks; i++) {
        SMF_TRACK *t = &g_midi_tracks[i];
        if (t->done) continue;
        active++;
        while (!t->done && t->next_tick <= g_midi_cur_tick) {
            uint8_t status;
            if (t->cur >= t->end) { t->done = 1u; break; }
            status = *t->cur;
            if ((status & 0x80u) != 0u) {
                t->cur++;
                if (status < 0xF0u) t->run_status = status;
            } else {
                status = t->run_status;
            }
            if (status == 0xFFu) {
                uint8_t meta;
                uint32_t mlen;
                if (t->cur >= t->end) { t->done = 1u; break; }
                meta = *t->cur++;
                mlen = read_vlq(t);
                if (t->cur + mlen > t->end) { t->done = 1u; break; }
                if (meta == 0x2Fu) { t->done = 1u; break; }
                if (meta == 0x51u && mlen == 3u) {
                    g_midi_tempo_us = ((uint32_t)t->cur[0] << 16) |
                                      ((uint32_t)t->cur[1] << 8) | t->cur[2];
                }
                t->cur += mlen;
            } else if (status == 0xF0u || status == 0xF7u) {
                uint32_t slen = read_vlq(t);
                if (t->cur + slen > t->end) { t->done = 1u; break; }
                if (status == 0xF0u && slen + 1u <= sizeof(g_sysex)) {
                    uint32_t j;
                    g_sysex[0] = 0xF0u;
                    for (j = 0u; j < slen; j++) g_sysex[j + 1u] = t->cur[j];
                    send_sysex_bounded(g_sysex, slen + 1u);
                }
                t->cur += slen;
            } else if ((status & 0xF0u) >= 0x80u && (status & 0xF0u) <= 0xE0u) {
                uint8_t hi = (uint8_t)(status & 0xF0u);
                uint8_t d1 = (t->cur < t->end) ? *t->cur++ : 0u;
                uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && t->cur < t->end) ? *t->cur++ : 0u;
                if (hi == 0xB0u && d1 == 7u) {
                    d2 = (uint8_t)(((uint32_t)d2 * MIDI_BGM_CC7_SCALE_NUM) / 100u);
                }
                uint32_t msg = (uint32_t)status | ((uint32_t)d1 << 8) | ((uint32_t)d2 << 16);
                (void)midiOutShortMsg(g_hmo, msg);
                g_midi_events++;
            } else {
                t->cur++;
            }
            if (t->cur >= t->end) t->done = 1u;
            else t->next_tick += (uint64_t)read_vlq(t);
        }
    }
    if (active == 0u) {
        (void)midiOutReset(g_hmo);
        reset_midi_tracks();
    }
}

static HX_NO_SSE void init_audio(const char *midi_path) {
    HX_WAVEFORMATEX wfx;
    HX_DSBUFFERDESC dsbd;
    uint32_t ctrl_flags = HX_DSBCAPS_CTRLFREQUENCY | HX_DSBCAPS_CTRLPAN | HX_DSBCAPS_CTRLVOLUME;
    uint32_t i;

    if (DirectSoundCreate(HX_NULL, &g_pDS, HX_NULL) != 0u || !g_pDS) return;
    VTBL(g_pDS, DS_VTBL)->SetCooperativeLevel(g_pDS, 0u, HX_DSSCL_PRIORITY);

    zero_bytes(&wfx, sizeof(wfx));
    wfx.wFormatTag      = 1u;
    wfx.nChannels       = 2u;
    wfx.nSamplesPerSec  = AUDIO_RATE;
    wfx.wBitsPerSample  = 16u;
    wfx.nBlockAlign     = 4u;
    wfx.nAvgBytesPerSec = AUDIO_RATE * 4u;

    zero_bytes(&dsbd, sizeof(dsbd));
    dsbd.dwSize  = sizeof(dsbd);
    dsbd.dwFlags = HX_DSBCAPS_PRIMARYBUFFER;
    if (VTBL(g_pDS, DS_VTBL)->CreateSoundBuffer(g_pDS, &dsbd, &g_pDsPrim, HX_NULL) == 0u && g_pDsPrim) {
        VTBL(g_pDsPrim, DSB_VTBL)->SetFormat(g_pDsPrim, &wfx);
    }

    /* SFX pool base buffers + DuplicateSoundBuffer clones */
    g_pSfxShot[0] = create_ds_buf(SFX_SHOT_FRAMES, ctrl_flags);
    if (g_pSfxShot[0]) {
        synth_shot_sfx(g_pSfxShot[0]);
        for (i = 1u; i < SFX_SHOT_VOICES; i++) {
            VTBL(g_pDS, DS_VTBL)->DuplicateSoundBuffer(g_pDS, g_pSfxShot[0], &g_pSfxShot[i]);
        }
    }
    g_pSfxHit[0] = create_ds_buf(SFX_HIT_FRAMES, ctrl_flags);
    if (g_pSfxHit[0]) {
        synth_hit_sfx(g_pSfxHit[0]);
        for (i = 1u; i < SFX_HIT_VOICES; i++) {
            VTBL(g_pDS, DS_VTBL)->DuplicateSoundBuffer(g_pDS, g_pSfxHit[0], &g_pSfxHit[i]);
        }
    }
    g_pSfxExp[0] = create_ds_buf(SFX_EXP_FRAMES, ctrl_flags);
    if (g_pSfxExp[0]) {
        synth_exp_sfx(g_pSfxExp[0]);
        for (i = 1u; i < SFX_EXP_VOICES; i++) {
            VTBL(g_pDS, DS_VTBL)->DuplicateSoundBuffer(g_pDS, g_pSfxExp[0], &g_pSfxExp[i]);
        }
    }

    if (g_bgm_mode == BGM_PCM) {
        g_pBgmBuf = create_ds_buf(BGM_FRAMES, ctrl_flags);
        if (g_pBgmBuf) {
            synth_bgm_pcm(g_pBgmBuf);
            VTBL(g_pBgmBuf, DSB_VTBL)->SetVolume(g_pBgmBuf, BGM_VOL_MB);
            g_bgm_prev_pos = 0u;
            g_bgm_total_bytes = 0u;
        }
    } else if (g_bgm_mode == BGM_MIDI) {
        init_midi_bgm(midi_path);
    }

    g_audio_ok = (g_pSfxShot[0] && g_pSfxExp[0]) ? 1u : 0u;
}

static HX_NO_SSE void start_audio_playback(void) {
    if (g_bgm_mode == BGM_PCM && g_pBgmBuf) {
        g_bgm_prev_pos = 0u;
        g_bgm_total_bytes = 0u;
        (void)VTBL(g_pBgmBuf, DSB_VTBL)->Play(g_pBgmBuf, 0u, 0u, 1u);
    }
}

static HX_NO_SSE void sample_audio_health(void) {
    uint32_t active = 0u, st = 0u, i;
    if (g_pBgmBuf) {
        uint32_t play_pos = 0u, write_pos = 0u;
        VTBL(g_pBgmBuf, DSB_VTBL)->GetStatus(g_pBgmBuf, &st);
        if ((st & HX_DSBSTATUS_PLAYING) != 0u) active++;
        if (VTBL(g_pBgmBuf, DSB_VTBL)->GetCurrentPosition(g_pBgmBuf, &play_pos, &write_pos) == 0u) {
            uint32_t delta = (play_pos >= g_bgm_prev_pos)
                ? (play_pos - g_bgm_prev_pos)
                : (BGM_BYTES - g_bgm_prev_pos + play_pos);
            g_bgm_total_bytes += (uint64_t)delta;
            g_bgm_prev_pos = play_pos;
        }
    }
    for (i = 0u; i < SFX_SHOT_VOICES; i++) {
        if (g_pSfxShot[i] && VTBL(g_pSfxShot[i], DSB_VTBL)->GetStatus(g_pSfxShot[i], &st) == 0u &&
            (st & HX_DSBSTATUS_PLAYING) != 0u) active++;
    }
    for (i = 0u; i < SFX_HIT_VOICES; i++) {
        if (g_pSfxHit[i] && VTBL(g_pSfxHit[i], DSB_VTBL)->GetStatus(g_pSfxHit[i], &st) == 0u &&
            (st & HX_DSBSTATUS_PLAYING) != 0u) active++;
    }
    for (i = 0u; i < SFX_EXP_VOICES; i++) {
        if (g_pSfxExp[i] && VTBL(g_pSfxExp[i], DSB_VTBL)->GetStatus(g_pSfxExp[i], &st) == 0u &&
            (st & HX_DSBSTATUS_PLAYING) != 0u) active++;
    }
    if (active > g_peak_voices) g_peak_voices = active;
}

static HX_NO_SSE void shutdown_audio(void) {
    uint32_t i;
    if (g_hmo) {
        (void)midiOutReset(g_hmo);
        (void)midiOutClose(g_hmo);
        g_hmo = HX_NULL;
    }
    if (g_midi_buf) {
        VirtualFree(g_midi_buf, 0u, MEM_RELEASE);
        g_midi_buf = HX_NULL;
    }
    for (i = 0u; i < SFX_SHOT_VOICES; i++) {
        if (g_pSfxShot[i]) { VTBL(g_pSfxShot[i], DSB_VTBL)->Stop(g_pSfxShot[i]); VTBL(g_pSfxShot[i], DSB_VTBL)->Release(g_pSfxShot[i]); g_pSfxShot[i] = HX_NULL; }
    }
    for (i = 0u; i < SFX_HIT_VOICES; i++) {
        if (g_pSfxHit[i]) { VTBL(g_pSfxHit[i], DSB_VTBL)->Stop(g_pSfxHit[i]); VTBL(g_pSfxHit[i], DSB_VTBL)->Release(g_pSfxHit[i]); g_pSfxHit[i] = HX_NULL; }
    }
    for (i = 0u; i < SFX_EXP_VOICES; i++) {
        if (g_pSfxExp[i]) { VTBL(g_pSfxExp[i], DSB_VTBL)->Stop(g_pSfxExp[i]); VTBL(g_pSfxExp[i], DSB_VTBL)->Release(g_pSfxExp[i]); g_pSfxExp[i] = HX_NULL; }
    }
    if (g_pBgmBuf) {
        VTBL(g_pBgmBuf, DSB_VTBL)->Stop(g_pBgmBuf);
        VTBL(g_pBgmBuf, DSB_VTBL)->Release(g_pBgmBuf);
        g_pBgmBuf = HX_NULL;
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
    g_midi_ok = 0u;
}

/* --------------------------------------------------------------------------
 * Procedural Pixel Art Generators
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
            if (dx * dx + dy * dy <= r * r) put_px(base, pitch_px, sw, sh, cx + dx, cy + dy, col);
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

    for (y = 0u; y < BG_H; y++) {
        int32_t neb = (q14_sin(y >> 2) + 16384) >> 12;
        uint16_t space_col = RGB565(4 + neb, 8 + neb, 24 + neb * 2);
        uint16_t *row = base + y * pitch_px;
        for (x = 0u; x < SCR_W; x++) {
            uint16_t c = space_col;
            if (x < 64u || x >= SCR_W - 64u) {
                uint32_t tx = (x < 64u) ? x : (SCR_W - 1u - x);
                uint32_t ty = y & 63u;
                if (tx >= 56u) {
                    c = (((x + y) >> 3) & 1u) ? RGB565(220, 160, 24) : RGB565(40, 40, 48);
                } else if (ty < 4u || ty >= 60u || (tx & 31u) < 2u) {
                    c = RGB565(28, 36, 52);
                } else if (tx >= 12u && tx <= 44u && ty >= 12u && ty <= 52u) {
                    c = RGB565(48, 58, 78);
                    if ((tx == 16u || tx == 40u) && (ty == 16u || ty == 48u)) {
                        c = RGB565(120, 136, 160);
                    }
                } else {
                    c = RGB565(38, 46, 66);
                }
            } else if ((y & 127u) < 6u && (x & 31u) < 28u) {
                c = RGB565(18, 28, 56);
            }
            row[x] = c;
        }
    }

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
            if (y >= 2 && y < 25) {
                int32_t hw = (y < 10) ? (y / 2 + 1) : ((y < 18) ? (y - 5) : (14 - (y - 18)));
                if (dx <= hw) {
                    uint16_t col = RGB565(216, 224, 240);
                    if (y >= 6 && y <= 14 && dx <= 2) col = RGB565(40, 210, 255);
                    else if (dx >= hw - 1) col = RGB565(40, 88, 176);
                    else if (y >= 16 && y <= 20 && dx >= 6 && dx <= 9) col = RGB565(240, 64, 48);
                    else if (dx == 0) col = RGB565(255, 255, 255);
                    put_px(base, pitch_px, SHEET_W, SHEET_H, ox + x, oy + y, col);
                }
            }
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

static HX_NO_SSE void draw_enemy_scout(uint16_t *base, uint32_t pitch_px, int32_t ox, int32_t oy, uint32_t flash) {
    int32_t y, x;
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 32; x++) {
            int32_t dx = (x >= 16) ? (x - 16) : (15 - x);
            if (y >= 3 && y < 29) {
                int32_t hw = (y < 14) ? (13 - (14 - y) / 2) : (29 - y);
                if (dx <= hw && (y < 18 || dx <= (29 - y) + 1)) {
                    uint16_t col = flash ? RGB565(255, 255, 255) : RGB565(200, 48, 40);
                    if (!flash) {
                        if (y >= 11 && y <= 17 && dx <= 3) col = RGB565(255, 224, 64);
                        else if (dx == hw || dx == hw - 1) col = RGB565(120, 20, 20);
                        else if (dx >= 7 && y >= 8 && y <= 16) col = RGB565(232, 128, 40);
                    }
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
                    if (y >= 18 && y <= 28 && dx <= 6) col = RGB565(56, 240, 255);
                    else if (dx >= hw - 2) col = RGB565(64, 72, 88);
                    else if (y >= 12 && y <= 34 && dx >= 10 && dx <= 15) col = RGB565(184, 56, 56);
                    put_px(base, pitch_px, SHEET_W, SHEET_H, ox + x, oy + y, col);
                }
            }
        }
    }
}

static HX_NO_SSE void draw_enemy_interceptor(uint16_t *base, uint32_t pitch_px, int32_t ox, int32_t oy) {
    int32_t y, x;
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 32; x++) {
            int32_t dx = (x >= 16) ? (x - 16) : (15 - x);
            if (y >= 2 && y < 30) {
                int32_t hw = (y < 20) ? ((y >> 1) + 2) : (30 - y);
                if (dx <= hw) {
                    uint16_t col = RGB565(40, 200, 120);
                    if (y >= 14 && y <= 20 && dx <= 2) col = RGB565(255, 255, 160);
                    else if (dx >= hw - 1) col = RGB565(16, 96, 64);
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

    for (y = 0u; y < SHEET_H; y++) {
        uint16_t *row = base + y * pitch_px;
        for (x = 0u; x < SHEET_W; x++) row[x] = CKEY_MAG;
    }

    draw_player_sprite(base, pitch_px, 0,   0, 0);
    draw_player_sprite(base, pitch_px, 32,  0, 1);
    draw_enemy_scout(base,   pitch_px, 64,  0, 0u);
    draw_enemy_bomber(base,  pitch_px, 96,  0);
    draw_enemy_interceptor(base, pitch_px, 192, 0);
    draw_enemy_scout(base,   pitch_px, 224, 0, 1u); /* white hit-flash */

    /* Player twin plasma bolt (144,0 16x16) */
    for (y = 1; y < 15; y++) {
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 4,  (int32_t)y, RGB565(80, 224, 255));
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 5,  (int32_t)y, RGB565(255, 255, 255));
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 10, (int32_t)y, RGB565(80, 224, 255));
        put_px(base, pitch_px, SHEET_W, SHEET_H, 144 + 11, (int32_t)y, RGB565(255, 255, 255));
    }

    /* Enemy orbs (160,0 & 176,0 16x16) */
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 168, 8, 6, RGB565(255, 64, 24));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 168, 8, 4, RGB565(255, 192, 48));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 168, 8, 2, RGB565(255, 255, 255));

    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 184, 8, 6, RGB565(24, 128, 255));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 184, 8, 4, RGB565(80, 224, 255));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 184, 8, 2, RGB565(255, 255, 255));

    /* 4-frame pixel explosion (0..127,48 32x32 each) */
    for (f = 0u; f < 4u; f++) {
        int32_t ox = (int32_t)(f * 32u);
        draw_disc(base, pitch_px, SHEET_W, SHEET_H, ox + 16, 64, (int32_t)(6u + f * 3u),
                  (f < 3u) ? RGB565(240, 80, 16) : RGB565(120, 40, 24));
        if (f < 3u) draw_disc(base, pitch_px, SHEET_W, SHEET_H, ox + 16, 64, (int32_t)(4u + f * 2u), RGB565(255, 224, 64));
        if (f < 2u) draw_disc(base, pitch_px, SHEET_W, SHEET_H, ox + 16, 64, 3, RGB565(255, 255, 255));
    }

    /* Parallax foreground star streak (128,48 16x16) */
    for (y = 2; y < 14; y++) {
        put_px(base, pitch_px, SHEET_W, SHEET_H, 128 + 8, (int32_t)y,
               (y >= 6 && y <= 9) ? RGB565(255, 255, 255) : RGB565(120, 184, 255));
    }

    /* Spark debris (144,48 16x16) */
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 152, 56, 3, RGB565(255, 220, 80));
    draw_disc(base, pitch_px, SHEET_W, SHEET_H, 152, 56, 1, RGB565(255, 255, 255));

    /* Shield ring (160,48 32x32) */
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 32; x++) {
            int32_t dx = (int32_t)x - 16, dy = (int32_t)y - 16;
            int32_t d2 = dx * dx + dy * dy;
            if (d2 >= 169 && d2 <= 225) {
                put_px(base, pitch_px, SHEET_W, SHEET_H, 160 + (int32_t)x, 48 + (int32_t)y, RGB565(96, 232, 255));
            }
        }
    }

    VTBL(pSheet, DDS_VTBL)->Unlock(pSheet, HX_NULL);
}

static HX_NO_SSE void draw_hud_strip(void *pHud, const char *line1, const char *line2) {
    S_DDSURFACEDESC ddsd;
    uint16_t *base;
    uint32_t pitch_px, y, x, li;
    const char *lines[2] = { line1, line2 };
    uint32_t ys[2] = { 5u, 17u };
    uint16_t cols[2] = { RGB565(255, 240, 128), RGB565(160, 240, 255) };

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
    VTBL(pHud, DDS_VTBL)->Unlock(pHud, HX_NULL);
}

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
 * Wave AI, Collision, Smart Bomb & Scene Simulation
 * -------------------------------------------------------------------------- */

static HX_NO_SSE void spawn_enemy(uint32_t idx) {
    ENEMY *e = &g_enemies[idx];
    uint32_t r = rng_next();
    e->active = 1u;
    e->kind = (uint8_t)((idx % 5u == 0u) ? 1u : ((idx % 3u == 0u) ? 2u : 0u));
    e->hp = (e->kind == 1u) ? 6 : ((e->kind == 2u) ? 1 : 2);
    e->x = (int32_t)((80u + (r % 460u)) << 8);
    e->y = (int32_t)((HUD_H + 16u + ((r >> 8) % 100u)) << 8);
    e->vx = 0;
    e->vy = (e->kind == 1u) ? 90 : ((e->kind == 2u) ? 280 : 180);
    e->phase = (uint8_t)(r & 255u);
    e->fire_cd = (uint8_t)(24u + ((r >> 16) % 48u));
    e->hit_flash = 0u;
}

static HX_NO_SSE void spawn_exp(int32_t x_px, int32_t y_px, uint32_t with_sparks) {
    uint32_t i, s;
    for (i = 0u; i < MAX_EXPS; i++) {
        if (!g_exps[i].active) {
            g_exps[i].active = 1u;
            g_exps[i].x = x_px;
            g_exps[i].y = y_px;
            g_exps[i].frame = 0u;
            g_exps[i].timer = 3u;
            break;
        }
    }
    if (with_sparks) {
        uint32_t spawned = 0u;
        for (s = 0u; s < MAX_SPARKS && spawned < 4u; s++) {
            if (!g_sparks[s].life) {
                uint32_t ang = (rng_next() & 255u);
                g_sparks[s].x = (x_px + 8) << 8;
                g_sparks[s].y = (y_px + 8) << 8;
                g_sparks[s].vx = (q14_cos(ang) * 700) >> 14;
                g_sparks[s].vy = (q14_sin(ang) * 700) >> 14;
                g_sparks[s].life = 16u;
                spawned++;
            }
        }
    }
}

static HX_NO_SSE void spawn_enemy_bullet(int32_t x_q8, int32_t y_q8, int32_t vx, int32_t vy, uint8_t kind) {
    uint32_t i;
    for (i = 0u; i < MAX_EBULLETS; i++) {
        if (!g_ebullets[i].active) {
            g_ebullets[i].active = 1u;
            g_ebullets[i].x = x_q8;
            g_ebullets[i].y = y_q8;
            g_ebullets[i].vx = vx;
            g_ebullets[i].vy = vy;
            g_ebullets[i].kind = kind;
            g_ebullets[i].is_curtain = 0u;
            return;
        }
    }
}

static HX_NO_SSE void init_scene(uint32_t target_sprites) {
    uint32_t i, n_enemies = 12u, curtain_n;
    g_target_sprites = target_sprites;
    zero_bytes(g_enemies, sizeof(g_enemies));
    zero_bytes(g_pbolts, sizeof(g_pbolts));
    zero_bytes(g_ebullets, sizeof(g_ebullets));
    zero_bytes(g_exps, sizeof(g_exps));
    zero_bytes(g_sparks, sizeof(g_sparks));

    g_rng = 0x2468ACE1u;
    for (i = 0u; i < NUM_FG_STARS; i++) {
        g_fg_stars[i].x = (int32_t)(72u + (rng_next() % (SCR_W - 144u)));
        g_fg_stars[i].y = (int32_t)(HUD_H + (rng_next() % (SCR_H - HUD_H)));
        g_fg_stars[i].spd = (uint8_t)(5u + (i & 3u));
    }
    for (i = 0u; i < n_enemies; i++) {
        spawn_enemy(i);
    }

    curtain_n = (target_sprites > n_enemies + 32u) ? (target_sprites - n_enemies - 32u) : 20u;
    if (curtain_n > MAX_EBULLETS - 64u) curtain_n = MAX_EBULLETS - 64u;
    for (i = 0u; i < curtain_n; i++) {
        uint32_t ang = (i * 256u / curtain_n) & 255u;
        uint32_t spd = 240u + ((i & 7u) * 80u);
        g_ebullets[i].active = 1u;
        g_ebullets[i].is_curtain = 1u;
        g_ebullets[i].kind = (uint8_t)((i & 1u) ? 1u : 2u);
        g_ebullets[i].x = (int32_t)((80u + (rng_next() % 464u)) << 8);
        g_ebullets[i].y = (int32_t)((HUD_H + (rng_next() % (SCR_H - HUD_H - 16u))) << 8);
        g_ebullets[i].vx = (q14_cos(ang) * (int32_t)spd) >> 14;
        g_ebullets[i].vy = (q14_sin(ang) * (int32_t)spd) >> 14;
        if (g_ebullets[i].vy > -64 && g_ebullets[i].vy < 64) g_ebullets[i].vy = 200;
    }
    g_px = 304;
    g_py = 396;
    g_score = 0u;
    g_kills = 0u;
    g_shield_timer = 0u;
    g_fire_cd = 0u;
    g_bomb_pending = 0u;
    g_bomb_delay = 0u;
}

static HX_NO_SSE void trigger_smart_bomb(void) {
    uint32_t i;
    /* Clear enemy bullets immediately */
    for (i = 0u; i < MAX_EBULLETS; i++) {
        if (g_ebullets[i].active && !g_ebullets[i].is_curtain) {
            g_ebullets[i].active = 0u;
        }
    }
    g_bomb_pending = 6u;
    g_bomb_delay = 0u;
}

static HX_NO_SSE void step_scene(uint32_t frame, uint32_t interactive) {
    uint32_t i, j, firing = 0u;

    /* Parallax foreground stars */
    for (i = 0u; i < NUM_FG_STARS; i++) {
        g_fg_stars[i].y += (int32_t)g_fg_stars[i].spd;
        if (g_fg_stars[i].y >= (int32_t)SCR_H) {
            g_fg_stars[i].y = (int32_t)HUD_H;
            g_fg_stars[i].x = (int32_t)(72u + (rng_next() % (SCR_W - 144u)));
        }
    }

    /* Player control (interactive or autopilot AI) */
    if (interactive) {
        if (g_key_left)  g_px -= 5;
        if (g_key_right) g_px += 5;
        if (g_key_up)    g_py -= 4;
        if (g_key_down)  g_py += 4;
        firing = g_key_fire;
        if (g_key_bomb_req) {
            g_key_bomb_req = 0u;
            trigger_smart_bomb();
        }
    } else {
        /* Track closest enemy horizontally and weave gently */
        int32_t tx = 304 + ((q14_sin(frame * 2u) * 140) >> 14);
        for (i = 0u; i < 12u; i++) {
            if (g_enemies[i].active) {
                tx = (g_enemies[i].x >> 8);
                break;
            }
        }
        if (g_px < tx - 6) g_px += 4;
        else if (g_px > tx + 6) g_px -= 4;
        g_py = 392 + ((q14_sin(frame * 3u) * 20) >> 14);
        firing = 1u;
        if (frame == 60u || (frame > 60u && (frame % 360u) == 0u)) {
            trigger_smart_bomb();
        }
    }
    if (g_px < 68) g_px = 68;
    if (g_px > (int32_t)(SCR_W - 68u - 32u)) g_px = (int32_t)(SCR_W - 68u - 32u);
    if (g_py < (int32_t)(HUD_H + 8u)) g_py = (int32_t)(HUD_H + 8u);
    if (g_py > (int32_t)(SCR_H - 40u)) g_py = (int32_t)(SCR_H - 40u);
    if (g_shield_timer > 0u) g_shield_timer--;

    /* Staggered smart-bomb explosions (pressures concurrent Explosion SFX) */
    if (g_bomb_pending > 0u) {
        if (g_bomb_delay == 0u) {
            uint32_t idx = g_bomb_pending % 12u;
            int32_t ex = g_enemies[idx].x >> 8;
            int32_t ey = g_enemies[idx].y >> 8;
            spawn_exp(ex, ey, 1u);
            play_exp_sfx(ex, 1u);
            g_score += 200u;
            g_kills++;
            spawn_enemy(idx);
            g_bomb_pending--;
            g_bomb_delay = 5u;
        } else {
            g_bomb_delay--;
        }
    }

    /* Player firing (6-frame cadence = 10 shots/s) */
    if (g_fire_cd > 0u) g_fire_cd--;
    if (firing && g_fire_cd == 0u) {
        for (i = 0u; i < MAX_PBOLTS; i++) {
            if (!g_pbolts[i].active) {
                g_pbolts[i].active = 1u;
                g_pbolts[i].x = (g_px + 8) << 8;
                g_pbolts[i].y = (g_py - 8) << 8;
                g_pbolts[i].vy = -(9 << 8);
                g_fire_cd = 6u;
                play_shot_sfx(g_px + 16);
                break;
            }
        }
    }

    /* Update enemies & AI firing */
    for (i = 0u; i < 12u; i++) {
        ENEMY *e = &g_enemies[i];
        int32_t ex, ey;
        if (!e->active) { spawn_enemy(i); continue; }
        if (e->hit_flash > 0u) e->hit_flash--;
        e->phase = (uint8_t)((e->phase + 3u) & 255u);
        if (e->kind == 0u) {
            e->vx = (q14_sin(e->phase) * 320) >> 14;
            e->x += e->vx;
            e->y += e->vy;
        } else if (e->kind == 1u) {
            e->vx = (q14_sin(e->phase >> 1) * 180) >> 14;
            e->x += e->vx;
            if ((e->y >> 8) < 110) e->y += e->vy;
        } else {
            int32_t dx = (g_px << 8) - e->x;
            e->vx = (dx > 0) ? 260 : -260;
            e->x += e->vx;
            e->y += e->vy;
        }
        ex = e->x >> 8;
        ey = e->y >> 8;
        if (ex < 72) { e->x = 72 << 8; e->vx = -e->vx; }
        if (ex > 516) { e->x = 516 << 8; e->vx = -e->vx; }
        if (ey > (int32_t)SCR_H) { spawn_enemy(i); continue; }

        if (e->fire_cd > 0u) {
            e->fire_cd--;
        } else if (e->kind == 1u) {
            uint32_t k;
            for (k = 0u; k < 8u; k++) {
                uint32_t a = k * 32u;
                spawn_enemy_bullet(e->x + (16 << 8), e->y + (24 << 8),
                                   (q14_cos(a) * 420) >> 14, (q14_sin(a) * 420) >> 14, 2u);
            }
            e->fire_cd = 72u;
        } else {
            spawn_enemy_bullet(e->x + (8 << 8), e->y + (20 << 8), 0, 560, 1u);
            e->fire_cd = 64u;
        }
    }

    /* Update player bolts & check AABB collision against enemies */
    for (i = 0u; i < MAX_PBOLTS; i++) {
        PBOLT *b = &g_pbolts[i];
        int32_t bx, by;
        if (!b->active) continue;
        b->y += b->vy;
        bx = b->x >> 8;
        by = b->y >> 8;
        if (by < (int32_t)HUD_H) { b->active = 0u; continue; }
        for (j = 0u; j < 12u; j++) {
            ENEMY *e = &g_enemies[j];
            int32_t ex = e->x >> 8, ey = e->y >> 8;
            int32_t sz = (e->kind == 1u) ? 44 : 28;
            if (bx + 12 >= ex && bx <= ex + sz && by + 12 >= ey && by <= ey + sz) {
                b->active = 0u;
                e->hp--;
                e->hit_flash = 3u;
                if (e->hp <= 0) {
                    spawn_exp(ex, ey, 1u);
                    play_exp_sfx(ex + (sz >> 1), (e->kind == 1u) ? 1u : 0u);
                    g_score += (e->kind == 1u) ? 500u : 100u;
                    g_kills++;
                    spawn_enemy(j);
                } else {
                    play_hit_sfx(ex + (sz >> 1));
                }
                break;
            }
        }
    }

    /* Update enemy bullets & curtain */
    for (i = 0u; i < MAX_EBULLETS; i++) {
        EBULLET *eb = &g_ebullets[i];
        int32_t bx, by;
        if (!eb->active) continue;
        eb->x += eb->vx;
        eb->y += eb->vy;
        bx = eb->x >> 8;
        by = eb->y >> 8;
        if (bx < 64 || bx > (int32_t)(SCR_W - 80u)) {
            eb->vx = -eb->vx;
            eb->x += eb->vx;
            bx = eb->x >> 8;
        }
        if (by < (int32_t)HUD_H || by > (int32_t)(SCR_H - 16u)) {
            if (eb->is_curtain) {
                uint32_t eidx = i % 12u;
                eb->x = g_enemies[eidx].x + (12 << 8);
                eb->y = g_enemies[eidx].y + (20 << 8);
            } else {
                eb->active = 0u;
            }
            continue;
        }
        if (!eb->is_curtain && g_shield_timer == 0u &&
            bx + 10 >= g_px + 8 && bx <= g_px + 24 &&
            by + 10 >= g_py + 8 && by <= g_py + 24) {
            eb->active = 0u;
            g_shield_timer = 18u;
            play_hit_sfx(g_px + 16);
        }
    }

    /* Explosions & sparks */
    for (i = 0u; i < MAX_EXPS; i++) {
        if (!g_exps[i].active) continue;
        if (g_exps[i].timer > 0u) g_exps[i].timer--;
        else {
            g_exps[i].frame++;
            g_exps[i].timer = 3u;
            if (g_exps[i].frame >= 4u) g_exps[i].active = 0u;
        }
    }
    for (i = 0u; i < MAX_SPARKS; i++) {
        if (!g_sparks[i].life) continue;
        g_sparks[i].x += g_sparks[i].vx;
        g_sparks[i].y += g_sparks[i].vy;
        g_sparks[i].life--;
    }
}

static HX_NO_SSE void render_scene(void *pTarget, void *pBg, void *pSheet, void *pHud, uint32_t frame) {
    uint32_t scroll = (frame * 3u) % BG_H;
    uint32_t slice1 = BG_H - scroll;
    S_RECT rcS, rcD;
    uint32_t i;

    /* 1. Layer 0: Scrolling armored space corridor */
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

    /* 2. Layer 1: Parallax foreground stars */
    for (i = 0u; i < NUM_FG_STARS; i++) {
        rcS.left = 128; rcS.top = 48; rcS.right = 144; rcS.bottom = 64;
        rcD.left = g_fg_stars[i].x; rcD.top = g_fg_stars[i].y;
        rcD.right = rcD.left + 16; rcD.bottom = rcD.top + 16;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 3. Enemies */
    for (i = 0u; i < 12u; i++) {
        ENEMY *e = &g_enemies[i];
        if (!e->active) continue;
        rcD.left = e->x >> 8; rcD.top = e->y >> 8;
        if (e->kind == 1u) {
            rcS.left = 96; rcS.top = 0; rcS.right = 144; rcS.bottom = 48;
            rcD.right = rcD.left + 48; rcD.bottom = rcD.top + 48;
        } else if (e->hit_flash > 0u) {
            rcS.left = 224; rcS.top = 0; rcS.right = 256; rcS.bottom = 32;
            rcD.right = rcD.left + 32; rcD.bottom = rcD.top + 32;
        } else if (e->kind == 2u) {
            rcS.left = 192; rcS.top = 0; rcS.right = 224; rcS.bottom = 32;
            rcD.right = rcD.left + 32; rcD.bottom = rcD.top + 32;
        } else {
            rcS.left = 64; rcS.top = 0; rcS.right = 96; rcS.bottom = 32;
            rcD.right = rcD.left + 32; rcD.bottom = rcD.top + 32;
        }
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 4. Player fighter + optional shield ring */
    {
        int32_t fx = ((frame >> 2) & 1u) ? 32 : 0;
        rcS.left = fx; rcS.top = 0; rcS.right = fx + 32; rcS.bottom = 32;
        rcD.left = g_px; rcD.top = g_py; rcD.right = g_px + 32; rcD.bottom = g_py + 32;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
        if (g_shield_timer > 0u && ((g_shield_timer & 1u) != 0u)) {
            rcS.left = 160; rcS.top = 48; rcS.right = 192; rcS.bottom = 80;
            VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
        }
    }

    /* 5. Player bolts */
    for (i = 0u; i < MAX_PBOLTS; i++) {
        if (!g_pbolts[i].active) continue;
        rcS.left = 144; rcS.top = 0; rcS.right = 160; rcS.bottom = 16;
        rcD.left = g_pbolts[i].x >> 8; rcD.top = g_pbolts[i].y >> 8;
        rcD.right = rcD.left + 16; rcD.bottom = rcD.top + 16;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 6. Enemy bullets */
    for (i = 0u; i < MAX_EBULLETS; i++) {
        int32_t sx;
        if (!g_ebullets[i].active) continue;
        sx = (g_ebullets[i].kind == 1u) ? 160 : 176;
        rcS.left = sx; rcS.top = 0; rcS.right = sx + 16; rcS.bottom = 16;
        rcD.left = g_ebullets[i].x >> 8; rcD.top = g_ebullets[i].y >> 8;
        rcD.right = rcD.left + 16; rcD.bottom = rcD.top + 16;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 7. Explosions & sparks */
    for (i = 0u; i < MAX_EXPS; i++) {
        if (!g_exps[i].active) continue;
        rcS.left = (int32_t)g_exps[i].frame * 32; rcS.top = 48;
        rcS.right = rcS.left + 32; rcS.bottom = 80;
        rcD.left = g_exps[i].x; rcD.top = g_exps[i].y;
        rcD.right = rcD.left + 32; rcD.bottom = rcD.top + 32;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }
    for (i = 0u; i < MAX_SPARKS; i++) {
        if (!g_sparks[i].life) continue;
        rcS.left = 144; rcS.top = 48; rcS.right = 160; rcS.bottom = 64;
        rcD.left = g_sparks[i].x >> 8; rcD.top = g_sparks[i].y >> 8;
        rcD.right = rcD.left + 16; rcD.bottom = rcD.top + 16;
        VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pSheet, &rcS, DDBLT_KEYSRC, HX_NULL);
    }

    /* 8. Top HUD strip */
    rcD.left = 0; rcD.top = 0; rcD.right = (int32_t)SCR_W; rcD.bottom = (int32_t)HUD_H;
    VTBL(pTarget, DDS_VTBL)->Blt(pTarget, &rcD, pHud, HX_NULL, 0u, HX_NULL);
}

/* --------------------------------------------------------------------------
 * Entry Point (Single Fixed Mode Per Run — Zero Mid-Run INT 10h)
 * -------------------------------------------------------------------------- */

HX_STDCALL HX_NO_SSE uint32_t main(void) {
    const char *cmd = GetCommandLineA();
    char tok[128], log_name[64], midi_path[64];
    uint32_t req_mode = MODE_NV11;
    uint32_t duration_sec = 20u;
    uint32_t sprites = 300u;
    uint32_t is_play = 0u, is_smoke = 0u;
    const char *env_val, *mode_label, *bgm_label;

    void *pDD7 = HX_NULL, *pPrim = HX_NULL, *pBack = HX_NULL;
    void *pBg = HX_NULL, *pSheet = HX_NULL, *pSysBuf = HX_NULL, *pHud = HX_NULL;
    S_DDSURFACEDESC ddsd;
    S_DDSCAPS caps;
    S_DDCOLORKEY ck;
    HX_NV11_STATS st0, st1;
    uint32_t use_vram_hw, mem_caps;

    uint32_t frame = 0u, timing_n = 0u, dropped_22ms = 0u;
    uint32_t sum_ai = 0u, sum_render = 0u, sum_flip = 0u, max_frame_us = 0u;
    uint32_t settle_ms = 2500u;
    uint64_t t_mode_set, t_run0, t_prev, t_now;
    char hud1[96], hud2[96];

    copy_cstr(log_name, "M3CLOG.TXT", sizeof(log_name));
    copy_cstr(midi_path, "MT32DEMO.MID", sizeof(midi_path));

    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_qpf.QuadPart = 0;
    QueryPerformanceFrequency(&g_qpf);

    /* Parse CLI arguments */
    (void)next_arg(&cmd, tok, sizeof(tok)); /* skip argv[0] */
    while (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) {
        if (str_ieq(tok, "--mode")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) {
                if (str_ieq(tok, "386")) req_mode = MODE_386;
                else if (str_ieq(tok, "sse") || str_ieq(tok, "vesa") || str_ieq(tok, "mmx")) req_mode = MODE_SSE;
                else if (str_ieq(tok, "nv11") || str_ieq(tok, "hw")) req_mode = MODE_NV11;
            }
        } else if (str_ieq(tok, "--bgm")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) {
                if (str_ieq(tok, "pcm")) g_bgm_mode = BGM_PCM;
                else if (str_ieq(tok, "midi")) g_bgm_mode = BGM_MIDI;
                else if (str_ieq(tok, "off") || str_ieq(tok, "none")) g_bgm_mode = BGM_OFF;
            }
        } else if (str_ieq(tok, "--midi")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) copy_cstr(midi_path, tok, sizeof(midi_path));
        } else if (str_ieq(tok, "--sprites")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) {
                sprites = parse_u32(tok);
                if (sprites < 60u) sprites = 60u;
                if (sprites > 1000u) sprites = 1000u;
            }
        } else if (str_ieq(tok, "--sec")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) {
                duration_sec = parse_u32(tok);
                if (duration_sec < 1u) duration_sec = 1u;
                if (duration_sec > 600u) duration_sec = 600u;
            }
        } else if (str_ieq(tok, "--settle")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) {
                settle_ms = parse_u32(tok);
                if (settle_ms > 10000u) settle_ms = 10000u;
            }
        } else if (str_ieq(tok, "--log")) {
            if (next_arg(&cmd, tok, sizeof(tok)) != HX_NULL) copy_cstr(log_name, tok, sizeof(log_name));
        } else if (str_ieq(tok, "--play")) {
            is_play = 1u;
        } else if (str_ieq(tok, "--smoke")) {
            is_smoke = 1u;
        }
    }

    if (is_smoke) {
        req_mode = MODE_SSE;
        g_bgm_mode = BGM_PCM;
        sprites = 100u;
        duration_sec = 2u;
        settle_ms = 0u;
    }

    env_val = (req_mode == MODE_386) ? "386" : ((req_mode == MODE_SSE) ? "vesa" : "nv11");
    mode_label = (req_mode == MODE_386) ? "SYS-386" : ((req_mode == MODE_SSE) ? "SYS-SSE" : "NV11-HW");
    bgm_label = (g_bgm_mode == BGM_PCM) ? "PCM" : ((g_bgm_mode == BGM_MIDI) ? "MIDI" : "OFF");

    g_hLog = CreateFileA(log_name, GENERIC_WRITE, 0u, HX_NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    log_str("=== HX-DOS-X PHASE 3C SHMUP2D 640x480x16 START ===\r\n");
    log_str("REQ_MODE="); log_str(mode_label);
    log_str(" BGM="); log_str(bgm_label);
    log_str(" SPRITES="); log_u32(sprites);
    log_str(" RUN="); log_str(is_smoke ? "SMOKE" : (is_play ? "PLAY" : "SOAK"));
    log_str(" QPF="); log_u32((uint32_t)g_qpf.LowPart); log_str("\r\n");

    SetEnvironmentVariableA("HX_VIDEO", env_val);
    if (DirectDrawCreateEx(HX_NULL, &pDD7, &kIID_IDirectDraw7, HX_NULL) != DD_OK || !pDD7) {
        log_str("FAIL=DirectDrawCreateEx\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    if (VTBL(pDD7, DD7_VTBL)->SetCooperativeLevel(pDD7, HX_NULL, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN) != DD_OK ||
        VTBL(pDD7, DD7_VTBL)->SetDisplayMode2(pDD7, SCR_W, SCR_H, 16u, 0u, 0u) != DD_OK) {
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        log_str("FAIL=SetDisplayMode2\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    t_mode_set = qpc_now();

    zero_bytes(&st0, sizeof(st0));
    VTBL(pDD7, DD7_VTBL)->GetDeviceIdentifier(pDD7, &st0, HX_DDID_NV11_STATS_FLAG);
    use_vram_hw = (req_mode == MODE_NV11 && st0.active) ? 1u : 0u;
    if (req_mode == MODE_NV11 && !st0.active) {
        mode_label = "SYS-SSE(FB)";
    }
    mem_caps = use_vram_hw ? DDSCAPS_VIDEOMEMORY : DDSCAPS_SYSTEMMEMORY;

    zero_bytes(&ddsd, sizeof(ddsd));
    ddsd.dwSize = sizeof(ddsd);
    ddsd.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
    ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    ddsd.dwBackBufferCount = 1u;
    if (VTBL(pDD7, DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pPrim, HX_NULL) != DD_OK || !pPrim) {
        VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        log_str("FAIL=CreatePrimary\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    caps.dwCaps = DDSCAPS_BACKBUFFER;
    VTBL(pPrim, DDS_VTBL)->GetAttachedSurface(pPrim, &caps, &pBack);
    pBg    = create_surf16(pDD7, SCR_W, BG_H, mem_caps);
    pSheet = create_surf16(pDD7, SHEET_W, SHEET_H, mem_caps);
    pHud   = create_surf16(pDD7, SCR_W, HUD_H, DDSCAPS_SYSTEMMEMORY);
    if (!use_vram_hw) pSysBuf = create_surf16(pDD7, SCR_W, SCR_H, DDSCAPS_SYSTEMMEMORY);

    if (!pBack || !pBg || !pSheet || !pHud || (!use_vram_hw && !pSysBuf)) {
        if (pSysBuf) VTBL(pSysBuf, DDS_VTBL)->Release(pSysBuf);
        if (pHud)    VTBL(pHud, DDS_VTBL)->Release(pHud);
        if (pSheet)  VTBL(pSheet, DDS_VTBL)->Release(pSheet);
        if (pBg)     VTBL(pBg, DDS_VTBL)->Release(pBg);
        if (pBack)   VTBL(pBack, DDS_VTBL)->Release(pBack);
        VTBL(pPrim, DDS_VTBL)->Release(pPrim);
        VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
        VTBL(pDD7, DD7_VTBL)->Release(pDD7);
        log_str("FAIL=CreateSurfaces\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    generate_background(pBg);
    generate_sprites(pSheet);
    ck.lo = CKEY_MAG; ck.hi = CKEY_MAG;
    VTBL(pSheet, DDS_VTBL)->SetColorKey(pSheet, DDCKEY_SRCBLT, &ck);
    init_scene(sprites);

    /* Present frame 0 immediately so the monitor locks VGA sync during silent audio setup */
    draw_hud_strip(pHud, "HX-DOS-X 3C FIXED 640X480X16", "SYNCING DISPLAY / LOADING AUDIO...");
    if (use_vram_hw) {
        render_scene(pBack, pBg, pSheet, pHud, 0u);
        zero_bytes(&ddsd, sizeof(ddsd)); ddsd.dwSize = sizeof(ddsd);
        VTBL(pBack, DDS_VTBL)->Lock(pBack, HX_NULL, &ddsd, 0u, HX_NULL);
        VTBL(pBack, DDS_VTBL)->Unlock(pBack, HX_NULL);
    } else {
        render_scene(pSysBuf, pBg, pSheet, pHud, 0u);
        VTBL(pBack, DDS_VTBL)->Blt(pBack, HX_NULL, pSysBuf, HX_NULL, 0u, HX_NULL);
    }
    VTBL(pPrim, DDS_VTBL)->Flip(pPrim, HX_NULL, DDFLIP_WAIT);

    /* Prepare audio silently (synthesizes PCM buffers or pre-loads MIDI .PAT into GF1 DRAM) */
    init_audio(midi_path);
    log_str("AUDIO_OK="); log_u32(g_audio_ok);
    log_str(" MIDI_OK="); log_u32(g_midi_ok);
    log_str(" ACTIVE_MODE="); log_str(mode_label);
    log_str(" SETTLE_MS="); log_u32(settle_ms);
    log_str(" PRELOAD_MS="); log_u32(g_midi_preload_ms); log_str("\r\n");

    /* Wait out remaining display-sync settle window in silence before starting audio + gameplay */
    while (!g_key_esc && settle_ms > 0u &&
           qpc_to_us(qpc_now() - t_mode_set) < settle_ms * 1000u) {
        poll_input();
        Sleep(10u);
    }

    draw_hud_strip(pHud, "HX-DOS-X 3C FIXED 640X480X16", "STARTING...");
    if (!g_key_esc) {
        start_audio_playback();
    }

    t_run0 = qpc_now();
    t_prev = t_run0;
    for (;;) {
        uint64_t ta0, ta1, tr0, tr1, tf0, tf1;
        uint32_t dt_us, ai_us, r_us, f_us, fr_us;

        if (is_smoke && frame >= 15u) break;
        if (!is_play && !is_smoke) {
            if (qpc_to_us(qpc_now() - t_run0) >= duration_sec * 1000000u) break;
        }
        if (g_key_esc) break;

        t_now = qpc_now();
        dt_us = qpc_to_us(t_now - t_prev);
        t_prev = t_now;

        ta0 = qpc_now();
        poll_input();
        if (g_key_mute_req) {
            g_key_mute_req = 0u;
            g_bgm_muted ^= 1u;
            if (g_pBgmBuf) VTBL(g_pBgmBuf, DSB_VTBL)->SetVolume(g_pBgmBuf, g_bgm_muted ? -10000 : BGM_VOL_MB);
            if (g_bgm_muted && g_hmo) (void)midiOutReset(g_hmo);
        }
        if (g_key_load_delta != 0) {
            int32_t ns = (int32_t)g_target_sprites + g_key_load_delta;
            g_key_load_delta = 0;
            if (ns < 60) ns = 60;
            if (ns > 1000) ns = 1000;
            init_scene((uint32_t)ns);
        }
        step_scene(frame, is_play);
        if (g_bgm_mode == BGM_MIDI) step_midi_bgm(dt_us);
        sample_audio_health();
        ta1 = qpc_now();

        tr0 = qpc_now();
        if (use_vram_hw) {
            render_scene(pBack, pBg, pSheet, pHud, frame);
            zero_bytes(&ddsd, sizeof(ddsd)); ddsd.dwSize = sizeof(ddsd);
            VTBL(pBack, DDS_VTBL)->Lock(pBack, HX_NULL, &ddsd, 0u, HX_NULL);
            VTBL(pBack, DDS_VTBL)->Unlock(pBack, HX_NULL);
        } else {
            render_scene(pSysBuf, pBg, pSheet, pHud, frame);
            VTBL(pBack, DDS_VTBL)->Blt(pBack, HX_NULL, pSysBuf, HX_NULL, 0u, HX_NULL);
        }
        tr1 = qpc_now();

        if ((frame & 7u) == 7u) {
            uint32_t avg_r = (frame > 0u) ? (sum_render / frame) : 0u;
            char *p = append_str(hud1, "3C [");
            p = append_str(p, mode_label); p = append_str(p, " "); p = append_str(p, bgm_label);
            p = append_str(p, "] SPR="); p = append_u32(p, g_target_sprites);
            p = append_str(p, " SC="); p = append_u32(p, g_score);
            p = append_str(p, " R="); p = append_u32(p, avg_r / 1000u); p = append_str(p, ".");
            p = append_u32(p, (avg_r % 1000u) / 100u); p = append_str(p, "MS");

            if (is_play) {
                p = append_str(hud2, "WASD/ARW:MOVE SPC:FIRE B:BOMB M:MUTE +/-:LOAD ESC:QUIT");
            } else {
                p = append_str(hud2, "AUTO SOAK  K="); p = append_u32(p, g_kills);
                p = append_str(p, " VOX="); p = append_u32(p, g_peak_voices);
                p = append_str(p, " DROP="); p = append_u32(p, dropped_22ms);
            }
            draw_hud_strip(pHud, hud1, hud2);
        }

        tf0 = qpc_now();
        VTBL(pPrim, DDS_VTBL)->Flip(pPrim, HX_NULL, DDFLIP_WAIT);
        Sleep(0u);
        tf1 = qpc_now();

        ai_us = qpc_to_us(ta1 - ta0);
        r_us  = qpc_to_us(tr1 - tr0);
        f_us  = qpc_to_us(tf1 - tf0);
        fr_us = ai_us + r_us + f_us;
        sum_ai += ai_us;
        sum_render += r_us;
        sum_flip += f_us;
        if (fr_us > max_frame_us) max_frame_us = fr_us;
        if (frame >= 4u && fr_us > 22000u) dropped_22ms++;
        if (timing_n < MAX_TIMING_N) {
            g_render_us[timing_n] = r_us;
            g_ai_us[timing_n] = ai_us;
            timing_n++;
        }
        frame++;
    }
    t_now = qpc_now();

    zero_bytes(&st1, sizeof(st1));
    VTBL(pDD7, DD7_VTBL)->GetDeviceIdentifier(pDD7, &st1, HX_DDID_NV11_STATS_FLAG);

    /* Teardown audio & restore display mode ONCE */
    shutdown_audio();
    if (pSysBuf) VTBL(pSysBuf, DDS_VTBL)->Release(pSysBuf);
    if (pHud)    VTBL(pHud, DDS_VTBL)->Release(pHud);
    if (pSheet)  VTBL(pSheet, DDS_VTBL)->Release(pSheet);
    if (pBg)     VTBL(pBg, DDS_VTBL)->Release(pBg);
    if (pBack)   VTBL(pBack, DDS_VTBL)->Release(pBack);
    VTBL(pPrim, DDS_VTBL)->Release(pPrim);
    VTBL(pDD7, DD7_VTBL)->RestoreDisplayMode(pDD7);
    VTBL(pDD7, DD7_VTBL)->Release(pDD7);
    SetEnvironmentVariableA("HX_VIDEO", HX_NULL);

    /* Report quantitative A/V stability metrics */
    if (frame > 0u) {
        uint32_t total_us = qpc_to_us(t_now - t_run0);
        uint32_t fps_x10  = (total_us > 0u) ? hx_udiv64_32((uint64_t)frame * 10000000ULL, total_us) : 0u;
        uint32_t avg_ai   = sum_ai / frame;
        uint32_t avg_r    = sum_render / frame;
        uint32_t avg_f    = sum_flip / frame;
        uint32_t p99_idx  = (timing_n > 1u) ? ((timing_n * 99u) / 100u) : 0u;
        uint32_t hz_est   = 0u;
        if (p99_idx >= timing_n) p99_idx = timing_n - 1u;
        if (timing_n > 0u) {
            sort_u32(g_render_us, timing_n);
            sort_u32(g_ai_us, timing_n);
        }
        if (g_bgm_mode == BGM_PCM && total_us > 0u) {
            uint64_t frames_played = g_bgm_total_bytes >> 2;
            hz_est = hx_udiv64_32(frames_played * 1000000ULL, total_us);
        }

        log_str("FRAMES="); log_u32(frame);
        log_str(" TOTAL_MS="); log_u32(total_us / 1000u);
        log_str(" AVG_FPS="); log_u32(fps_x10 / 10u); log_str("."); log_u32(fps_x10 % 10u);
        log_str(" DROPPED_22MS="); log_u32(dropped_22ms);
        log_str(" MAX_FRAME_US="); log_u32(max_frame_us); log_str("\r\n");

        log_str("AVG_AI_INP_US="); log_u32(avg_ai);
        log_str(" P99_AI_INP_US="); log_u32(timing_n ? g_ai_us[p99_idx] : 0u);
        log_str(" AVG_RENDER_US="); log_u32(avg_r);
        log_str(" P99_RENDER_US="); log_u32(timing_n ? g_render_us[p99_idx] : 0u);
        log_str(" AVG_FLIP_US="); log_u32(avg_f); log_str("\r\n");

        log_str("SFX_SHOTS="); log_u32(g_sfx_shots);
        log_str(" SFX_HITS="); log_u32(g_sfx_hits);
        log_str(" SFX_EXPS="); log_u32(g_sfx_exps);
        log_str(" PEAK_VOICES="); log_u32(g_peak_voices);
        log_str(" KILLS="); log_u32(g_kills);
        log_str(" SCORE="); log_u32(g_score); log_str("\r\n");

        log_str("AUDIO_HZ_EST="); log_u32(hz_est);
        log_str(" BGM_BYTES="); log_u32((uint32_t)g_bgm_total_bytes);
        log_str(" MIDI_EVENTS="); log_u32(g_midi_events);
        log_str(" NV11_CK_OPS="); log_u32(st1.hw_ck_blit_ops - st0.hw_ck_blit_ops);
        log_str(" FAULT="); log_u32(st1.faulted); log_str("\r\n");
    }

    if (is_smoke) {
        log_str("SHMUP2D_SMOKE=PASS\r\n");
    } else {
        log_str((st1.faulted == 0u) ? "SHMUP3C_RESULT=PASS\r\n" : "SHMUP3C_RESULT=FAIL\r\n");
    }
    log_str("=== HX-DOS-X PHASE 3C SHMUP2D DONE ===\r\n");
    if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
    ExitProcess(st1.faulted ? 1u : 0u);
}
