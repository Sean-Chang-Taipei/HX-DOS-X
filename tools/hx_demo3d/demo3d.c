/*
 * HX-DOS-X Milestone 4 Phase 4D: DEMO3D.EXE
 * Fixed-Mode Direct3D 7 + GUS 44.1 kHz PCM/MIDI 3D Integration & Stability Gate
 *
 * Fuses 4 classic DirectX 7 SDK techniques in one clean-room freestanding app:
 *   1. lights    : 16x16 lit floor mesh (512 tris) + moonlight + 2 orbiting point lights
 *   2. mtexture  : 2-stage MODULATE (tiled stone grid x arena lightmap) on floor & monolith
 *   3. boids     : 16 autonomous 3D delta-wing craft flocking around Z-occluding pillars
 *   4. fireworks : 3D rockets & additive alpha-blended billboard glow particles + stereo SFX
 *
 * CLI usage (single fixed mode per run - zero mid-run INT 10h mode switches):
 *   DEMO3D.EXE [--dev nv11|v2|sw] [--res 640|800|1024]
 *              [--bgm pcm|midi|off] [--midi <path>]
 *              [--sec <N>] [--settle <ms>] [--novsync] [--smoke] [--log <file>]
 *
 * Controls:
 *   A/D or Left/Right : orbit camera yaw
 *   W/S or Up/Down    : adjust camera height
 *   Space             : launch firework burst immediately (+ stereo SFX)
 *   M                 : toggle BGM mute
 *   ESC               : clean exit to DOS
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero CRT, zero libgcc, zero libm, zero SSE2.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/dsound_mix.h"
#define HX_GUID_T_DEFINED 1
#include "hxdosx/d3d7_abi.h"

/* --------------------------------------------------------------------------
 * Win32 / DirectDraw / DirectSound Constants & Imports
 * -------------------------------------------------------------------------- */
#define STD_INPUT_HANDLE       ((uint32_t)-10)
#define STD_OUTPUT_HANDLE      ((uint32_t)-11)
#define INVALID_HANDLE_VALUE   ((void *)(uintptr_t)-1)
#define GENERIC_READ           0x80000000u
#define GENERIC_WRITE          0x40000000u
#define FILE_SHARE_READ        0x00000001u
#define CREATE_ALWAYS          2u
#define OPEN_EXISTING          3u
#define FILE_ATTRIBUTE_NORMAL  0x00000080u

#define MEM_COMMIT             0x00001000u
#define MEM_RESERVE            0x00002000u
#define MEM_RELEASE            0x00008000u
#define PAGE_READWRITE         0x00000004u

#define KEY_EVENT              0x0001u
#define VK_ESCAPE              0x1Bu
#define VK_SPACE               0x20u
#define VK_LEFT                0x25u
#define VK_UP                  0x26u
#define VK_RIGHT               0x27u
#define VK_DOWN                0x28u

#define AUDIO_RATE             44100u
#define BGM_FRAMES             352800u                  /* 8.0 s loop @ 44.1 kHz */
#define BGM_BYTES              (BGM_FRAMES * 4u)
#define BGM_VOL_MB             (-600)                   /* -6 dB headroom below SFX */
#define MIDI_CC7_HEADROOM      68u

#define SFX_LAUNCH_FRAMES      11025u                   /* 0.25 s whistle */
#define SFX_EXP_FRAMES         24255u                   /* 0.55 s boom/crackle */
#define SFX_LAUNCH_VOICES      4u
#define SFX_EXP_VOICES         4u

#define DEV_NV11               1u
#define DEV_V2                 2u
#define DEV_SW                 3u

#define BGM_OFF                0u
#define BGM_PCM                1u
#define BGM_MIDI               2u

#define MAX_MIDI_TRACKS        32u
#define MIDI_SYSEX_MAX         256u

#define PI_F                   3.14159265f
#define TWO_PI_F               6.28318531f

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
extern HX_BOOL  HX_STDCALL FlushFileBuffers(void *hFile);
extern uint32_t HX_STDCALL GetFileSize(void *hFile, uint32_t *lpHigh);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObj);
extern void *   HX_STDCALL VirtualAlloc(void *addr, uint32_t sz, uint32_t type, uint32_t prot);
extern HX_BOOL  HX_STDCALL VirtualFree(void *addr, uint32_t sz, uint32_t type);
extern HX_BOOL  HX_STDCALL SetEnvironmentVariableA(const char *name, const char *val);
extern HX_BOOL  HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *lpFreq);
extern HX_BOOL  HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *lpCount);
extern void     HX_STDCALL Sleep(uint32_t dwMilliseconds);
extern void     HX_STDCALL ExitProcess(uint32_t uExitCode) __attribute__((noreturn));

extern uint32_t HX_STDCALL DirectDrawCreateEx(const hx_guid_t *lpGUID, void **lplpDD,
                                              const hx_guid_t *iid, void *pUnk);
extern uint32_t HX_STDCALL DirectSoundCreate(const hx_guid_t *pGuid, void **ppDS, void *pUnk);

extern uint32_t HX_STDCALL midiOutGetNumDevs(void);
extern uint32_t HX_STDCALL midiOutOpen(void **phmo, uint32_t id, uint32_t cb, uint32_t inst, uint32_t fl);
extern uint32_t HX_STDCALL midiOutShortMsg(void *hmo, uint32_t msg);
extern uint32_t HX_STDCALL midiOutPrepareHeader(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutLongMsg(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutUnprepareHeader(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutReset(void *hmo);
extern uint32_t HX_STDCALL midiOutClose(void *hmo);

/* Minimal DirectDraw7 & DirectSound7 COM vtables */
typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *Compact)(void *);
    uint32_t (HX_STDCALL *CreateClipper)(void *, uint32_t, void **, void *);
    uint32_t (HX_STDCALL *CreatePalette)(void *, uint32_t, void *, void **, void *);
    uint32_t (HX_STDCALL *CreateSurface)(void *, HX_DDSURFACEDESC2 *, void **, void *);
    uint32_t (HX_STDCALL *DuplicateSurface)(void *, void *, void **);
    uint32_t (HX_STDCALL *EnumDisplayModes)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *EnumSurfaces)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *FlipToGDISurface)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, void *, void *);
    uint32_t (HX_STDCALL *GetDisplayMode)(void *, HX_DDSURFACEDESC2 *);
    uint32_t (HX_STDCALL *GetFourCCCodes)(void *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetGDISurface)(void *, void **);
    uint32_t (HX_STDCALL *GetMonitorFrequency)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetScanLine)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetVerticalBlankStatus)(void *, int32_t *);
    uint32_t (HX_STDCALL *Initialize)(void *, const hx_guid_t *);
    uint32_t (HX_STDCALL *RestoreDisplayMode)(void *);
    uint32_t (HX_STDCALL *SetCooperativeLevel)(void *, void *, uint32_t);
    uint32_t (HX_STDCALL *SetDisplayMode)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *WaitForVerticalBlank)(void *, uint32_t, void *);
} D3D_DD7_VTBL;

typedef struct { const D3D_DD7_VTBL *lpVtbl; } D3D_DD7;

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
 * Vertex Formats
 * -------------------------------------------------------------------------- */
#define FVF_MT2   (HX_D3DFVF_XYZ | HX_D3DFVF_NORMAL | HX_D3DFVF_TEX2)
#define FVF_PART  (HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE | HX_D3DFVF_TEX1)

typedef struct {
    float x, y, z;
    float nx, ny, nz;
    float u0, v0;
    float u1, v1;
} MT_VERT;

typedef struct {
    float    x, y, z;
    uint32_t col;
    float    u, v;
} PART_VERT;

/* --------------------------------------------------------------------------
 * Globals
 * -------------------------------------------------------------------------- */
static void    *g_hIn = HX_NULL;
static void    *g_hOut = HX_NULL;
static void    *g_hLog = INVALID_HANDLE_VALUE;
static uint64_t g_qpf = 1193180u;
static uint32_t g_qpf_us = 1u;

static uint32_t g_dev_mode = DEV_NV11;
static uint32_t g_res_w = 640u, g_res_h = 480u, g_res_bpp = 16u;
static uint32_t g_bgm_mode = BGM_PCM;
static uint32_t g_run_sec = 20u;
static uint32_t g_settle_ms = 3000u;
static uint32_t g_use_vsync = 1u;
static uint32_t g_smoke = 0u;
static const char *g_midi_path = HX_NULL;
static const char *g_log_path = HX_NULL;
static char     g_log_buf[64];
static char     g_midi_buf_path[128];

/* Input state */
static uint32_t g_key_esc = 0u;
static uint32_t g_key_left = 0u, g_key_right = 0u;
static uint32_t g_key_up = 0u, g_key_down = 0u;
static uint32_t g_key_space_req = 0u;
static uint32_t g_key_mute_req = 0u;

/* Audio state */
static void    *g_pDS = HX_NULL;
static void    *g_pBgmBuf = HX_NULL;
static void    *g_pLaunchPool[SFX_LAUNCH_VOICES];
static void    *g_pExpPool[SFX_EXP_VOICES];
static uint32_t g_idx_launch = 0u, g_idx_exp = 0u;
static uint32_t g_audio_ok = 0u;
static uint32_t g_bgm_muted = 0u;
static uint32_t g_bgm_prev_pos = 0u;
static uint64_t g_bgm_total_bytes = 0u;
static uint32_t g_sfx_launches = 0u, g_sfx_exps = 0u;

/* MIDI state (SMF file or built-in procedural sequencer) */
typedef struct {
    const uint8_t *start;
    const uint8_t *cur;
    const uint8_t *end;
    uint64_t       next_tick;
    uint8_t        run_status;
    uint8_t        done;
} SMF_TRACK;

static void     *g_hmo = HX_NULL;
static uint8_t  *g_midi_data = HX_NULL;
static uint32_t  g_midi_size = 0u;
static SMF_TRACK g_midi_trks[MAX_MIDI_TRACKS];
static uint32_t  g_midi_ntrks = 0u;
static uint32_t  g_midi_ppqn = 480u;
static uint32_t  g_midi_tempo_us = 500000u;
static uint64_t  g_midi_cur_tick = 0u;
static uint64_t  g_midi_acc_us = 0u;
static uint32_t  g_midi_smf_ok = 0u;
static uint32_t  g_midi_events = 0u;
static uint32_t  g_midi_proc_step = 0u;
static uint32_t  g_midi_proc_acc_us = 0u;
static uint8_t   g_sysex[MIDI_SYSEX_MAX];

/* RNG */
static uint32_t g_rng = 0x517CC1B7u;

/* --------------------------------------------------------------------------
 * Freestanding Memory / String / Log Helpers
 * -------------------------------------------------------------------------- */
void *memcpy(void *dst, const void *src, size_t n) {
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    for (size_t i = 0u; i < n; i++) d[i] = s[i];
    return dst;
}

static void zero_mem(void *p, uint32_t n) {
    volatile uint8_t *d = (volatile uint8_t *)p;
    for (uint32_t i = 0u; i < n; i++) d[i] = 0u;
}

static uint32_t str_len(const char *s) {
    uint32_t n = 0u;
    while (s[n]) n++;
    return n;
}

static char to_lower_c(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static uint32_t str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (to_lower_c(*a) != to_lower_c(*b)) return 0u;
        a++; b++;
    }
    return (*a == '\0' && *b == '\0') ? 1u : 0u;
}

static void log_str(const char *s) {
    uint32_t len = str_len(s), w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, len, &w, HX_NULL);
    if (g_hLog != INVALID_HANDLE_VALUE) {
        WriteFile(g_hLog, s, len, &w, HX_NULL);
        for (uint32_t i = 0u; i < len; i++) {
            if (s[i] == '\n') {
                FlushFileBuffers(g_hLog);
                break;
            }
        }
    }
}

static void log_u32(uint32_t v) {
    char buf[16], rev[16];
    int i = 0, r = 0;
    if (v == 0u) buf[i++] = '0';
    else {
        while (v != 0u) {
            uint32_t q = v / 10u;
            rev[r++] = (char)('0' + (v - q * 10u));
            v = q;
        }
        while (r > 0) buf[i++] = rev[--r];
    }
    buf[i] = '\0';
    log_str(buf);
}

static void log_hex8(uint32_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char buf[11];
    buf[0] = '0'; buf[1] = 'x';
    for (int i = 0; i < 8; i++) buf[2 + i] = hx[(v >> (28 - i * 4)) & 0xFu];
    buf[10] = '\0';
    log_str(buf);
}

static uint32_t rng_next(void) {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x;
}

static float rng_f01(void) {
    return (float)(rng_next() & 0xFFFFu) * (1.0f / 65535.0f);
}

static uint64_t qpc_now(void) {
    HX_LARGE_INTEGER c;
    c.QuadPart = 0;
    QueryPerformanceCounter(&c);
    return (uint64_t)c.QuadPart;
}

static uint32_t qpc_to_us(uint64_t dt) {
    return (uint32_t)hx_udiv64_32(dt, g_qpf_us);
}

static int16_t clamp_i16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

static float clampf(float x, float lo, float hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

/* --------------------------------------------------------------------------
 * Freestanding Scalar Math (Zero libm, Zero SSE2)
 * -------------------------------------------------------------------------- */
HX_NO_SSE static float d3d_sqrtf(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x;
    __asm__ volatile("fsqrt" : "+t"(r));
    return r;
}

static float d3d_sinf(float x) {
    while (x > PI_F)  x -= TWO_PI_F;
    while (x < -PI_F) x += TWO_PI_F;
    if (x >  1.57079633f) x =  PI_F - x;
    if (x < -1.57079633f) x = -PI_F - x;
    float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.00833333f + x2 * (-0.00019841f))));
}

static float d3d_cosf(float x) {
    return d3d_sinf(x + 1.57079633f);
}

static int32_t q14_sin(uint32_t phase16) {
    float a = (float)(phase16 & 0xFFFFu) * (TWO_PI_F / 65536.0f);
    return (int32_t)(d3d_sinf(a) * 16384.0f);
}

/* --------------------------------------------------------------------------
 * Matrix & Vector Helpers
 * -------------------------------------------------------------------------- */
typedef struct { float x, y, z; } VEC3;

static float vec3_len(VEC3 v) {
    return d3d_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

static VEC3 vec3_norm(VEC3 v) {
    float l = vec3_len(v);
    if (l > 1e-5f) {
        float inv = 1.0f / l;
        v.x *= inv; v.y *= inv; v.z *= inv;
    }
    return v;
}

static VEC3 vec3_cross(VEC3 a, VEC3 b) {
    VEC3 r = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
    return r;
}

static float vec3_dot(VEC3 a, VEC3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static void mat_ident(HX_D3DMATRIX *m) {
    zero_mem(m, sizeof(*m));
    m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
}

static void mat_mul(HX_D3DMATRIX *out, const HX_D3DMATRIX *a, const HX_D3DMATRIX *b) {
    const float *pa = &a->_11;
    const float *pb = &b->_11;
    HX_D3DMATRIX r;
    float *pr = &r._11;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            pr[i * 4 + j] = pa[i * 4 + 0] * pb[0 * 4 + j] + pa[i * 4 + 1] * pb[1 * 4 + j] +
                            pa[i * 4 + 2] * pb[2 * 4 + j] + pa[i * 4 + 3] * pb[3 * 4 + j];
        }
    }
    *out = r;
}

static void mat_scale(HX_D3DMATRIX *m, float sx, float sy, float sz) {
    mat_ident(m);
    m->_11 = sx; m->_22 = sy; m->_33 = sz;
}

static void mat_trans(HX_D3DMATRIX *m, float tx, float ty, float tz) {
    mat_ident(m);
    m->_41 = tx; m->_42 = ty; m->_43 = tz;
}

static void mat_rot_x(HX_D3DMATRIX *m, float a) {
    float c = d3d_cosf(a), s = d3d_sinf(a);
    mat_ident(m);
    m->_22 = c;  m->_23 = s;
    m->_32 = -s; m->_33 = c;
}

static void mat_rot_y(HX_D3DMATRIX *m, float a) {
    float c = d3d_cosf(a), s = d3d_sinf(a);
    mat_ident(m);
    m->_11 = c; m->_13 = -s;
    m->_31 = s; m->_33 = c;
}

static void mat_lookat_lh(HX_D3DMATRIX *m, VEC3 eye, VEC3 at, VEC3 up) {
    VEC3 z = { at.x - eye.x, at.y - eye.y, at.z - eye.z };
    z = vec3_norm(z);
    VEC3 x = vec3_norm(vec3_cross(up, z));
    VEC3 y = vec3_cross(z, x);
    mat_ident(m);
    m->_11 = x.x; m->_21 = x.y; m->_31 = x.z;
    m->_12 = y.x; m->_22 = y.y; m->_32 = y.z;
    m->_13 = z.x; m->_23 = z.y; m->_33 = z.z;
    m->_41 = -vec3_dot(x, eye);
    m->_42 = -vec3_dot(y, eye);
    m->_43 = -vec3_dot(z, eye);
}

static void mat_persp_lh(HX_D3DMATRIX *m, float fov_scale, float aspect, float zn, float zf) {
    zero_mem(m, sizeof(*m));
    m->_11 = fov_scale / aspect;
    m->_22 = fov_scale;
    m->_33 = zf / (zf - zn);
    m->_34 = 1.0f;
    m->_43 = (-zn * zf) / (zf - zn);
}

/* --------------------------------------------------------------------------
 * CLI Parser
 * -------------------------------------------------------------------------- */
static uint32_t next_tok(const char **p, char *out, uint32_t cap) {
    const char *s = *p;
    uint32_t i = 0u, q = 0u;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '\0') { *p = s; out[0] = '\0'; return 0u; }
    if (*s == '"') { q = 1u; s++; }
    while (*s && (q ? (*s != '"') : (*s != ' ' && *s != '\t'))) {
        if (i + 1u < cap) out[i++] = *s;
        s++;
    }
    if (q && *s == '"') s++;
    out[i] = '\0';
    *p = s;
    return 1u;
}

static uint32_t parse_u32(const char *s, uint32_t def) {
    uint32_t v = 0u, any = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (uint32_t)(*s - '0');
        s++; any = 1u;
    }
    return any ? v : def;
}

static void copy_str(char *dst, const char *src, uint32_t cap) {
    uint32_t i = 0u;
    while (src[i] && i + 1u < cap) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void parse_cli(void) {
    const char *p = GetCommandLineA();
    char tok[128], val[128];
    if (!p) return;
    (void)next_tok(&p, tok, sizeof(tok)); /* skip exe name */
    while (next_tok(&p, tok, sizeof(tok))) {
        if (str_eq_ci(tok, "--dev") && next_tok(&p, val, sizeof(val))) {
            if (str_eq_ci(val, "v2") || str_eq_ci(val, "voodoo2")) g_dev_mode = DEV_V2;
            else if (str_eq_ci(val, "sw") || str_eq_ci(val, "rgb")) g_dev_mode = DEV_SW;
            else g_dev_mode = DEV_NV11;
        } else if (str_eq_ci(tok, "--res") && next_tok(&p, val, sizeof(val))) {
            uint32_t r = parse_u32(val, 640u);
            if (r >= 1024u) { g_res_w = 1024u; g_res_h = 768u; g_res_bpp = 32u; }
            else if (r >= 800u) { g_res_w = 800u; g_res_h = 600u; g_res_bpp = 16u; }
            else { g_res_w = 640u; g_res_h = 480u; g_res_bpp = 16u; }
        } else if (str_eq_ci(tok, "--bgm") && next_tok(&p, val, sizeof(val))) {
            if (str_eq_ci(val, "midi")) g_bgm_mode = BGM_MIDI;
            else if (str_eq_ci(val, "off")) g_bgm_mode = BGM_OFF;
            else g_bgm_mode = BGM_PCM;
        } else if (str_eq_ci(tok, "--midi") && next_tok(&p, val, sizeof(val))) {
            copy_str(g_midi_buf_path, val, sizeof(g_midi_buf_path));
            g_midi_path = g_midi_buf_path;
        } else if (str_eq_ci(tok, "--sec") && next_tok(&p, val, sizeof(val))) {
            g_run_sec = parse_u32(val, 20u);
        } else if (str_eq_ci(tok, "--settle") && next_tok(&p, val, sizeof(val))) {
            g_settle_ms = parse_u32(val, 3000u);
        } else if (str_eq_ci(tok, "--novsync")) {
            g_use_vsync = 0u;
        } else if (str_eq_ci(tok, "--smoke")) {
            g_smoke = 1u;
            g_run_sec = 3u;
            g_settle_ms = 0u;
        } else if (str_eq_ci(tok, "--log") && next_tok(&p, val, sizeof(val))) {
            copy_str(g_log_buf, val, sizeof(g_log_buf));
            g_log_path = g_log_buf;
        }
    }

    if (g_run_sec < 1u) g_run_sec = 1u;
    if (g_run_sec > 300u) g_run_sec = 300u;

    if (!g_log_path) {
        if (g_dev_mode == DEV_V2) {
            g_log_path = (g_res_w == 800u) ? "D3D_V280.TXT" : "D3D_V264.TXT";
        } else if (g_dev_mode == DEV_SW) {
            g_log_path = (g_res_w == 800u) ? "D3D_SW80.TXT" : "D3D_SW64.TXT";
        } else if (g_bgm_mode == BGM_MIDI) {
            g_log_path = "D3D_NVMD.TXT";
        } else if (g_res_w == 1024u) {
            g_log_path = "D3D_NV10.TXT";
        } else if (g_res_w == 800u) {
            g_log_path = "D3D_NV80.TXT";
        } else {
            g_log_path = "D3D_NV64.TXT";
        }
    }
}

/* --------------------------------------------------------------------------
 * Console Input Polling
 * -------------------------------------------------------------------------- */
static HX_NO_SSE void poll_input(void) {
    uint32_t cnt = 0u, rd = 0u;
    HX_INPUT_RECORD rec;
    if (!g_hIn) return;
    while (GetNumberOfConsoleInputEvents(g_hIn, &cnt) && cnt > 0u) {
        if (!ReadConsoleInputA(g_hIn, &rec, 1u, &rd) || rd == 0u) break;
        if (rec.EventType != KEY_EVENT) continue;
        uint32_t dn = rec.bKeyDown ? 1u : 0u;
        uint16_t vk = rec.wVirtualKeyCode;
        uint8_t  ch = rec.AsciiChar;
        if (vk == VK_ESCAPE && dn) g_key_esc = 1u;
        else if (vk == VK_LEFT  || ch == 'a' || ch == 'A') g_key_left = dn;
        else if (vk == VK_RIGHT || ch == 'd' || ch == 'D') g_key_right = dn;
        else if (vk == VK_UP    || ch == 'w' || ch == 'W') g_key_up = dn;
        else if (vk == VK_DOWN  || ch == 's' || ch == 'S') g_key_down = dn;
        else if (vk == VK_SPACE && dn) g_key_space_req = 1u;
        else if (dn && (ch == 'm' || ch == 'M')) g_key_mute_req = 1u;
    }
}

/* --------------------------------------------------------------------------
 * Audio Engine (DSOUND 44.1 kHz Stereo PCM + DuplicateSoundBuffer SFX + MIDI)
 * -------------------------------------------------------------------------- */
static HX_NO_SSE void *create_ds_buf(uint32_t frames, uint32_t flags) {
    HX_WAVEFORMATEX wfx;
    HX_DSBUFFERDESC dsbd;
    void *pBuf = HX_NULL;
    if (!g_pDS) return HX_NULL;
    zero_mem(&wfx, sizeof(wfx));
    wfx.wFormatTag      = 1u;
    wfx.nChannels       = 2u;
    wfx.nSamplesPerSec  = AUDIO_RATE;
    wfx.wBitsPerSample  = 16u;
    wfx.nBlockAlign     = 4u;
    wfx.nAvgBytesPerSec = AUDIO_RATE * 4u;
    zero_mem(&dsbd, sizeof(dsbd));
    dsbd.dwSize        = sizeof(dsbd);
    dsbd.dwFlags       = flags;
    dsbd.dwBufferBytes = frames * 4u;
    dsbd.lpwfxFormat   = &wfx;
    if (VTBL(g_pDS, DS_VTBL)->CreateSoundBuffer(g_pDS, &dsbd, &pBuf, HX_NULL) != 0u) return HX_NULL;
    return pBuf;
}

static HX_NO_SSE void synth_bgm_pcm(void *pBuf) {
    /* 120 BPM Am-F-C-G ethereal night-flight synth pad + arpeggio (8.0 s loop) */
    static const uint32_t bass_inc[4] = { 16358u, 12983u, 19453u, 14573u };
    static const uint32_t arp_inc[4][4] = {
        { 32716u, 38906u, 48996u, 65432u }, /* Am */
        { 25967u, 32716u, 38906u, 51934u }, /* F  */
        { 38906u, 48996u, 58270u, 77812u }, /* C  */
        { 29146u, 36722u, 43678u, 58292u }  /* G  */
    };
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u;
    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, BGM_BYTES, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) return;
    int16_t *out = (int16_t *)p1;
    uint32_t frames = l1 >> 2;
    uint32_t ph_b = 0u, ph_a = 0u, ph_p1 = 0u, ph_p2 = 0u;
    for (uint32_t i = 0u; i < frames; i++) {
        uint32_t bar = (i * 4u) / frames;
        uint32_t sub = ((i * 32u) / frames) & 3u;
        uint32_t step_pos = i % (frames / 32u);
        uint32_t step_len = frames / 32u;
        uint32_t env = ((step_len - step_pos) * 256u) / step_len;
        if (bar > 3u) bar = 3u;
        ph_b += bass_inc[bar];
        ph_a += arp_inc[bar][sub];
        ph_p1 += bass_inc[bar] * 2u;
        ph_p2 += arp_inc[bar][1];
        int32_t bass = (q14_sin(ph_b >> 8) * 8500) / 16384;
        int32_t arp  = (q14_sin(ph_a >> 8) * (int32_t)env * 7200) / (256 * 16384);
        int32_t padL = (q14_sin(ph_p1 >> 8) * 3800) / 16384;
        int32_t padR = (q14_sin(ph_p2 >> 8) * 3800) / 16384;
        out[i * 2u]      = clamp_i16(bass + arp + padL);
        out[i * 2u + 1u] = clamp_i16(bass + arp + padR);
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void synth_launch_sfx(void *pBuf) {
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, ph = 0u, lcg = 0x13579BDFu;
    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, SFX_LAUNCH_FRAMES * 4u, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) return;
    int16_t *out = (int16_t *)p1;
    uint32_t frames = l1 >> 2;
    for (uint32_t i = 0u; i < frames; i++) {
        uint32_t env = (i < frames / 4u) ? (i * 256u) / (frames / 4u)
                                         : ((frames - i) * 256u) / ((frames * 3u) / 4u);
        uint32_t inc = 380u + (i * 900u) / frames;
        ph += inc;
        lcg = lcg * 1664525u + 1013904223u;
        int32_t noise = ((int32_t)(lcg >> 16) - 32768) / 3;
        int32_t tone = (q14_sin(ph >> 8) * 24000) / 16384;
        int16_t s = clamp_i16(((tone + noise) * (int32_t)env) / 256);
        out[i * 2u]      = s;
        out[i * 2u + 1u] = s;
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void synth_exp_sfx(void *pBuf) {
    void *p1 = HX_NULL, *p2 = HX_NULL;
    uint32_t l1 = 0u, l2 = 0u, ph = 0u, lcg = 0xDEADBEEFu;
    int32_t lp1 = 0;
    if (VTBL(pBuf, DSB_VTBL)->Lock(pBuf, 0u, SFX_EXP_FRAMES * 4u, &p1, &l1, &p2, &l2, 0u) != 0u || !p1) return;
    int16_t *out = (int16_t *)p1;
    uint32_t frames = l1 >> 2;
    for (uint32_t i = 0u; i < frames; i++) {
        uint32_t rem = frames - i;
        uint32_t env = (rem * 256u) / frames;
        uint32_t env2 = (env * env) >> 8;
        uint32_t b_inc = 50u + (rem * 150u) / frames;
        ph += b_inc;
        int32_t boom = (q14_sin(ph >> 8) * (int32_t)env * 28000) / (256 * 16384);
        lcg = lcg * 1664525u + 1013904223u;
        int32_t noise = (int32_t)(lcg >> 16) - 32768;
        lp1 += (noise - lp1) >> 1;
        int32_t crackle = (lp1 * (int32_t)env2 * 26000) / (256 * 32768);
        int16_t s = clamp_i16(boom + crackle);
        out[i * 2u]      = s;
        out[i * 2u + 1u] = s;
    }
    VTBL(pBuf, DSB_VTBL)->Unlock(pBuf, p1, l1, p2, l2);
}

static HX_NO_SSE void trigger_sfx(void **pool, uint32_t pool_sz, uint32_t *idx,
                                  int32_t pan_mb, uint32_t freq_hz, int32_t vol_mb) {
    if (!g_audio_ok || !pool_sz) return;
    void *buf = pool[*idx];
    *idx = (*idx + 1u) % pool_sz;
    if (!buf) return;
    VTBL(buf, DSB_VTBL)->Stop(buf);
    VTBL(buf, DSB_VTBL)->SetCurrentPosition(buf, 0u);
    VTBL(buf, DSB_VTBL)->SetPan(buf, pan_mb);
    VTBL(buf, DSB_VTBL)->SetFrequency(buf, freq_hz);
    VTBL(buf, DSB_VTBL)->SetVolume(buf, vol_mb);
    VTBL(buf, DSB_VTBL)->Play(buf, 0u, 0u, 0u);
}

static int32_t pan_from_world_x(float wx) {
    int32_t p = (int32_t)(wx * 100.0f);
    if (p < -900) p = -900;
    if (p >  900) p =  900;
    return p;
}

/* --------------------------------------------------------------------------
 * MIDI Engine (SMF File Loader OR Built-In Procedural GM Sequencer)
 * -------------------------------------------------------------------------- */
static uint16_t be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t read_vlq(SMF_TRACK *t) {
    uint32_t v = 0u;
    for (uint32_t i = 0u; i < 4u && t->cur < t->end; i++) {
        uint8_t b = *t->cur++;
        v = (v << 7) | (uint32_t)(b & 0x7Fu);
        if ((b & 0x80u) == 0u) break;
    }
    return v;
}

static void midi_short(uint32_t st, uint32_t d1, uint32_t d2) {
    if (!g_hmo) return;
    (void)midiOutShortMsg(g_hmo, (st & 0xFFu) | ((d1 & 0x7Fu) << 8) | ((d2 & 0x7Fu) << 16));
    g_midi_events++;
}

static void reset_midi_smf(void) {
    g_midi_cur_tick = 0u;
    g_midi_acc_us = 0u;
    g_midi_tempo_us = 500000u;
    for (uint32_t i = 0u; i < g_midi_ntrks; i++) {
        g_midi_trks[i].cur = g_midi_trks[i].start;
        g_midi_trks[i].run_status = 0u;
        g_midi_trks[i].done = 0u;
        g_midi_trks[i].next_tick = (g_midi_trks[i].cur < g_midi_trks[i].end)
                                   ? (uint64_t)read_vlq(&g_midi_trks[i]) : 0u;
    }
    if (g_hmo) {
        for (uint32_t ch = 0u; ch < 16u; ch++) {
            (void)midiOutShortMsg(g_hmo, (0xB0u | ch) | (7u << 8) | (MIDI_CC7_HEADROOM << 16));
        }
    }
}

static void init_midi(const char *path) {
    if (midiOutGetNumDevs() == 0u) return;
    if (midiOutOpen(&g_hmo, 0u, 0u, 0u, 0u) != 0u || !g_hmo) {
        g_hmo = HX_NULL;
        return;
    }
    if (path && path[0]) {
        void *hf = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, HX_NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, HX_NULL);
        if (hf != INVALID_HANDLE_VALUE) {
            uint32_t fsz = GetFileSize(hf, HX_NULL);
            if (fsz >= 22u && fsz <= 512u * 1024u) {
                g_midi_data = (uint8_t *)VirtualAlloc(HX_NULL, fsz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                if (g_midi_data) {
                    uint32_t nr = 0u;
                    if (ReadFile(hf, g_midi_data, fsz, &nr, HX_NULL) && nr == fsz &&
                        g_midi_data[0] == 'M' && g_midi_data[1] == 'T' &&
                        g_midi_data[2] == 'h' && g_midi_data[3] == 'd') {
                        g_midi_size = fsz;
                        uint32_t hlen = be32(g_midi_data + 4);
                        uint32_t ntrks = be16(g_midi_data + 10);
                        uint16_t div = be16(g_midi_data + 12);
                        g_midi_ppqn = (div & 0x8000u) ? 480u : (div ? div : 480u);
                        if (ntrks > MAX_MIDI_TRACKS) ntrks = MAX_MIDI_TRACKS;
                        uint32_t pos = 8u + hlen;
                        g_midi_ntrks = 0u;
                        for (uint32_t i = 0u; i < ntrks && pos + 8u <= fsz; i++) {
                            if (g_midi_data[pos] != 'M' || g_midi_data[pos + 1] != 'T' ||
                                g_midi_data[pos + 2] != 'r' || g_midi_data[pos + 3] != 'k') break;
                            uint32_t tlen = be32(g_midi_data + pos + 4);
                            if (pos + 8u + tlen > fsz) break;
                            g_midi_trks[g_midi_ntrks].start = g_midi_data + pos + 8u;
                            g_midi_trks[g_midi_ntrks].end   = g_midi_data + pos + 8u + tlen;
                            g_midi_ntrks++;
                            pos += 8u + tlen;
                        }
                        if (g_midi_ntrks > 0u) {
                            /* Silent preload of GM programs & drums before playback */
                            for (uint32_t i = 0u; i < g_midi_ntrks; i++) {
                                SMF_TRACK t = g_midi_trks[i];
                                t.cur = t.start; t.run_status = 0u;
                                if (t.cur < t.end) (void)read_vlq(&t);
                                while (t.cur < t.end) {
                                    uint8_t st = *t.cur;
                                    if (st & 0x80u) { t.cur++; if (st < 0xF0u) t.run_status = st; }
                                    else st = t.run_status;
                                    if (st == 0xFFu) {
                                        if (t.cur >= t.end) break;
                                        uint8_t meta = *t.cur++;
                                        uint32_t ml = read_vlq(&t);
                                        if (t.cur + ml > t.end) break;
                                        t.cur += ml;
                                        if (meta == 0x2Fu) break;
                                    } else if (st == 0xF0u || st == 0xF7u) {
                                        uint32_t sl = read_vlq(&t);
                                        if (t.cur + sl > t.end) break;
                                        t.cur += sl;
                                    } else if ((st & 0xF0u) >= 0x80u && (st & 0xF0u) <= 0xE0u) {
                                        uint8_t hi = st & 0xF0u;
                                        uint8_t ch = st & 0x0Fu;
                                        uint8_t d1 = (t.cur < t.end) ? *t.cur++ : 0u;
                                        uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && t.cur < t.end) ? *t.cur++ : 0u;
                                        if (hi == 0xC0u && ch != 9u) {
                                            (void)midiOutShortMsg(g_hmo, (uint32_t)st | ((uint32_t)d1 << 8));
                                        } else if (hi == 0x90u && ch == 9u && d2 > 0u) {
                                            (void)midiOutShortMsg(g_hmo, 0xA9u | ((uint32_t)d1 << 8));
                                        }
                                    } else {
                                        t.cur++;
                                    }
                                    if (t.cur < t.end) (void)read_vlq(&t);
                                }
                            }
                            (void)midiOutReset(g_hmo);
                            reset_midi_smf();
                            g_midi_smf_ok = 1u;
                        }
                    }
                }
            }
            CloseHandle(hf);
        }
    }
    if (!g_midi_smf_ok) {
        /* Preload built-in procedural GM programs & drums silently */
        (void)midiOutShortMsg(g_hmo, 0xC0u | (81u << 8)); /* Lead Saw */
        (void)midiOutShortMsg(g_hmo, 0xC1u | (38u << 8)); /* Synth Bass */
        (void)midiOutShortMsg(g_hmo, 0xC2u | (48u << 8)); /* Strings */
        (void)midiOutShortMsg(g_hmo, 0xA9u | (36u << 8)); /* Kick */
        (void)midiOutShortMsg(g_hmo, 0xA9u | (38u << 8)); /* Snare */
        (void)midiOutShortMsg(g_hmo, 0xA9u | (42u << 8)); /* Hat */
        (void)midiOutReset(g_hmo);
        (void)midiOutShortMsg(g_hmo, 0xC0u | (81u << 8));
        (void)midiOutShortMsg(g_hmo, 0xC1u | (38u << 8));
        (void)midiOutShortMsg(g_hmo, 0xC2u | (48u << 8));
        for (uint32_t ch = 0u; ch < 16u; ch++) {
            (void)midiOutShortMsg(g_hmo, (0xB0u | ch) | (7u << 8) | (MIDI_CC7_HEADROOM << 16));
        }
        g_midi_proc_step = 0u;
        g_midi_proc_acc_us = 0u;
    }
}

static void step_midi(uint32_t dt_us) {
    if (!g_hmo || g_bgm_muted) return;
    if (g_midi_smf_ok) {
        g_midi_acc_us += dt_us;
        uint32_t us_per_tick = g_midi_tempo_us / (g_midi_ppqn ? g_midi_ppqn : 480u);
        if (us_per_tick < 100u) us_per_tick = 100u;
        uint32_t ticks = (uint32_t)hx_udiv64_32(g_midi_acc_us, us_per_tick);
        g_midi_acc_us -= (uint64_t)ticks * us_per_tick;
        g_midi_cur_tick += ticks;
        uint32_t all_done = 1u;
        for (uint32_t i = 0u; i < g_midi_ntrks; i++) {
            SMF_TRACK *t = &g_midi_trks[i];
            while (!t->done && t->next_tick <= g_midi_cur_tick) {
                if (t->cur >= t->end) { t->done = 1u; break; }
                uint8_t st = *t->cur;
                if (st & 0x80u) { t->cur++; if (st < 0xF0u) t->run_status = st; }
                else st = t->run_status;
                if (st == 0xFFu) {
                    if (t->cur >= t->end) { t->done = 1u; break; }
                    uint8_t meta = *t->cur++;
                    uint32_t ml = read_vlq(t);
                    if (t->cur + ml > t->end) { t->done = 1u; break; }
                    if (meta == 0x51u && ml == 3u) {
                        g_midi_tempo_us = ((uint32_t)t->cur[0] << 16) |
                                          ((uint32_t)t->cur[1] << 8) | t->cur[2];
                    } else if (meta == 0x2Fu) {
                        t->done = 1u;
                    }
                    t->cur += ml;
                } else if (st == 0xF0u || st == 0xF7u) {
                    uint32_t sl = read_vlq(t);
                    if (t->cur + sl > t->end) { t->done = 1u; break; }
                    if (st == 0xF0u && sl + 1u <= MIDI_SYSEX_MAX) {
                        g_sysex[0] = 0xF0u;
                        for (uint32_t j = 0u; j < sl; j++) g_sysex[j + 1u] = t->cur[j];
                        HX_MIDIHDR mh;
                        zero_mem(&mh, sizeof(mh));
                        mh.lpData = (char *)g_sysex;
                        mh.dwBufferLength = sl + 1u;
                        midiOutPrepareHeader(g_hmo, &mh, sizeof(mh));
                        midiOutLongMsg(g_hmo, &mh, sizeof(mh));
                        midiOutUnprepareHeader(g_hmo, &mh, sizeof(mh));
                    }
                    t->cur += sl;
                } else if ((st & 0xF0u) >= 0x80u && (st & 0xF0u) <= 0xE0u) {
                    uint8_t hi = st & 0xF0u;
                    uint8_t ch = st & 0x0Fu;
                    uint8_t d1 = (t->cur < t->end) ? *t->cur++ : 0u;
                    uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && t->cur < t->end) ? *t->cur++ : 0u;
                    if (hi == 0xB0u && d1 == 7u) {
                        d2 = (uint8_t)((d2 * MIDI_CC7_HEADROOM) / 127u);
                    }
                    (void)midiOutShortMsg(g_hmo, (uint32_t)st | ((uint32_t)d1 << 8) | ((uint32_t)d2 << 16));
                    g_midi_events++;
                    (void)ch;
                } else {
                    t->cur++;
                }
                if (!t->done && t->cur < t->end) t->next_tick += read_vlq(t);
                else t->done = 1u;
            }
            if (!t->done) all_done = 0u;
        }
        if (all_done) reset_midi_smf();
    } else {
        /* Built-in 125 BPM 32-step Am-F-C-G GM sequence */
        static const uint8_t lead[32] = {
            69,72,76,72, 69,72,79,76, 65,69,72,69, 65,69,76,72,
            72,76,79,76, 72,76,81,79, 67,71,74,71, 67,71,76,74
        };
        static const uint8_t bass[4] = { 45, 41, 48, 43 };
        g_midi_proc_acc_us += dt_us;
        while (g_midi_proc_acc_us >= 120000u) {
            g_midi_proc_acc_us -= 120000u;
            uint32_t s = g_midi_proc_step & 31u;
            uint32_t prev = (s - 1u) & 31u;
            uint32_t bar = s >> 3;
            midi_short(0x80u, lead[prev], 0u);
            midi_short(0x90u, lead[s], 86u);
            if ((s & 7u) == 0u) {
                uint32_t pbas = (bar - 1u) & 3u;
                midi_short(0x81u, bass[pbas], 0u);
                midi_short(0x91u, bass[bar], 96u);
                midi_short(0x82u, (uint32_t)(bass[pbas] + 12u), 0u);
                midi_short(0x92u, (uint32_t)(bass[bar] + 12u), 62u);
            }
            if ((s & 3u) == 0u) midi_short(0x99u, 36u, 96u);
            if ((s & 3u) == 2u) midi_short(0x99u, 38u, 78u);
            midi_short(0x99u, 42u, (s & 1u) ? 45u : 68u);
            g_midi_proc_step++;
        }
    }
}

static void init_audio(void) {
    if (g_bgm_mode == BGM_OFF) return;
    if (DirectSoundCreate(HX_NULL, &g_pDS, HX_NULL) == 0u && g_pDS) {
        VTBL(g_pDS, DS_VTBL)->SetCooperativeLevel(g_pDS, 0u, HX_DSSCL_PRIORITY);
        uint32_t sfx_flags = HX_DSBCAPS_STATIC | HX_DSBCAPS_CTRLFREQUENCY |
                             HX_DSBCAPS_CTRLPAN | HX_DSBCAPS_CTRLVOLUME;
        g_pLaunchPool[0] = create_ds_buf(SFX_LAUNCH_FRAMES, sfx_flags);
        if (g_pLaunchPool[0]) {
            synth_launch_sfx(g_pLaunchPool[0]);
            for (uint32_t i = 1u; i < SFX_LAUNCH_VOICES; i++) {
                VTBL(g_pDS, DS_VTBL)->DuplicateSoundBuffer(g_pDS, g_pLaunchPool[0], &g_pLaunchPool[i]);
            }
        }
        g_pExpPool[0] = create_ds_buf(SFX_EXP_FRAMES, sfx_flags);
        if (g_pExpPool[0]) {
            synth_exp_sfx(g_pExpPool[0]);
            for (uint32_t i = 1u; i < SFX_EXP_VOICES; i++) {
                VTBL(g_pDS, DS_VTBL)->DuplicateSoundBuffer(g_pDS, g_pExpPool[0], &g_pExpPool[i]);
            }
        }
        if (g_bgm_mode == BGM_PCM) {
            g_pBgmBuf = create_ds_buf(BGM_FRAMES, HX_DSBCAPS_CTRLVOLUME | HX_DSBCAPS_CTRLFREQUENCY);
            if (g_pBgmBuf) {
                synth_bgm_pcm(g_pBgmBuf);
                VTBL(g_pBgmBuf, DSB_VTBL)->SetVolume(g_pBgmBuf, BGM_VOL_MB);
            }
        }
        g_audio_ok = 1u;
    }
    if (g_bgm_mode == BGM_MIDI) {
        init_midi(g_midi_path);
    }
}

static void start_bgm(void) {
    if (g_bgm_mode == BGM_PCM && g_pBgmBuf) {
        VTBL(g_pBgmBuf, DSB_VTBL)->Play(g_pBgmBuf, 0u, 0u, HX_DSBPLAY_LOOPING);
    }
}

static void pump_bgm(uint32_t dt_us) {
    if (g_bgm_mode == BGM_PCM && g_pBgmBuf && !g_bgm_muted) {
        uint32_t play_pos = 0u, write_pos = 0u;
        if (VTBL(g_pBgmBuf, DSB_VTBL)->GetCurrentPosition(g_pBgmBuf, &play_pos, &write_pos) == 0u) {
            uint32_t delta = (play_pos >= g_bgm_prev_pos)
                             ? (play_pos - g_bgm_prev_pos)
                             : ((BGM_BYTES - g_bgm_prev_pos) + play_pos);
            g_bgm_total_bytes += delta;
            g_bgm_prev_pos = play_pos;
        }
    } else if (g_bgm_mode == BGM_MIDI) {
        step_midi(dt_us);
    }
}

static void stop_audio(void) {
    if (g_hmo) {
        midiOutReset(g_hmo);
        midiOutClose(g_hmo);
        g_hmo = HX_NULL;
    }
    if (g_midi_data) {
        VirtualFree(g_midi_data, 0u, MEM_RELEASE);
        g_midi_data = HX_NULL;
    }
    if (g_pBgmBuf) {
        VTBL(g_pBgmBuf, DSB_VTBL)->Stop(g_pBgmBuf);
        VTBL(g_pBgmBuf, DSB_VTBL)->Release(g_pBgmBuf);
        g_pBgmBuf = HX_NULL;
    }
    for (uint32_t i = 0u; i < SFX_LAUNCH_VOICES; i++) {
        if (g_pLaunchPool[i]) {
            VTBL(g_pLaunchPool[i], DSB_VTBL)->Stop(g_pLaunchPool[i]);
            VTBL(g_pLaunchPool[i], DSB_VTBL)->Release(g_pLaunchPool[i]);
            g_pLaunchPool[i] = HX_NULL;
        }
    }
    for (uint32_t i = 0u; i < SFX_EXP_VOICES; i++) {
        if (g_pExpPool[i]) {
            VTBL(g_pExpPool[i], DSB_VTBL)->Stop(g_pExpPool[i]);
            VTBL(g_pExpPool[i], DSB_VTBL)->Release(g_pExpPool[i]);
            g_pExpPool[i] = HX_NULL;
        }
    }
    if (g_pDS) {
        VTBL(g_pDS, DS_VTBL)->Release(g_pDS);
        g_pDS = HX_NULL;
    }
}

/* --------------------------------------------------------------------------
 * Procedural POW2 Textures (64x64: RGB565 x3 + ARGB4444 Glow Sprite)
 * -------------------------------------------------------------------------- */
static uint16_t pack565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static HX_DDS7 *create_tex565(D3D_DD7 *dd7, uint32_t kind) {
    HX_DDSURFACEDESC2 d;
    zero_mem(&d, sizeof(d));
    d.dwSize = sizeof(d);
    d.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    d.dwWidth = 64u; d.dwHeight = 64u;
    d.ddsCaps.dwCaps = HX_DDSCAPS_TEXTURE | HX_DDSCAPS_SYSTEMMEMORY;
    d.ddpfPixelFormat.dwSize = 32u;
    d.ddpfPixelFormat.dwFlags = HX_DDPF_RGB;
    d.ddpfPixelFormat.dwRGBBitCount = 16u;
    d.ddpfPixelFormat.dwRBitMask = 0xF800u;
    d.ddpfPixelFormat.dwGBitMask = 0x07E0u;
    d.ddpfPixelFormat.dwBBitMask = 0x001Fu;
    HX_DDS7 *s = HX_NULL;
    if (dd7->lpVtbl->CreateSurface(dd7, &d, (void **)&s, HX_NULL) != HX_DD_OK) return HX_NULL;
    HX_DDSURFACEDESC2 ld;
    zero_mem(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
    if (s->lpVtbl->Lock(s, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK) {
        for (uint32_t y = 0u; y < 64u; y++) {
            uint16_t *row = (uint16_t *)((uint8_t *)ld.lpSurface + y * ld.lPitch);
            for (uint32_t x = 0u; x < 64u; x++) {
                if (kind == 0u) {
                    /* Floor: sci-fi beveled slate tile with glowing seam */
                    uint32_t bx = x & 31u, by = y & 31u;
                    uint32_t seam = (bx == 0u || by == 0u || bx == 31u || by == 31u);
                    uint32_t bevel = (bx == 1u || by == 1u);
                    uint32_t chk = ((x >> 5) ^ (y >> 5)) & 1u;
                    if (seam) row[x] = pack565(64u, 150u, 220u);
                    else if (bevel) row[x] = pack565(130u, 145u, 165u);
                    else if (chk) row[x] = pack565(92u, 102u, 128u);
                    else row[x] = pack565(62u, 70u, 96u);
                } else if (kind == 1u) {
                    /* Lightmap: warm arena radial glow */
                    int32_t dx = (int32_t)x - 32, dy = (int32_t)y - 32;
                    uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
                    uint32_t v = (d2 < 1024u) ? (255u - (d2 * 155u) / 1024u) : 100u;
                    uint32_t r = (v > 255u) ? 255u : v;
                    uint32_t g = (v * 95u) / 100u;
                    uint32_t b = (v * 82u) / 100u;
                    row[x] = pack565(r, g, b);
                } else {
                    /* Crystal/pillar: beveled amber & teal tech plating */
                    uint32_t chk = ((x >> 4) ^ (y >> 4)) & 1u;
                    uint32_t edge = (x < 3u || x >= 61u || y < 3u || y >= 61u);
                    if (edge) row[x] = pack565(220u, 235u, 255u);
                    else if (chk) row[x] = pack565(215u, 155u, 45u);
                    else row[x] = pack565(45u, 145u, 165u);
                }
            }
        }
        s->lpVtbl->Unlock(s, HX_NULL);
    }
    return s;
}

static HX_DDS7 *create_glow_tex4444(D3D_DD7 *dd7) {
    HX_DDSURFACEDESC2 d;
    zero_mem(&d, sizeof(d));
    d.dwSize = sizeof(d);
    d.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    d.dwWidth = 64u; d.dwHeight = 64u;
    d.ddsCaps.dwCaps = HX_DDSCAPS_TEXTURE | HX_DDSCAPS_SYSTEMMEMORY;
    d.ddpfPixelFormat.dwSize = 32u;
    d.ddpfPixelFormat.dwFlags = HX_DDPF_RGB | HX_DDPF_ALPHAPIXELS;
    d.ddpfPixelFormat.dwRGBBitCount = 16u;
    d.ddpfPixelFormat.dwRGBAlphaBitMask = 0xF000u;
    d.ddpfPixelFormat.dwRBitMask = 0x0F00u;
    d.ddpfPixelFormat.dwGBitMask = 0x00F0u;
    d.ddpfPixelFormat.dwBBitMask = 0x000Fu;
    HX_DDS7 *s = HX_NULL;
    if (dd7->lpVtbl->CreateSurface(dd7, &d, (void **)&s, HX_NULL) != HX_DD_OK) return HX_NULL;
    HX_DDSURFACEDESC2 ld;
    zero_mem(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
    if (s->lpVtbl->Lock(s, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK) {
        for (uint32_t y = 0u; y < 64u; y++) {
            uint16_t *row = (uint16_t *)((uint8_t *)ld.lpSurface + y * ld.lPitch);
            for (uint32_t x = 0u; x < 64u; x++) {
                float dx = ((float)x - 31.5f) * (1.0f / 31.5f);
                float dy = ((float)y - 31.5f) * (1.0f / 31.5f);
                float d2 = dx * dx + dy * dy;
                float a = (d2 < 1.0f) ? (1.0f - d2) : 0.0f;
                a = a * a;
                uint32_t ia = (uint32_t)(a * 15.0f + 0.5f);
                if (ia > 15u) ia = 15u;
                row[x] = (uint16_t)((ia << 12) | 0x0FFFu);
            }
        }
        s->lpVtbl->Unlock(s, HX_NULL);
    }
    return s;
}

/* --------------------------------------------------------------------------
 * Static Geometry Builders (Floor Grid, Cube/Pillar, Delta-Wing Boid)
 * -------------------------------------------------------------------------- */
#define FLOOR_N      16u
#define FLOOR_VERTS  ((FLOOR_N + 1u) * (FLOOR_N + 1u))
#define FLOOR_INDICES (FLOOR_N * FLOOR_N * 6u)

static uint16_t g_floor_idx[FLOOR_INDICES];

static HX_ID3DVB7 *build_floor_vb(HX_ID3D7 *d3d7) {
    HX_D3DVERTEXBUFFERDESC vbd = { sizeof(vbd), HX_D3DVBCAPS_SYSTEMMEMORY, FVF_MT2, FLOOR_VERTS };
    HX_ID3DVB7 *vb = HX_NULL;
    if (d3d7->lpVtbl->CreateVertexBuffer(d3d7, &vbd, &vb, 0u) != HX_D3D_OK) return HX_NULL;
    void *ptr = HX_NULL;
    if (vb->lpVtbl->Lock(vb, 0u, &ptr, HX_NULL) == HX_D3D_OK && ptr) {
        MT_VERT *v = (MT_VERT *)ptr;
        float span = 28.0f;
        float half = span * 0.5f;
        float invN = 1.0f / (float)FLOOR_N;
        for (uint32_t gz = 0u; gz <= FLOOR_N; gz++) {
            float fz = (float)gz * invN;
            for (uint32_t gx = 0u; gx <= FLOOR_N; gx++) {
                float fx = (float)gx * invN;
                MT_VERT *p = &v[gz * (FLOOR_N + 1u) + gx];
                p->x  = fx * span - half;
                p->y  = -2.2f;
                p->z  = fz * span - half;
                p->nx = 0.0f; p->ny = 1.0f; p->nz = 0.0f;
                p->u0 = fx * 4.0f; p->v0 = fz * 4.0f;
                p->u1 = fx;        p->v1 = fz;
            }
        }
        vb->lpVtbl->Unlock(vb);
    }
    uint32_t k = 0u;
    for (uint32_t gz = 0u; gz < FLOOR_N; gz++) {
        for (uint32_t gx = 0u; gx < FLOOR_N; gx++) {
            uint16_t i0 = (uint16_t)(gz * (FLOOR_N + 1u) + gx);
            uint16_t i1 = (uint16_t)(i0 + 1u);
            uint16_t i2 = (uint16_t)(i0 + (FLOOR_N + 1u));
            uint16_t i3 = (uint16_t)(i2 + 1u);
            g_floor_idx[k++] = i0; g_floor_idx[k++] = i2; g_floor_idx[k++] = i1;
            g_floor_idx[k++] = i1; g_floor_idx[k++] = i2; g_floor_idx[k++] = i3;
        }
    }
    return vb;
}

static HX_ID3DVB7 *build_cube_vb(HX_ID3D7 *d3d7) {
    /* 24 vertices (flat face normals) for crisp lighting */
    static const MT_VERT cv[24] = {
        /* Front -Z */
        { -1,-1,-1,  0, 0,-1, 0,1, 0,1 }, {  1,-1,-1,  0, 0,-1, 1,1, 1,1 },
        {  1, 1,-1,  0, 0,-1, 1,0, 1,0 }, { -1, 1,-1,  0, 0,-1, 0,0, 0,0 },
        /* Back +Z */
        {  1,-1, 1,  0, 0, 1, 0,1, 0,1 }, { -1,-1, 1,  0, 0, 1, 1,1, 1,1 },
        { -1, 1, 1,  0, 0, 1, 1,0, 1,0 }, {  1, 1, 1,  0, 0, 1, 0,0, 0,0 },
        /* Left -X */
        { -1,-1, 1, -1, 0, 0, 0,1, 0,1 }, { -1,-1,-1, -1, 0, 0, 1,1, 1,1 },
        { -1, 1,-1, -1, 0, 0, 1,0, 1,0 }, { -1, 1, 1, -1, 0, 0, 0,0, 0,0 },
        /* Right +X */
        {  1,-1,-1,  1, 0, 0, 0,1, 0,1 }, {  1,-1, 1,  1, 0, 0, 1,1, 1,1 },
        {  1, 1, 1,  1, 0, 0, 1,0, 1,0 }, {  1, 1,-1,  1, 0, 0, 0,0, 0,0 },
        /* Top +Y */
        { -1, 1,-1,  0, 1, 0, 0,1, 0,1 }, {  1, 1,-1,  0, 1, 0, 1,1, 1,1 },
        {  1, 1, 1,  0, 1, 0, 1,0, 1,0 }, { -1, 1, 1,  0, 1, 0, 0,0, 0,0 },
        /* Bottom -Y */
        { -1,-1, 1,  0,-1, 0, 0,1, 0,1 }, {  1,-1, 1,  0,-1, 0, 1,1, 1,1 },
        {  1,-1,-1,  0,-1, 0, 1,0, 1,0 }, { -1,-1,-1,  0,-1, 0, 0,0, 0,0 }
    };
    HX_D3DVERTEXBUFFERDESC vbd = { sizeof(vbd), HX_D3DVBCAPS_SYSTEMMEMORY, FVF_MT2, 24u };
    HX_ID3DVB7 *vb = HX_NULL;
    if (d3d7->lpVtbl->CreateVertexBuffer(d3d7, &vbd, &vb, 0u) != HX_D3D_OK) return HX_NULL;
    void *ptr = HX_NULL;
    if (vb->lpVtbl->Lock(vb, 0u, &ptr, HX_NULL) == HX_D3D_OK && ptr) {
        memcpy(ptr, cv, sizeof(cv));
        vb->lpVtbl->Unlock(vb);
    }
    return vb;
}

static const uint16_t g_cube_idx[36] = {
     0, 3, 2,  0, 2, 1,   4, 7, 6,  4, 6, 5,
     8,11,10,  8,10, 9,  12,15,14, 12,14,13,
    16,19,18, 16,18,17,  20,23,22, 20,22,21
};

static HX_ID3DVB7 *build_boid_vb(HX_ID3D7 *d3d7) {
    /* 8-triangle delta-wing 3D craft pointing along +Z */
    static const MT_VERT bv[18] = {
        /* Left upper wing */
        {  0.0f, 0.0f, 0.85f, -0.35f, 0.90f, 0.25f, 0.5f, 0.0f, 0.5f, 0.0f },
        { -0.7f,-0.05f,-0.5f, -0.35f, 0.90f, 0.25f, 0.0f, 1.0f, 0.0f, 1.0f },
        {  0.0f, 0.22f,-0.3f, -0.35f, 0.90f, 0.25f, 0.5f, 0.8f, 0.5f, 0.8f },
        /* Right upper wing */
        {  0.0f, 0.0f, 0.85f,  0.35f, 0.90f, 0.25f, 0.5f, 0.0f, 0.5f, 0.0f },
        {  0.0f, 0.22f,-0.3f,  0.35f, 0.90f, 0.25f, 0.5f, 0.8f, 0.5f, 0.8f },
        {  0.7f,-0.05f,-0.5f,  0.35f, 0.90f, 0.25f, 1.0f, 1.0f, 1.0f, 1.0f },
        /* Left lower wing */
        {  0.0f, 0.0f, 0.85f, -0.25f,-0.94f, 0.20f, 0.5f, 0.0f, 0.5f, 0.0f },
        {  0.0f,-0.12f,-0.3f, -0.25f,-0.94f, 0.20f, 0.5f, 0.8f, 0.5f, 0.8f },
        { -0.7f,-0.05f,-0.5f, -0.25f,-0.94f, 0.20f, 0.0f, 1.0f, 0.0f, 1.0f },
        /* Right lower wing */
        {  0.0f, 0.0f, 0.85f,  0.25f,-0.94f, 0.20f, 0.5f, 0.0f, 0.5f, 0.0f },
        {  0.7f,-0.05f,-0.5f,  0.25f,-0.94f, 0.20f, 1.0f, 1.0f, 1.0f, 1.0f },
        {  0.0f,-0.12f,-0.3f,  0.25f,-0.94f, 0.20f, 0.5f, 0.8f, 0.5f, 0.8f },
        /* Tail left */
        {  0.0f, 0.22f,-0.3f,  0.0f, 0.0f,-1.0f, 0.5f, 0.2f, 0.5f, 0.2f },
        { -0.7f,-0.05f,-0.5f,  0.0f, 0.0f,-1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
        {  0.0f,-0.12f,-0.3f,  0.0f, 0.0f,-1.0f, 0.5f, 1.0f, 0.5f, 1.0f },
        /* Tail right */
        {  0.0f, 0.22f,-0.3f,  0.0f, 0.0f,-1.0f, 0.5f, 0.2f, 0.5f, 0.2f },
        {  0.0f,-0.12f,-0.3f,  0.0f, 0.0f,-1.0f, 0.5f, 1.0f, 0.5f, 1.0f },
        {  0.7f,-0.05f,-0.5f,  0.0f, 0.0f,-1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
    };
    HX_D3DVERTEXBUFFERDESC vbd = { sizeof(vbd), HX_D3DVBCAPS_SYSTEMMEMORY, FVF_MT2, 18u };
    HX_ID3DVB7 *vb = HX_NULL;
    if (d3d7->lpVtbl->CreateVertexBuffer(d3d7, &vbd, &vb, 0u) != HX_D3D_OK) return HX_NULL;
    void *ptr = HX_NULL;
    if (vb->lpVtbl->Lock(vb, 0u, &ptr, HX_NULL) == HX_D3D_OK && ptr) {
        memcpy(ptr, bv, sizeof(bv));
        vb->lpVtbl->Unlock(vb);
    }
    return vb;
}

/* --------------------------------------------------------------------------
 * Boids Flocking Simulation (16 3D Craft)
 * -------------------------------------------------------------------------- */
#define NUM_BOIDS    16u
#define NUM_PILLARS  4u

typedef struct { VEC3 pos, vel; } BOID;
static BOID g_boids[NUM_BOIDS];
static const VEC3 g_pillars[NUM_PILLARS] = {
    { -6.5f, 0.0f, -6.5f }, {  6.5f, 0.0f, -6.5f },
    { -6.5f, 0.0f,  6.5f }, {  6.5f, 0.0f,  6.5f }
};

static void init_boids(void) {
    for (uint32_t i = 0u; i < NUM_BOIDS; i++) {
        float a = (float)i * (TWO_PI_F / (float)NUM_BOIDS);
        g_boids[i].pos.x = d3d_cosf(a) * 5.0f;
        g_boids[i].pos.y = 1.6f + (float)(i & 3u) * 0.45f;
        g_boids[i].pos.z = d3d_sinf(a) * 5.0f;
        g_boids[i].vel.x = -d3d_sinf(a) * 4.5f;
        g_boids[i].vel.y = 0.0f;
        g_boids[i].vel.z =  d3d_cosf(a) * 4.5f;
    }
}

static void step_boids(float dt, float t) {
    VEC3 goal = { d3d_cosf(t * 0.55f) * 5.2f, 2.2f + d3d_sinf(t * 0.9f) * 1.1f, d3d_sinf(t * 0.55f) * 5.2f };
    for (uint32_t i = 0u; i < NUM_BOIDS; i++) {
        VEC3 sep = { 0, 0, 0 }, ali = { 0, 0, 0 }, coh = { 0, 0, 0 };
        uint32_t cnt = 0u;
        for (uint32_t j = 0u; j < NUM_BOIDS; j++) {
            if (i == j) continue;
            VEC3 d = { g_boids[j].pos.x - g_boids[i].pos.x,
                       g_boids[j].pos.y - g_boids[i].pos.y,
                       g_boids[j].pos.z - g_boids[i].pos.z };
            float dist = vec3_len(d);
            if (dist > 0.001f && dist < 4.5f) {
                ali.x += g_boids[j].vel.x; ali.y += g_boids[j].vel.y; ali.z += g_boids[j].vel.z;
                coh.x += g_boids[j].pos.x; coh.y += g_boids[j].pos.y; coh.z += g_boids[j].pos.z;
                cnt++;
                if (dist < 1.8f) {
                    float f = (1.8f - dist) / dist;
                    sep.x -= d.x * f; sep.y -= d.y * f; sep.z -= d.z * f;
                }
            }
        }
        VEC3 acc = { 0, 0, 0 };
        if (cnt > 0u) {
            float inv = 1.0f / (float)cnt;
            acc.x += (ali.x * inv - g_boids[i].vel.x) * 1.2f + (coh.x * inv - g_boids[i].pos.x) * 0.9f;
            acc.y += (ali.y * inv - g_boids[i].vel.y) * 1.2f + (coh.y * inv - g_boids[i].pos.y) * 0.9f;
            acc.z += (ali.z * inv - g_boids[i].vel.z) * 1.2f + (coh.z * inv - g_boids[i].pos.z) * 0.9f;
        }
        acc.x += sep.x * 3.8f + (goal.x - g_boids[i].pos.x) * 1.15f;
        acc.y += sep.y * 3.8f + (goal.y - g_boids[i].pos.y) * 1.15f;
        acc.z += sep.z * 3.8f + (goal.z - g_boids[i].pos.z) * 1.15f;

        /* Avoid central monolith & 4 pillars */
        float r0 = d3d_sqrtf(g_boids[i].pos.x * g_boids[i].pos.x + g_boids[i].pos.z * g_boids[i].pos.z);
        if (r0 > 0.01f && r0 < 2.8f && g_boids[i].pos.y < 2.2f) {
            acc.x += (g_boids[i].pos.x / r0) * 9.0f;
            acc.z += (g_boids[i].pos.z / r0) * 9.0f;
        }
        for (uint32_t p = 0u; p < NUM_PILLARS; p++) {
            float dx = g_boids[i].pos.x - g_pillars[p].x;
            float dz = g_boids[i].pos.z - g_pillars[p].z;
            float dp = d3d_sqrtf(dx * dx + dz * dz);
            if (dp > 0.01f && dp < 2.2f) {
                acc.x += (dx / dp) * 10.0f;
                acc.z += (dz / dp) * 10.0f;
            }
        }

        g_boids[i].vel.x += acc.x * dt;
        g_boids[i].vel.y += acc.y * dt;
        g_boids[i].vel.z += acc.z * dt;
        float sp = vec3_len(g_boids[i].vel);
        if (sp > 6.5f) { float s = 6.5f / sp; g_boids[i].vel.x *= s; g_boids[i].vel.y *= s; g_boids[i].vel.z *= s; }
        else if (sp < 2.8f && sp > 0.01f) { float s = 2.8f / sp; g_boids[i].vel.x *= s; g_boids[i].vel.y *= s; g_boids[i].vel.z *= s; }

        g_boids[i].pos.x += g_boids[i].vel.x * dt;
        g_boids[i].pos.y = clampf(g_boids[i].pos.y + g_boids[i].vel.y * dt, -0.8f, 6.2f);
        g_boids[i].pos.z += g_boids[i].vel.z * dt;
    }
}

/* --------------------------------------------------------------------------
 * 3D Fireworks Particle System (Additive Billboards + Stereo SFX)
 * -------------------------------------------------------------------------- */
#define MAX_FW_BURSTS  3u
#define PARTS_PER_FW   32u

typedef struct {
    VEC3     pos, vel;
    float    life, max_life;
    uint32_t rgb;
} FW_PART;

typedef struct {
    uint32_t state; /* 0=idle, 1=rocket, 2=burst */
    VEC3     rpos, rvel;
    uint32_t rgb;
    FW_PART  p[PARTS_PER_FW];
} FW_BURST;

static FW_BURST g_fw[MAX_FW_BURSTS];
static uint32_t g_fw_total = 0u;
static float    g_fw_timer = 0.6f;
static VEC3     g_flash_pos = { 0.0f, 3.0f, 0.0f };
static uint32_t g_flash_rgb = 0x00FFA030u;
static float    g_flash_strength = 0.0f;

static void spawn_firework(uint32_t immediate_burst) {
    static const uint32_t palette[4] = { 0x00FFCC33u, 0x0033DDFFu, 0x00FF44CCu, 0x0044FF88u };
    uint32_t slot = MAX_FW_BURSTS;
    for (uint32_t i = 0u; i < MAX_FW_BURSTS; i++) {
        if (g_fw[i].state == 0u) { slot = i; break; }
    }
    if (slot == MAX_FW_BURSTS) slot = g_fw_total % MAX_FW_BURSTS;

    FW_BURST *fw = &g_fw[slot];
    fw->rgb = palette[g_fw_total & 3u];
    g_fw_total++;
    float x = (rng_f01() - 0.5f) * 14.0f;
    float z = (rng_f01() - 0.5f) * 10.0f;
    fw->rpos.x = x; fw->rpos.y = immediate_burst ? (3.5f + rng_f01() * 2.5f) : -1.8f; fw->rpos.z = z;
    fw->rvel.x = (rng_f01() - 0.5f) * 1.2f;
    fw->rvel.y = 9.0f + rng_f01() * 2.5f;
    fw->rvel.z = (rng_f01() - 0.5f) * 1.2f;
    if (immediate_burst) {
        fw->state = 2u;
        for (uint32_t i = 0u; i < PARTS_PER_FW; i++) {
            float th = rng_f01() * TWO_PI_F;
            float ph = (rng_f01() - 0.5f) * PI_F;
            float sp = 2.5f + rng_f01() * 4.5f;
            fw->p[i].pos = fw->rpos;
            fw->p[i].vel.x = d3d_cosf(ph) * d3d_cosf(th) * sp;
            fw->p[i].vel.y = d3d_sinf(ph) * sp + 0.8f;
            fw->p[i].vel.z = d3d_cosf(ph) * d3d_sinf(th) * sp;
            fw->p[i].max_life = 1.0f + rng_f01() * 0.7f;
            fw->p[i].life = fw->p[i].max_life;
            fw->p[i].rgb = fw->rgb;
        }
        g_flash_pos = fw->rpos;
        g_flash_rgb = fw->rgb;
        g_flash_strength = 1.0f;
        trigger_sfx(g_pExpPool, SFX_EXP_VOICES, &g_idx_exp, pan_from_world_x(fw->rpos.x),
                    39000u + (rng_next() % 5000u), 0);
        g_sfx_exps++;
    } else {
        fw->state = 1u;
        trigger_sfx(g_pLaunchPool, SFX_LAUNCH_VOICES, &g_idx_launch, pan_from_world_x(fw->rpos.x),
                    42000u + (rng_next() % 4500u), 0);
        g_sfx_launches++;
    }
}

static void step_fireworks(float dt) {
    g_fw_timer -= dt;
    if (g_fw_timer <= 0.0f) {
        spawn_firework(0u);
        g_fw_timer = 1.75f + rng_f01() * 0.8f;
    }
    if (g_flash_strength > 0.0f) {
        g_flash_strength -= dt * 2.4f;
        if (g_flash_strength < 0.0f) g_flash_strength = 0.0f;
    }
    for (uint32_t s = 0u; s < MAX_FW_BURSTS; s++) {
        FW_BURST *fw = &g_fw[s];
        if (fw->state == 1u) {
            fw->rpos.x += fw->rvel.x * dt;
            fw->rpos.y += fw->rvel.y * dt;
            fw->rpos.z += fw->rvel.z * dt;
            fw->rvel.y -= 6.5f * dt;
            if (fw->rvel.y <= 1.2f || fw->rpos.y >= 5.2f) {
                fw->state = 2u;
                for (uint32_t i = 0u; i < PARTS_PER_FW; i++) {
                    float th = rng_f01() * TWO_PI_F;
                    float ph = (rng_f01() - 0.5f) * PI_F;
                    float sp = 2.4f + rng_f01() * 4.4f;
                    fw->p[i].pos = fw->rpos;
                    fw->p[i].vel.x = d3d_cosf(ph) * d3d_cosf(th) * sp;
                    fw->p[i].vel.y = d3d_sinf(ph) * sp + 0.8f;
                    fw->p[i].vel.z = d3d_cosf(ph) * d3d_sinf(th) * sp;
                    fw->p[i].max_life = 1.0f + rng_f01() * 0.7f;
                    fw->p[i].life = fw->p[i].max_life;
                    fw->p[i].rgb = fw->rgb;
                }
                g_flash_pos = fw->rpos;
                g_flash_rgb = fw->rgb;
                g_flash_strength = 1.0f;
                trigger_sfx(g_pExpPool, SFX_EXP_VOICES, &g_idx_exp, pan_from_world_x(fw->rpos.x),
                            39000u + (rng_next() % 5000u), 0);
                g_sfx_exps++;
            }
        } else if (fw->state == 2u) {
            uint32_t alive = 0u;
            for (uint32_t i = 0u; i < PARTS_PER_FW; i++) {
                if (fw->p[i].life <= 0.0f) continue;
                fw->p[i].life -= dt;
                fw->p[i].pos.x += fw->p[i].vel.x * dt;
                fw->p[i].pos.y += fw->p[i].vel.y * dt;
                fw->p[i].pos.z += fw->p[i].vel.z * dt;
                fw->p[i].vel.x *= (1.0f - dt * 0.8f);
                fw->p[i].vel.z *= (1.0f - dt * 0.8f);
                fw->p[i].vel.y -= 3.6f * dt;
                if (fw->p[i].life > 0.0f) alive++;
            }
            if (alive == 0u) fw->state = 0u;
        }
    }
}

static PART_VERT g_part_batch[MAX_FW_BURSTS * PARTS_PER_FW * 6u];

/* --------------------------------------------------------------------------
 * Render One Frame
 * -------------------------------------------------------------------------- */
static uint32_t render_frame(HX_ID3DDEVICE7 *dev,
                             HX_ID3DVB7 *floor_vb, HX_ID3DVB7 *cube_vb, HX_ID3DVB7 *boid_vb,
                             HX_DDS7 *tex_floor, HX_DDS7 *tex_lmap, HX_DDS7 *tex_cryst, HX_DDS7 *tex_glow,
                             float t, float cam_yaw, float cam_h) {
    uint32_t tris = 0u;
    VEC3 eye = { d3d_sinf(cam_yaw) * 14.5f, cam_h, d3d_cosf(cam_yaw) * 14.5f };
    VEC3 at  = { 0.0f, 1.0f, 0.0f };
    VEC3 up  = { 0.0f, 1.0f, 0.0f };
    VEC3 fwd = vec3_norm((VEC3){ at.x - eye.x, at.y - eye.y, at.z - eye.z });
    VEC3 right = vec3_norm(vec3_cross(up, fwd));
    VEC3 cup   = vec3_cross(fwd, right);

    HX_D3DMATRIX mV, mP, mW, mS, mT, mR;
    mat_lookat_lh(&mV, eye, at, up);
    mat_persp_lh(&mP, 1.75f, (float)g_res_w / (float)g_res_h, 0.8f, 80.0f);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_VIEW, &mV);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_PROJECTION, &mP);

    /* Update dynamic orbiting point lights */
    HX_D3DLIGHT7 l1, l2;
    zero_mem(&l1, sizeof(l1));
    l1.dltType = HX_D3DLIGHT_POINT;
    if (g_flash_strength > 0.1f) {
        l1.dvPosition.x = g_flash_pos.x; l1.dvPosition.y = g_flash_pos.y; l1.dvPosition.z = g_flash_pos.z;
        float fr = (float)((g_flash_rgb >> 16) & 0xFFu) * (1.0f / 255.0f);
        float fg = (float)((g_flash_rgb >>  8) & 0xFFu) * (1.0f / 255.0f);
        float fb = (float)( g_flash_rgb        & 0xFFu) * (1.0f / 255.0f);
        l1.dcvDiffuse.r = 0.85f + fr * g_flash_strength * 1.4f;
        l1.dcvDiffuse.g = 0.55f + fg * g_flash_strength * 1.4f;
        l1.dcvDiffuse.b = 0.25f + fb * g_flash_strength * 1.4f;
    } else {
        l1.dvPosition.x = d3d_cosf(t * 1.15f) * 7.5f;
        l1.dvPosition.y = 2.6f + d3d_sinf(t * 2.1f) * 1.2f;
        l1.dvPosition.z = d3d_sinf(t * 1.15f) * 7.5f;
        l1.dcvDiffuse.r = 1.2f; l1.dcvDiffuse.g = 0.72f; l1.dcvDiffuse.b = 0.25f;
    }
    l1.dvRange = 28.0f;
    l1.dvAttenuation0 = 0.25f; l1.dvAttenuation1 = 0.08f; l1.dvAttenuation2 = 0.015f;
    dev->lpVtbl->SetLight(dev, 1u, &l1);

    zero_mem(&l2, sizeof(l2));
    l2.dltType = HX_D3DLIGHT_POINT;
    l2.dvPosition.x = d3d_cosf(-t * 0.9f + 2.0f) * 8.0f;
    l2.dvPosition.y = 2.2f;
    l2.dvPosition.z = d3d_sinf(-t * 0.9f + 2.0f) * 8.0f;
    l2.dcvDiffuse.r = 0.20f; l2.dcvDiffuse.g = 0.85f; l2.dcvDiffuse.b = 1.25f;
    l2.dvRange = 28.0f;
    l2.dvAttenuation0 = 0.25f; l2.dvAttenuation1 = 0.08f; l2.dvAttenuation2 = 0.015f;
    dev->lpVtbl->SetLight(dev, 2u, &l2);

    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER, 0x00070C1Cu, 1.0f, 0u);
    if (dev->lpVtbl->BeginScene(dev) != HX_D3D_OK) return 0u;

    /* Common opaque state */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_LIGHTING, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_CCW);

    /* 1. Dual-textured lit 16x16 Floor Grid (lights + mtexture) */
    mat_ident(&mW);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
    dev->lpVtbl->SetTexture(dev, 0u, tex_floor);
    dev->lpVtbl->SetTexture(dev, 1u, tex_lmap);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_MODULATE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG2, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetTextureStageState(dev, 1u, HX_D3DTSS_COLOROP, HX_D3DTOP_MODULATE);
    dev->lpVtbl->SetTextureStageState(dev, 1u, HX_D3DTSS_COLORARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTextureStageState(dev, 1u, HX_D3DTSS_COLORARG2, HX_D3DTA_CURRENT);
    dev->lpVtbl->DrawIndexedPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, floor_vb, 0u, FLOOR_VERTS,
                                        g_floor_idx, FLOOR_INDICES, 0u);
    tris += FLOOR_N * FLOOR_N * 2u;

    /* 2. Central spinning monolith + 4 corner pillars */
    dev->lpVtbl->SetTexture(dev, 0u, tex_cryst);
    dev->lpVtbl->SetTexture(dev, 1u, HX_NULL);
    dev->lpVtbl->SetTextureStageState(dev, 1u, HX_D3DTSS_COLOROP, HX_D3DTOP_DISABLE);

    mat_rot_y(&mR, t * 0.9f);
    mat_rot_x(&mS, t * 0.45f);
    mat_mul(&mW, &mS, &mR);
    mW._42 = 0.6f + d3d_sinf(t * 1.6f) * 0.25f;
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
    dev->lpVtbl->DrawIndexedPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, cube_vb, 0u, 24u,
                                        (uint16_t *)g_cube_idx, 36u, 0u);
    tris += 12u;

    for (uint32_t i = 0u; i < NUM_PILLARS; i++) {
        mat_scale(&mS, 0.75f, 2.8f, 0.75f);
        mat_trans(&mT, g_pillars[i].x, 0.6f, g_pillars[i].z);
        mat_mul(&mW, &mS, &mT);
        dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
        dev->lpVtbl->DrawIndexedPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, cube_vb, 0u, 24u,
                                            (uint16_t *)g_cube_idx, 36u, 0u);
        tris += 12u;
    }

    /* 3. 16 Autonomous 3D Boids (oriented to velocity vector) */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_NONE);
    for (uint32_t i = 0u; i < NUM_BOIDS; i++) {
        VEC3 f = vec3_norm(g_boids[i].vel);
        VEC3 r = vec3_norm(vec3_cross((VEC3){ 0.0f, 1.0f, 0.0f }, f));
        VEC3 u = vec3_cross(f, r);
        mat_ident(&mW);
        mW._11 = r.x; mW._12 = r.y; mW._13 = r.z;
        mW._21 = u.x; mW._22 = u.y; mW._23 = u.z;
        mW._31 = f.x; mW._32 = f.y; mW._33 = f.z;
        mW._41 = g_boids[i].pos.x;
        mW._42 = g_boids[i].pos.y;
        mW._43 = g_boids[i].pos.z;
        dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
        dev->lpVtbl->DrawPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, boid_vb, 0u, 18u, 0u);
        tris += 6u;
    }

    /* 4. Additive-blended Firework Rockets & Billboard Particles */
    uint32_t pv = 0u;
    for (uint32_t s = 0u; s < MAX_FW_BURSTS; s++) {
        const FW_BURST *fw = &g_fw[s];
        if (fw->state == 1u) {
            VEC3 p = fw->rpos;
            float sz = 0.55f;
            uint32_t col = 0xFFFFEEAAu;
            VEC3 p0 = { p.x - right.x * sz + cup.x * sz, p.y - right.y * sz + cup.y * sz, p.z - right.z * sz + cup.z * sz };
            VEC3 p1 = { p.x + right.x * sz + cup.x * sz, p.y + right.y * sz + cup.y * sz, p.z + right.z * sz + cup.z * sz };
            VEC3 p2 = { p.x + right.x * sz - cup.x * sz, p.y + right.y * sz - cup.y * sz, p.z + right.z * sz - cup.z * sz };
            VEC3 p3 = { p.x - right.x * sz - cup.x * sz, p.y - right.y * sz - cup.y * sz, p.z - right.z * sz - cup.z * sz };
            g_part_batch[pv++] = (PART_VERT){ p0.x, p0.y, p0.z, col, 0.0f, 0.0f };
            g_part_batch[pv++] = (PART_VERT){ p1.x, p1.y, p1.z, col, 1.0f, 0.0f };
            g_part_batch[pv++] = (PART_VERT){ p2.x, p2.y, p2.z, col, 1.0f, 1.0f };
            g_part_batch[pv++] = (PART_VERT){ p0.x, p0.y, p0.z, col, 0.0f, 0.0f };
            g_part_batch[pv++] = (PART_VERT){ p2.x, p2.y, p2.z, col, 1.0f, 1.0f };
            g_part_batch[pv++] = (PART_VERT){ p3.x, p3.y, p3.z, col, 0.0f, 1.0f };
        } else if (fw->state == 2u) {
            for (uint32_t i = 0u; i < PARTS_PER_FW; i++) {
                if (fw->p[i].life <= 0.0f) continue;
                float a = clampf(fw->p[i].life / fw->p[i].max_life, 0.0f, 1.0f);
                uint32_t ia = (uint32_t)(a * 255.0f);
                uint32_t col = (ia << 24) | (fw->p[i].rgb & 0x00FFFFFFu);
                float sz = 0.35f + 0.45f * a;
                VEC3 p = fw->p[i].pos;
                VEC3 p0 = { p.x - right.x * sz + cup.x * sz, p.y - right.y * sz + cup.y * sz, p.z - right.z * sz + cup.z * sz };
                VEC3 p1 = { p.x + right.x * sz + cup.x * sz, p.y + right.y * sz + cup.y * sz, p.z + right.z * sz + cup.z * sz };
                VEC3 p2 = { p.x + right.x * sz - cup.x * sz, p.y + right.y * sz - cup.y * sz, p.z + right.z * sz - cup.z * sz };
                VEC3 p3 = { p.x - right.x * sz - cup.x * sz, p.y - right.y * sz - cup.y * sz, p.z - right.z * sz - cup.z * sz };
                g_part_batch[pv++] = (PART_VERT){ p0.x, p0.y, p0.z, col, 0.0f, 0.0f };
                g_part_batch[pv++] = (PART_VERT){ p1.x, p1.y, p1.z, col, 1.0f, 0.0f };
                g_part_batch[pv++] = (PART_VERT){ p2.x, p2.y, p2.z, col, 1.0f, 1.0f };
                g_part_batch[pv++] = (PART_VERT){ p0.x, p0.y, p0.z, col, 0.0f, 0.0f };
                g_part_batch[pv++] = (PART_VERT){ p2.x, p2.y, p2.z, col, 1.0f, 1.0f };
                g_part_batch[pv++] = (PART_VERT){ p3.x, p3.y, p3.z, col, 0.0f, 1.0f };
            }
        }
    }
    if (pv > 0u) {
        mat_ident(&mW);
        dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_LIGHTING, 0u);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 0u);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SRCBLEND, HX_D3DBLEND_SRCALPHA);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_DESTBLEND, HX_D3DBLEND_ONE);
        dev->lpVtbl->SetTexture(dev, 0u, tex_glow);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAOP, HX_D3DTOP_MODULATE);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAARG1, HX_D3DTA_TEXTURE);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAARG2, HX_D3DTA_DIFFUSE);
        dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLELIST, FVF_PART, g_part_batch, pv, 0u);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
        dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
        tris += pv / 3u;
    }

    dev->lpVtbl->EndScene(dev);
    return tris;
}

/* --------------------------------------------------------------------------
 * Entry Point
 * -------------------------------------------------------------------------- */
int32_t HX_STDCALL main(void) {
    g_hIn = GetStdHandle(STD_INPUT_HANDLE);
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    parse_cli();

    g_hLog = CreateFileA(g_log_path, GENERIC_WRITE, 0u, HX_NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);

    HX_LARGE_INTEGER qpf;
    qpf.QuadPart = 1193180;
    QueryPerformanceFrequency(&qpf);
    g_qpf = (uint64_t)qpf.QuadPart;
    g_qpf_us = (uint32_t)hx_udiv64_32(g_qpf, 1000000u);
    if (g_qpf_us == 0u) g_qpf_us = 1u;

    const char *dev_name = (g_dev_mode == DEV_V2) ? "v2" : (g_dev_mode == DEV_SW) ? "sw" : "nv11";
    const char *bgm_name = (g_bgm_mode == BGM_MIDI) ? "midi" : (g_bgm_mode == BGM_OFF) ? "off" : "pcm";

    log_str("=== HX-DOS-X DEMO3D (Phase 4D 3D+GUS Stability Gate) ===\r\n");
    log_str("  DEV="); log_str(dev_name);
    log_str(" RES="); log_u32(g_res_w); log_str("x"); log_u32(g_res_h); log_str("x"); log_u32(g_res_bpp);
    log_str(" BGM="); log_str(bgm_name);
    log_str(" SEC="); log_u32(g_run_sec);
    log_str(" VSYNC="); log_u32(g_use_vsync);
    log_str("\r\n");

    if (g_dev_mode == DEV_V2 && (g_res_bpp != 16u || g_res_w > 800u)) {
        log_str("DEMO3D_RESULT=FAIL (Voodoo2 supports 640x480x16 or 800x600x16 only)\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    SetEnvironmentVariableA("HX_D3D", dev_name);

    D3D_DD7 *dd7 = HX_NULL;
    if (DirectDrawCreateEx(HX_NULL, (void **)&dd7, &HX_IID_IDirectDraw7, HX_NULL) != HX_DD_OK || !dd7) {
        log_str("DEMO3D_RESULT=FAIL (DirectDrawCreateEx)\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    dd7->lpVtbl->SetCooperativeLevel(dd7, HX_NULL, HX_DDSCL_EXCLUSIVE | HX_DDSCL_FULLSCREEN);
    if (dd7->lpVtbl->SetDisplayMode(dd7, g_res_w, g_res_h, g_res_bpp, 0u, 0u) != HX_DD_OK) {
        log_str("DEMO3D_RESULT=FAIL (SetDisplayMode)\r\n");
        dd7->lpVtbl->Release(dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    HX_ID3D7 *d3d7 = HX_NULL;
    if (dd7->lpVtbl->QueryInterface(dd7, &HX_IID_IDirect3D7, (void **)&d3d7) != HX_S_OK || !d3d7) {
        log_str("DEMO3D_RESULT=FAIL (QI IDirect3D7)\r\n");
        dd7->lpVtbl->RestoreDisplayMode(dd7);
        dd7->lpVtbl->Release(dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    /* Create flipping primary + backbuffer */
    HX_DDSURFACEDESC2 psd;
    zero_mem(&psd, sizeof(psd));
    psd.dwSize = sizeof(psd);
    psd.dwFlags = HX_DDSD_CAPS | HX_DDSD_BACKBUFFERCOUNT;
    psd.ddsCaps.dwCaps = HX_DDSCAPS_PRIMARYSURFACE | HX_DDSCAPS_FLIP | HX_DDSCAPS_COMPLEX | HX_DDSCAPS_3DDEVICE;
    psd.dwBackBufferCount = 1u;
    HX_DDS7 *primary = HX_NULL, *back = HX_NULL, *zbuf = HX_NULL;
    if (dd7->lpVtbl->CreateSurface(dd7, &psd, (void **)&primary, HX_NULL) != HX_DD_OK) {
        log_str("DEMO3D_RESULT=FAIL (CreatePrimary)\r\n");
        d3d7->lpVtbl->Release(d3d7);
        dd7->lpVtbl->RestoreDisplayMode(dd7);
        dd7->lpVtbl->Release(dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    HX_DDSCAPS2 bc = { HX_DDSCAPS_BACKBUFFER, 0u, 0u, 0u };
    primary->lpVtbl->GetAttachedSurface(primary, &bc, (void **)&back);

    if (g_dev_mode == DEV_SW) {
        HX_DDSURFACEDESC2 zsd;
        zero_mem(&zsd, sizeof(zsd));
        zsd.dwSize = sizeof(zsd);
        zsd.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
        zsd.dwWidth = g_res_w; zsd.dwHeight = g_res_h;
        zsd.ddsCaps.dwCaps = HX_DDSCAPS_ZBUFFER | HX_DDSCAPS_SYSTEMMEMORY;
        zsd.ddpfPixelFormat.dwSize = 32u;
        zsd.ddpfPixelFormat.dwFlags = HX_DDPF_ZBUFFER;
        zsd.ddpfPixelFormat.dwRGBBitCount = (g_res_bpp == 32u) ? 32u : 16u;
        zsd.ddpfPixelFormat.dwRBitMask = (g_res_bpp == 32u) ? 0x00FFFFFFu : 0x0000FFFFu;
        if (dd7->lpVtbl->CreateSurface(dd7, &zsd, (void **)&zbuf, HX_NULL) == HX_DD_OK && zbuf) {
            back->lpVtbl->AddAttachedSurface(back, zbuf);
        }
    }

    const hx_guid_t *dev_guid = (g_dev_mode == DEV_SW) ? &HX_IID_IDirect3DRGBDevice
                              : (g_dev_mode == DEV_V2) ? &HX_IID_IDirect3DHALDevice
                                                       : &HX_IID_IDirect3DTnLHalDevice;
    HX_ID3DDEVICE7 *dev = HX_NULL;
    uint32_t cd_hr = d3d7->lpVtbl->CreateDevice(d3d7, dev_guid, back, &dev);
    if (cd_hr != HX_D3D_OK || !dev) {
        log_str("DEMO3D_RESULT=FAIL (CreateDevice hr="); log_hex8(cd_hr); log_str(")\r\n");
        if (zbuf) zbuf->lpVtbl->Release(zbuf);
        if (back) back->lpVtbl->Release(back);
        primary->lpVtbl->Release(primary);
        d3d7->lpVtbl->Release(d3d7);
        dd7->lpVtbl->RestoreDisplayMode(dd7);
        dd7->lpVtbl->Release(dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    HX_D3DVIEWPORT7 vp = { 0u, 0u, g_res_w, g_res_h, 0.0f, 1.0f };
    dev->lpVtbl->SetViewport(dev, &vp);

    /* Moonlight directional light + material */
    HX_D3DLIGHT7 l0;
    zero_mem(&l0, sizeof(l0));
    l0.dltType = HX_D3DLIGHT_DIRECTIONAL;
    l0.dcvDiffuse.r = 0.45f; l0.dcvDiffuse.g = 0.52f; l0.dcvDiffuse.b = 0.72f;
    l0.dvDirection.x = 0.35f; l0.dvDirection.y = -0.75f; l0.dvDirection.z = 0.45f;
    dev->lpVtbl->SetLight(dev, 0u, &l0);
    dev->lpVtbl->LightEnable(dev, 0u, 1);
    dev->lpVtbl->LightEnable(dev, 1u, 1);
    dev->lpVtbl->LightEnable(dev, 2u, 1);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_AMBIENT, 0x00303848u);

    HX_D3DMATERIAL7 mat;
    zero_mem(&mat, sizeof(mat));
    mat.diffuse.r = mat.diffuse.g = mat.diffuse.b = mat.diffuse.a = 1.0f;
    mat.ambient.r = mat.ambient.g = mat.ambient.b = 0.8f;
    dev->lpVtbl->SetMaterial(dev, &mat);

    HX_DDS7 *tex_floor = create_tex565(dd7, 0u);
    HX_DDS7 *tex_lmap  = create_tex565(dd7, 1u);
    HX_DDS7 *tex_cryst = create_tex565(dd7, 2u);
    HX_DDS7 *tex_glow  = create_glow_tex4444(dd7);
    HX_ID3DVB7 *floor_vb = build_floor_vb(d3d7);
    HX_ID3DVB7 *cube_vb  = build_cube_vb(d3d7);
    HX_ID3DVB7 *boid_vb  = build_boid_vb(d3d7);

    init_boids();
    zero_mem(g_fw, sizeof(g_fw));

    /* Silent display-sync settle (let monitor finish VGA sync before starting audio) */
    uint32_t flip_flags = g_use_vsync ? HX_DDFLIP_WAIT : HX_DDFLIP_NOVSYNC;
    float cam_yaw = 0.4f, cam_h = 5.4f;
    for (uint32_t i = 0u; i < 2u; i++) {
        (void)render_frame(dev, floor_vb, cube_vb, boid_vb, tex_floor, tex_lmap, tex_cryst, tex_glow, 0.0f, cam_yaw, cam_h);
        primary->lpVtbl->Flip(primary, HX_NULL, HX_DDFLIP_WAIT);
    }
    if (g_settle_ms > 0u) Sleep(g_settle_ms);

    init_audio();
    start_bgm();

    uint64_t t_start = qpc_now();
    uint64_t t_prev = t_start;
    uint64_t target_ticks = (uint64_t)g_run_sec * g_qpf;
    uint32_t frames = 0u;
    uint32_t min_us = 0xFFFFFFFFu, max_us = 0u;
    uint64_t sum_us = 0u, tris_total = 0u;
    float sim_t = 0.0f;

    while (!g_key_esc) {
        uint64_t now = qpc_now();
        if (now - t_start >= target_ticks) break;

        uint32_t dt_us = qpc_to_us(now - t_prev);
        t_prev = now;
        if (dt_us > 100000u) dt_us = 100000u;
        float dt = (float)dt_us * 1e-6f;
        sim_t += dt;

        poll_input();
        if (g_key_left)  cam_yaw -= dt * 1.4f;
        if (g_key_right) cam_yaw += dt * 1.4f;
        if (g_key_up)    cam_h = clampf(cam_h + dt * 3.5f, 1.5f, 11.0f);
        if (g_key_down)  cam_h = clampf(cam_h - dt * 3.5f, 1.5f, 11.0f);
        if (g_key_space_req) { g_key_space_req = 0u; spawn_firework(1u); }
        if (g_key_mute_req) {
            g_key_mute_req = 0u;
            g_bgm_muted ^= 1u;
            if (g_bgm_mode == BGM_PCM && g_pBgmBuf) {
                VTBL(g_pBgmBuf, DSB_VTBL)->SetVolume(g_pBgmBuf, g_bgm_muted ? -10000 : BGM_VOL_MB);
            } else if (g_bgm_mode == BGM_MIDI && g_hmo && g_bgm_muted) {
                midiOutReset(g_hmo);
            }
        }

        step_boids(dt, sim_t);
        step_fireworks(dt);
        pump_bgm(dt_us);

        uint64_t rf0 = qpc_now();
        uint32_t ftris = render_frame(dev, floor_vb, cube_vb, boid_vb,
                                      tex_floor, tex_lmap, tex_cryst, tex_glow,
                                      sim_t, cam_yaw + sim_t * 0.22f, cam_h);
        primary->lpVtbl->Flip(primary, HX_NULL, flip_flags);
        uint32_t fus = qpc_to_us(qpc_now() - rf0);

        if (fus < min_us) min_us = fus;
        if (fus > max_us) max_us = fus;
        sum_us += fus;
        tris_total += ftris;
        frames++;
    }

    uint32_t total_ms = qpc_to_us(qpc_now() - t_start) / 1000u;
    uint32_t avg_us = frames ? (uint32_t)hx_udiv64_32(sum_us, frames) : 0u;
    uint32_t fps_x10 = total_ms ? (uint32_t)hx_udiv64_32((uint64_t)frames * 10000u, total_ms) : 0u;
    uint32_t hw_ok = 1u;

    stop_audio();

    log_str("  FRAMES="); log_u32(frames);
    log_str(" ELAPSED_MS="); log_u32(total_ms);
    log_str(" FPS_X10="); log_u32(fps_x10);
    log_str("\r\n");
    log_str("  FRAME_US min="); log_u32((min_us == 0xFFFFFFFFu) ? 0u : min_us);
    log_str(" avg="); log_u32(avg_us);
    log_str(" max="); log_u32(max_us);
    log_str(" TRIS="); log_u32((uint32_t)tris_total);
    log_str("\r\n");
    log_str("  FW_BURSTS="); log_u32(g_fw_total);
    log_str(" SFX_L="); log_u32(g_sfx_launches);
    log_str(" SFX_E="); log_u32(g_sfx_exps);
    log_str(" BGM_BYTES="); log_u32((uint32_t)g_bgm_total_bytes);
    log_str(" MIDI_EV="); log_u32(g_midi_events);
    log_str("\r\n");

    if (g_dev_mode == DEV_NV11) {
        HX_D3D7_NV11_HWINFO hi;
        zero_mem(&hi, sizeof(hi));
        dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_NV11_HW, &hi, sizeof(hi));
        log_str("  NV11_HW fifoDw="); log_u32(hi.fifo_dwords);
        log_str(" trisOut="); log_u32(hi.tris_out);
        log_str(" texUp="); log_u32(hi.tex_uploads);
        log_str(" PGRAPH_INTR="); log_hex8(hi.pgraph_intr);
        log_str("\r\n");
        if (hi.pgraph_intr != 0u || hi.tris_out == 0u) hw_ok = 0u;
    } else if (g_dev_mode == DEV_V2) {
        HX_D3D7_V2_HWINFO vi;
        zero_mem(&vi, sizeof(vi));
        dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_V2_HW, &vi, sizeof(vi));
        log_str("  V2_HW CLK="); log_u32(vi.grx_clk_mhz);
        log_str("MHz HOLES="); log_u32(vi.cmdfifo_holes);
        log_str(" SWAPS="); log_u32(vi.swaps);
        log_str(" trisOut="); log_u32(vi.fbi_tris_out);
        log_str("\r\n");
        if (vi.cmdfifo_holes != 0u || vi.fbi_tris_out == 0u) hw_ok = 0u;
    } else {
        HX_D3D7_STATS st;
        zero_mem(&st, sizeof(st));
        dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_STATS, &st, sizeof(st));
        log_str("  SW_STATS drawn="); log_u32(st.tris_drawn);
        log_str(" FAULT="); log_u32(st.faulted);
        log_str("\r\n");
        if (st.faulted != 0u || st.tris_drawn == 0u) hw_ok = 0u;
    }

    if (boid_vb) boid_vb->lpVtbl->Release(boid_vb);
    if (cube_vb) cube_vb->lpVtbl->Release(cube_vb);
    if (floor_vb) floor_vb->lpVtbl->Release(floor_vb);
    if (tex_glow) tex_glow->lpVtbl->Release(tex_glow);
    if (tex_cryst) tex_cryst->lpVtbl->Release(tex_cryst);
    if (tex_lmap) tex_lmap->lpVtbl->Release(tex_lmap);
    if (tex_floor) tex_floor->lpVtbl->Release(tex_floor);
    dev->lpVtbl->Release(dev);
    if (zbuf) zbuf->lpVtbl->Release(zbuf);
    if (back) back->lpVtbl->Release(back);
    primary->lpVtbl->Release(primary);
    d3d7->lpVtbl->Release(d3d7);
    dd7->lpVtbl->RestoreDisplayMode(dd7);
    dd7->lpVtbl->Release(dd7);

    uint32_t pass = (hw_ok && frames > 0u) ? 1u : 0u;
    log_str("DEMO3D_RESULT="); log_str(pass ? "PASS\r\n" : "FAIL\r\n");
    if (g_hLog != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(g_hLog);
        CloseHandle(g_hLog);
    }
    ExitProcess(pass ? 0u : 1u);
}
