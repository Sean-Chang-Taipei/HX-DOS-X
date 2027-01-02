/*
 * HX-DOS-X DirectX 7 SDK Compatibility Test: DX7BOIDS.EXE
 *
 * Clean-room freestanding adaptation structured around the classic DirectX 7 SDK
 * `boids` sample callback lifecycle (App_InitDeviceObjects, App_FrameMove,
 * App_Render, App_DeleteDeviceObjects), with zero Win32 GUI/d3dframe/CRT/libgcc/libm.
 *
 * Features exercised (~2,700 tris/frame across SW-RGB / Voodoo2 / GeForce2 MX NV11):
 *   - 24 autonomous Reynolds-flocking 3D birds (animated wing flap, turn-bank roll,
 *     4 squadron materials with specular highlights, DrawIndexedPrimitive)
 *   - 5 smooth procedural UV-spheres (12x16 = 384 tris each, 1,920 tris total in
 *     static IDirect3DVertexBuffer7): 4 metallic obstacles + 1 drifting goal orb
 *   - 16x16 reference horizon grid (512 tris) fading into Linear Vertex Fog
 *   - Specular highlights (directional sunlight + orbiting point light)
 *   - 3 camera modes (auto-cycles every 7 s or press C):
 *       0: Orbiting Flock Centroid Tracker
 *       1: Boid #0 Chase Cam
 *       2: Elevated Arena Overview
 *
 * CLI usage (single fixed mode per run):
 *   DX7BOIDS.EXE [--dev nv11|v2|sw] [--res 640|800|1024]
 *                [--sec <N>] [--settle <ms>] [--novsync] [--smoke] [--log <file>]
 *
 * Controls:
 *   C            : cycle camera mode
 *   F            : toggle linear vertex fog
 *   L            : toggle specular highlights
 *   Space        : jump goal orb to new position
 *   A/D or L/R   : manual orbit angle offset
 *   ESC          : clean exit to DOS
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero CRT, zero libgcc, zero libm, zero SSE2.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/d3d7_abi.h"

/* --------------------------------------------------------------------------
 * Win32 / DirectDraw Constants & Imports
 * -------------------------------------------------------------------------- */
#define STD_INPUT_HANDLE       ((uint32_t)-10)
#define STD_OUTPUT_HANDLE      ((uint32_t)-11)
#define INVALID_HANDLE_VALUE   ((void *)(uintptr_t)-1)
#define GENERIC_WRITE          0x40000000u
#define CREATE_ALWAYS          2u
#define FILE_ATTRIBUTE_NORMAL  0x00000080u

#define KEY_EVENT              0x0001u
#define VK_ESCAPE              0x1Bu
#define VK_SPACE               0x20u
#define VK_LEFT                0x25u
#define VK_RIGHT               0x27u

#define DEV_NV11               1u
#define DEV_V2                 2u
#define DEV_SW                 3u

#define NUM_BOIDS              24u
#define NUM_OBSTACLES          4u
#define SPHERE_STACKS          12u
#define SPHERE_SLICES          16u
#define SPHERE_VERTS           ((SPHERE_STACKS + 1u) * (SPHERE_SLICES + 1u))
#define SPHERE_INDICES         (SPHERE_STACKS * SPHERE_SLICES * 6u)
#define GRID_N                 16u
#define GRID_VERTS             ((GRID_N + 1u) * (GRID_N + 1u))
#define GRID_INDICES           (GRID_N * GRID_N * 6u)

#define FOG_COLOR_RGB          0x000A1428u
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

extern const char *HX_STDCALL GetCommandLineA(void);
extern void *   HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *hIn, uint32_t *lpCount);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *hIn, HX_INPUT_RECORD *lpBuf, uint32_t nLen, uint32_t *lpRead);
extern void *   HX_STDCALL CreateFileA(const char *name, uint32_t access, uint32_t share,
                                       void *sa, uint32_t disp, uint32_t flags, void *tmpl);
extern HX_BOOL  HX_STDCALL WriteFile(void *hFile, const void *lpBuffer, uint32_t nBytes,
                                     uint32_t *lpWritten, void *lpOverlapped);
extern HX_BOOL  HX_STDCALL FlushFileBuffers(void *hFile);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObj);
extern HX_BOOL  HX_STDCALL SetEnvironmentVariableA(const char *name, const char *val);
extern HX_BOOL  HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *lpFreq);
extern HX_BOOL  HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *lpCount);
extern void     HX_STDCALL Sleep(uint32_t dwMilliseconds);
extern void     HX_STDCALL ExitProcess(uint32_t uExitCode) __attribute__((noreturn));

extern uint32_t HX_STDCALL DirectDrawCreateEx(const hx_guid_t *lpGUID, void **lplpDD,
                                              const hx_guid_t *iid, void *pUnk);

/* Minimal DirectDraw7 COM vtable */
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
} BD_DD7_VTBL;

typedef struct { const BD_DD7_VTBL *lpVtbl; } BD_DD7;

/* --------------------------------------------------------------------------
 * Globals & App Context (SDK-style callback state)
 * -------------------------------------------------------------------------- */
typedef struct { float x, y, z; } VEC3;

typedef struct {
    VEC3  pos;
    VEC3  vel;
    float bank;
    float wing_phase;
    uint32_t squad;
} BOID;

typedef struct {
    VEC3  pos;
    float radius;
} OBSTACLE;

typedef struct {
    BD_DD7         *dd7;
    HX_ID3D7       *d3d7;
    HX_ID3DDEVICE7 *dev;
    HX_ID3DVB7     *vb_sphere;
    HX_ID3DVB7     *vb_grid;
    HX_DDS7        *tex_metal;
    HX_DDS7        *tex_grid;
    HX_DDS7        *tex_goal;

    BOID            boids[NUM_BOIDS];
    OBSTACLE        obs[NUM_OBSTACLES];
    VEC3            goal_pos;
    float           goal_timer;

    float           sim_time;
    float           cam_yaw_off;
    float           cam_timer;
    uint32_t        cam_mode;
    uint32_t        fog_en;
    uint32_t        spec_en;
    uint32_t        goal_jumps;
    uint32_t        cam_switches;
} BOIDS_APP;

static void       *g_hIn = HX_NULL;
static void       *g_hOut = HX_NULL;
static void       *g_hLog = INVALID_HANDLE_VALUE;
static uint64_t    g_qpf = 1193180u;
static uint32_t    g_qpf_us = 1u;

static uint32_t    g_dev_mode = DEV_NV11;
static uint32_t    g_res_w = 640u, g_res_h = 480u, g_res_bpp = 16u;
static uint32_t    g_run_sec = 20u;
static uint32_t    g_settle_ms = 3000u;
static uint32_t    g_use_vsync = 1u;
static const char *g_log_path = HX_NULL;
static char        g_log_buf[64];

static uint32_t    g_key_esc = 0u;
static uint32_t    g_key_left = 0u, g_key_right = 0u;
static uint32_t    g_key_cam_req = 0u;
static uint32_t    g_key_fog_req = 0u;
static uint32_t    g_key_spec_req = 0u;
static uint32_t    g_key_jump_req = 0u;

static uint32_t    g_rng = 0xB01D5777u;

static uint16_t    g_sphere_idx[SPHERE_INDICES];
static uint16_t    g_grid_idx[GRID_INDICES];
static HX_D3DVERTEX g_boid_dyn[16];

/* --------------------------------------------------------------------------
 * Freestanding Memory / String / Log / Math Helpers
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

static uint32_t f32_bits(float f) {
    union { float fv; uint32_t u; } v;
    v.fv = f;
    return v.u;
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
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g_rng = x;
    return x;
}

static float rng_f01(void) {
    return (float)(rng_next() & 0xFFFFu) * (1.0f / 65535.0f);
}

static float clampf(float x, float lo, float hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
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

HX_NO_SSE static float bd_sqrtf(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x;
    __asm__ volatile("fsqrt" : "+t"(r));
    return r;
}

static float bd_sinf(float x) {
    while (x > PI_F)  x -= TWO_PI_F;
    while (x < -PI_F) x += TWO_PI_F;
    if (x >  1.57079633f) x =  PI_F - x;
    if (x < -1.57079633f) x = -PI_F - x;
    float x2 = x * x;
    return x * (1.0f + x2 * (-0.16666667f + x2 * (0.00833333f + x2 * (-0.00019841f))));
}

static float bd_cosf(float x) {
    return bd_sinf(x + 1.57079633f);
}

static VEC3 v3_add(VEC3 a, VEC3 b) { return (VEC3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static VEC3 v3_sub(VEC3 a, VEC3 b) { return (VEC3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static VEC3 v3_mul(VEC3 a, float s) { return (VEC3){ a.x * s, a.y * s, a.z * s }; }
static float v3_dot(VEC3 a, VEC3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static VEC3 v3_cross(VEC3 a, VEC3 b) {
    return (VEC3){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static float v3_len(VEC3 v) { return bd_sqrtf(v3_dot(v, v)); }
static VEC3 v3_norm(VEC3 v) {
    float l = v3_len(v);
    return (l > 1e-5f) ? v3_mul(v, 1.0f / l) : (VEC3){ 0.0f, 0.0f, 1.0f };
}

static void mat_ident(HX_D3DMATRIX *m) {
    zero_mem(m, sizeof(*m));
    m->_11 = m->_22 = m->_33 = m->_44 = 1.0f;
}

static void mat_mul(HX_D3DMATRIX *out, const HX_D3DMATRIX *a, const HX_D3DMATRIX *b) {
    const float *pa = &a->_11, *pb = &b->_11;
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

static void mat_scale_trans(HX_D3DMATRIX *m, float s, VEC3 p) {
    mat_ident(m);
    m->_11 = s; m->_22 = s; m->_33 = s;
    m->_41 = p.x; m->_42 = p.y; m->_43 = p.z;
}

static void mat_rot_z(HX_D3DMATRIX *m, float a) {
    float c = bd_cosf(a), s = bd_sinf(a);
    mat_ident(m);
    m->_11 = c;  m->_12 = s;
    m->_21 = -s; m->_22 = c;
}

static void mat_lookat_lh(HX_D3DMATRIX *m, VEC3 eye, VEC3 at, VEC3 up) {
    VEC3 z = v3_norm(v3_sub(at, eye));
    VEC3 x = v3_norm(v3_cross(up, z));
    VEC3 y = v3_cross(z, x);
    mat_ident(m);
    m->_11 = x.x; m->_21 = x.y; m->_31 = x.z;
    m->_12 = y.x; m->_22 = y.y; m->_32 = y.z;
    m->_13 = z.x; m->_23 = z.y; m->_33 = z.z;
    m->_41 = -v3_dot(x, eye);
    m->_42 = -v3_dot(y, eye);
    m->_43 = -v3_dot(z, eye);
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
 * CLI & Input Polling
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
    (void)next_tok(&p, tok, sizeof(tok));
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
        } else if (str_eq_ci(tok, "--sec") && next_tok(&p, val, sizeof(val))) {
            g_run_sec = parse_u32(val, 20u);
        } else if (str_eq_ci(tok, "--settle") && next_tok(&p, val, sizeof(val))) {
            g_settle_ms = parse_u32(val, 3000u);
        } else if (str_eq_ci(tok, "--novsync")) {
            g_use_vsync = 0u;
        } else if (str_eq_ci(tok, "--smoke")) {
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
        if (g_dev_mode == DEV_V2) g_log_path = (g_res_w == 800u) ? "BOIDV280.TXT" : "BOIDV264.TXT";
        else if (g_dev_mode == DEV_SW) g_log_path = "BOIDSW64.TXT";
        else if (g_res_w == 1024u) g_log_path = "BOIDNV10.TXT";
        else if (g_res_w == 800u) g_log_path = "BOIDNV80.TXT";
        else g_log_path = "BOIDNV64.TXT";
    }
}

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
        else if (dn && (ch == 'c' || ch == 'C')) g_key_cam_req = 1u;
        else if (dn && (ch == 'f' || ch == 'F')) g_key_fog_req = 1u;
        else if (dn && (ch == 'l' || ch == 'L')) g_key_spec_req = 1u;
        else if (vk == VK_SPACE && dn) g_key_jump_req = 1u;
    }
}

/* --------------------------------------------------------------------------
 * Procedural Textures & Meshes (DX7 SDK Callback Structure)
 * -------------------------------------------------------------------------- */
static uint16_t pack565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static HX_DDS7 *create_tex565(BD_DD7 *dd7, uint32_t kind) {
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
                    /* Metallic sphere latitude/longitude bands */
                    uint32_t band = ((y >> 3) ^ (x >> 3)) & 1u;
                    uint32_t stripe = ((y & 7u) == 0u || (x & 15u) == 0u);
                    if (stripe) row[x] = pack565(220u, 232u, 248u);
                    else if (band) row[x] = pack565(120u, 145u, 175u);
                    else row[x] = pack565(82u, 102u, 130u);
                } else if (kind == 1u) {
                    /* Twilight horizon grid */
                    uint32_t bx = x & 31u, by = y & 31u;
                    uint32_t line = (bx <= 1u || by <= 1u);
                    if (line) row[x] = pack565(58u, 128u, 210u);
                    else row[x] = pack565(22u, 36u, 64u);
                } else {
                    /* Radiant golden goal orb */
                    uint32_t p = ((x >> 2) + (y >> 2)) & 1u;
                    row[x] = p ? pack565(255u, 232u, 96u) : pack565(240u, 160u, 32u);
                }
            }
        }
        s->lpVtbl->Unlock(s, HX_NULL);
    }
    return s;
}

static HX_ID3DVB7 *build_sphere_vb(HX_ID3D7 *d3d7) {
    HX_D3DVERTEXBUFFERDESC vbd = { sizeof(vbd), HX_D3DVBCAPS_SYSTEMMEMORY, HX_D3DFVF_VERTEX, SPHERE_VERTS };
    HX_ID3DVB7 *vb = HX_NULL;
    if (d3d7->lpVtbl->CreateVertexBuffer(d3d7, &vbd, &vb, 0u) != HX_D3D_OK) return HX_NULL;
    void *ptr = HX_NULL;
    if (vb->lpVtbl->Lock(vb, 0u, &ptr, HX_NULL) == HX_DD_OK && ptr) {
        HX_D3DVERTEX *v = (HX_D3DVERTEX *)ptr;
        for (uint32_t st = 0u; st <= SPHERE_STACKS; st++) {
            float vf = (float)st / (float)SPHERE_STACKS;
            float phi = vf * PI_F;
            float sy = bd_cosf(phi);
            float sr = bd_sinf(phi);
            for (uint32_t sl = 0u; sl <= SPHERE_SLICES; sl++) {
                float uf = (float)sl / (float)SPHERE_SLICES;
                float th = uf * TWO_PI_F;
                float nx = sr * bd_cosf(th);
                float nz = sr * bd_sinf(th);
                HX_D3DVERTEX *p = &v[st * (SPHERE_SLICES + 1u) + sl];
                p->x = nx; p->y = sy; p->z = nz;
                p->nx = nx; p->ny = sy; p->nz = nz;
                p->tu = uf; p->tv = vf;
            }
        }
        vb->lpVtbl->Unlock(vb);
    }
    uint32_t k = 0u;
    for (uint32_t st = 0u; st < SPHERE_STACKS; st++) {
        for (uint32_t sl = 0u; sl < SPHERE_SLICES; sl++) {
            uint16_t i0 = (uint16_t)(st * (SPHERE_SLICES + 1u) + sl);
            uint16_t i1 = (uint16_t)(i0 + 1u);
            uint16_t i2 = (uint16_t)(i0 + (SPHERE_SLICES + 1u));
            uint16_t i3 = (uint16_t)(i2 + 1u);
            g_sphere_idx[k++] = i0; g_sphere_idx[k++] = i2; g_sphere_idx[k++] = i1;
            g_sphere_idx[k++] = i1; g_sphere_idx[k++] = i2; g_sphere_idx[k++] = i3;
        }
    }
    return vb;
}

static HX_ID3DVB7 *build_grid_vb(HX_ID3D7 *d3d7) {
    HX_D3DVERTEXBUFFERDESC vbd = { sizeof(vbd), HX_D3DVBCAPS_SYSTEMMEMORY, HX_D3DFVF_VERTEX, GRID_VERTS };
    HX_ID3DVB7 *vb = HX_NULL;
    if (d3d7->lpVtbl->CreateVertexBuffer(d3d7, &vbd, &vb, 0u) != HX_D3D_OK) return HX_NULL;
    void *ptr = HX_NULL;
    if (vb->lpVtbl->Lock(vb, 0u, &ptr, HX_NULL) == HX_DD_OK && ptr) {
        HX_D3DVERTEX *v = (HX_D3DVERTEX *)ptr;
        float span = 64.0f, half = span * 0.5f, inv = 1.0f / (float)GRID_N;
        for (uint32_t gz = 0u; gz <= GRID_N; gz++) {
            float fz = (float)gz * inv;
            for (uint32_t gx = 0u; gx <= GRID_N; gx++) {
                float fx = (float)gx * inv;
                HX_D3DVERTEX *p = &v[gz * (GRID_N + 1u) + gx];
                p->x = fx * span - half;
                p->y = -8.5f;
                p->z = fz * span - half;
                p->nx = 0.0f; p->ny = 1.0f; p->nz = 0.0f;
                p->tu = fx * 8.0f; p->tv = fz * 8.0f;
            }
        }
        vb->lpVtbl->Unlock(vb);
    }
    uint32_t k = 0u;
    for (uint32_t gz = 0u; gz < GRID_N; gz++) {
        for (uint32_t gx = 0u; gx < GRID_N; gx++) {
            uint16_t i0 = (uint16_t)(gz * (GRID_N + 1u) + gx);
            uint16_t i1 = (uint16_t)(i0 + 1u);
            uint16_t i2 = (uint16_t)(i0 + (GRID_N + 1u));
            uint16_t i3 = (uint16_t)(i2 + 1u);
            g_grid_idx[k++] = i0; g_grid_idx[k++] = i2; g_grid_idx[k++] = i1;
            g_grid_idx[k++] = i1; g_grid_idx[k++] = i2; g_grid_idx[k++] = i3;
        }
    }
    return vb;
}

/* Sculpted bird mesh (16 verts, 12 tris, animated wing tip height `flap_y`) */
static const uint16_t g_boid_idx[36] = {
    /* Body prism + nose */
    0, 1, 2,   0, 2, 3,   0, 3, 4,   0, 4, 1,
    /* Left swept wing (upper & lower) */
    5, 6, 7,   5, 7, 6,
    /* Right swept wing (upper & lower) */
    8, 9,10,   8,10, 9,
    /* Tail fin (left/right V-tail) */
   11,12,13,  11,13,12,
   11,14,15,  11,15,14
};

static void fill_boid_mesh(float flap_y) {
    /* Nose +Z, tail -Z */
    g_boid_dyn[0]  = (HX_D3DVERTEX){  0.00f,  0.00f,  1.20f,  0.0f,  0.2f,  0.9f, 0.5f, 0.0f };
    g_boid_dyn[1]  = (HX_D3DVERTEX){ -0.22f,  0.14f, -0.55f, -0.6f,  0.8f,  0.0f, 0.0f, 1.0f };
    g_boid_dyn[2]  = (HX_D3DVERTEX){  0.22f,  0.14f, -0.55f,  0.6f,  0.8f,  0.0f, 1.0f, 1.0f };
    g_boid_dyn[3]  = (HX_D3DVERTEX){  0.22f, -0.14f, -0.55f,  0.6f, -0.8f,  0.0f, 1.0f, 1.0f };
    g_boid_dyn[4]  = (HX_D3DVERTEX){ -0.22f, -0.14f, -0.55f, -0.6f, -0.8f,  0.0f, 0.0f, 1.0f };
    /* Left wing */
    g_boid_dyn[5]  = (HX_D3DVERTEX){ -0.18f,  0.06f,  0.35f,  0.0f,  1.0f,  0.0f, 0.2f, 0.2f };
    g_boid_dyn[6]  = (HX_D3DVERTEX){ -1.45f,  flap_y,-0.45f, -0.2f,  0.95f, 0.0f, 0.0f, 1.0f };
    g_boid_dyn[7]  = (HX_D3DVERTEX){ -0.20f,  0.04f, -0.60f,  0.0f,  1.0f,  0.0f, 0.5f, 0.8f };
    /* Right wing */
    g_boid_dyn[8]  = (HX_D3DVERTEX){  0.18f,  0.06f,  0.35f,  0.0f,  1.0f,  0.0f, 0.8f, 0.2f };
    g_boid_dyn[9]  = (HX_D3DVERTEX){  0.20f,  0.04f, -0.60f,  0.0f,  1.0f,  0.0f, 0.5f, 0.8f };
    g_boid_dyn[10] = (HX_D3DVERTEX){  1.45f,  flap_y,-0.45f,  0.2f,  0.95f, 0.0f, 1.0f, 1.0f };
    /* V-Tail */
    g_boid_dyn[11] = (HX_D3DVERTEX){  0.00f,  0.02f, -0.50f,  0.0f,  0.8f, -0.5f, 0.5f, 0.2f };
    g_boid_dyn[12] = (HX_D3DVERTEX){ -0.45f,  0.32f, -1.05f, -0.5f,  0.7f, -0.5f, 0.0f, 1.0f };
    g_boid_dyn[13] = (HX_D3DVERTEX){ -0.05f,  0.00f, -0.95f,  0.0f,  0.5f, -0.8f, 0.5f, 1.0f };
    g_boid_dyn[14] = (HX_D3DVERTEX){  0.05f,  0.00f, -0.95f,  0.0f,  0.5f, -0.8f, 0.5f, 1.0f };
    g_boid_dyn[15] = (HX_D3DVERTEX){  0.45f,  0.32f, -1.05f,  0.5f,  0.7f, -0.5f, 1.0f, 1.0f };
}

/* --------------------------------------------------------------------------
 * DX7 SDK-Style Application Callbacks
 * -------------------------------------------------------------------------- */
static void jump_goal(BOIDS_APP *app) {
    float a = rng_f01() * TWO_PI_F;
    float r = 5.0f + rng_f01() * 8.0f;
    app->goal_pos.x = bd_cosf(a) * r;
    app->goal_pos.y = 0.0f + (rng_f01() - 0.5f) * 6.5f;
    app->goal_pos.z = bd_sinf(a) * r;
    app->goal_timer = 5.0f;
    app->goal_jumps++;
}

static uint32_t App_InitDeviceObjects(BOIDS_APP *app) {
    app->tex_metal = create_tex565(app->dd7, 0u);
    app->tex_grid  = create_tex565(app->dd7, 1u);
    app->tex_goal  = create_tex565(app->dd7, 2u);
    app->vb_sphere = build_sphere_vb(app->d3d7);
    app->vb_grid   = build_grid_vb(app->d3d7);
    if (!app->vb_sphere || !app->vb_grid) return 0u;

    /* 4 obstacle spheres framing the flocking arena */
    app->obs[0] = (OBSTACLE){ { -6.5f,  1.2f, -6.5f }, 2.2f };
    app->obs[1] = (OBSTACLE){ {  6.5f, -1.0f, -6.5f }, 2.0f };
    app->obs[2] = (OBSTACLE){ { -6.5f, -0.8f,  6.5f }, 2.1f };
    app->obs[3] = (OBSTACLE){ {  6.5f,  1.6f,  6.5f }, 2.3f };

    app->goal_pos = (VEC3){ 8.0f, 1.5f, 0.0f };
    app->goal_timer = 4.5f;
    app->fog_en = 1u;
    app->spec_en = 1u;

    for (uint32_t i = 0u; i < NUM_BOIDS; i++) {
        float a = (float)i * (TWO_PI_F / (float)NUM_BOIDS);
        float r = 7.5f + (float)(i % 3u) * 1.4f;
        app->boids[i].pos = (VEC3){ bd_cosf(a) * r, (float)(i % 5u) * 1.1f - 2.0f, bd_sinf(a) * r };
        app->boids[i].vel = (VEC3){ -bd_sinf(a) * 6.0f, 0.0f, bd_cosf(a) * 6.0f };
        app->boids[i].bank = 0.0f;
        app->boids[i].wing_phase = (float)i * 0.85f;
        app->boids[i].squad = i & 3u;
    }

    HX_D3DVIEWPORT7 vp = { 0u, 0u, g_res_w, g_res_h, 0.0f, 1.0f };
    app->dev->lpVtbl->SetViewport(app->dev, &vp);

    HX_D3DLIGHT7 sun;
    zero_mem(&sun, sizeof(sun));
    sun.dltType = HX_D3DLIGHT_DIRECTIONAL;
    sun.dcvDiffuse.r = 0.95f; sun.dcvDiffuse.g = 0.92f; sun.dcvDiffuse.b = 0.85f;
    sun.dcvSpecular.r = 1.0f; sun.dcvSpecular.g = 0.95f; sun.dcvSpecular.b = 0.85f;
    sun.dvDirection.x = 0.45f; sun.dvDirection.y = -0.75f; sun.dvDirection.z = 0.40f;
    app->dev->lpVtbl->SetLight(app->dev, 0u, &sun);
    app->dev->lpVtbl->LightEnable(app->dev, 0u, 1);
    app->dev->lpVtbl->LightEnable(app->dev, 1u, 1);

    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_AMBIENT, 0x00283244u);
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_ZWRITEENABLE, 1u);
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_LIGHTING, 1u);
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_FOGCOLOR, FOG_COLOR_RGB);
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_FOGVERTEXMODE, HX_D3DFOG_LINEAR);
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_FOGSTART, f32_bits(22.0f));
    app->dev->lpVtbl->SetRenderState(app->dev, HX_D3DRS_FOGEND, f32_bits(62.0f));
    return 1u;
}

static void App_FrameMove(BOIDS_APP *app, float dt) {
    app->sim_time += dt;
    app->goal_timer -= dt;
    app->cam_timer += dt;
    if (app->goal_timer <= 0.0f) jump_goal(app);
    if (app->cam_timer >= 7.0f) {
        app->cam_timer = 0.0f;
        app->cam_mode = (app->cam_mode + 1u) % 3u;
        app->cam_switches++;
    }

    /* Update orbiting point light 1 */
    HX_D3DLIGHT7 pt;
    zero_mem(&pt, sizeof(pt));
    pt.dltType = HX_D3DLIGHT_POINT;
    pt.dvPosition.x = bd_cosf(app->sim_time * 1.1f) * 10.0f;
    pt.dvPosition.y = 4.0f + bd_sinf(app->sim_time * 1.7f) * 2.0f;
    pt.dvPosition.z = bd_sinf(app->sim_time * 1.1f) * 10.0f;
    pt.dcvDiffuse.r = 0.35f; pt.dcvDiffuse.g = 0.85f; pt.dcvDiffuse.b = 1.25f;
    pt.dcvSpecular.r = 0.5f; pt.dcvSpecular.g = 0.9f; pt.dcvSpecular.b = 1.0f;
    pt.dvRange = 30.0f;
    pt.dvAttenuation0 = 0.3f; pt.dvAttenuation1 = 0.06f; pt.dvAttenuation2 = 0.01f;
    app->dev->lpVtbl->SetLight(app->dev, 1u, &pt);

    /* Reynolds flocking update */
    for (uint32_t i = 0u; i < NUM_BOIDS; i++) {
        VEC3 sep = { 0, 0, 0 }, ali = { 0, 0, 0 }, coh = { 0, 0, 0 };
        uint32_t cnt = 0u;
        for (uint32_t j = 0u; j < NUM_BOIDS; j++) {
            if (i == j) continue;
            VEC3 d = v3_sub(app->boids[j].pos, app->boids[i].pos);
            float dist = v3_len(d);
            if (dist > 0.001f && dist < 6.0f) {
                ali = v3_add(ali, app->boids[j].vel);
                coh = v3_add(coh, app->boids[j].pos);
                cnt++;
                if (dist < 2.2f) {
                    sep = v3_sub(sep, v3_mul(d, (2.2f - dist) / dist));
                }
            }
        }
        VEC3 acc = { 0, 0, 0 };
        if (cnt > 0u) {
            float inv = 1.0f / (float)cnt;
            acc = v3_add(acc, v3_mul(v3_sub(v3_mul(ali, inv), app->boids[i].vel), 1.3f));
            acc = v3_add(acc, v3_mul(v3_sub(v3_mul(coh, inv), app->boids[i].pos), 0.7f));
        }
        acc = v3_add(acc, v3_mul(sep, 4.2f));
        acc = v3_add(acc, v3_mul(v3_sub(app->goal_pos, app->boids[i].pos), 1.0f));

        /* Obstacle sphere avoidance */
        for (uint32_t o = 0u; o < NUM_OBSTACLES; o++) {
            VEC3 d = v3_sub(app->boids[i].pos, app->obs[o].pos);
            float dist = v3_len(d);
            float safe = app->obs[o].radius + 2.4f;
            if (dist > 0.01f && dist < safe) {
                acc = v3_add(acc, v3_mul(d, ((safe - dist) / dist) * 10.5f));
            }
        }

        VEC3 old_v = app->boids[i].vel;
        app->boids[i].vel = v3_add(app->boids[i].vel, v3_mul(acc, dt));
        float sp = v3_len(app->boids[i].vel);
        if (sp > 9.0f) app->boids[i].vel = v3_mul(app->boids[i].vel, 9.0f / sp);
        else if (sp < 4.0f && sp > 0.01f) app->boids[i].vel = v3_mul(app->boids[i].vel, 4.0f / sp);

        /* Bank angle proportional to lateral turn acceleration */
        VEC3 side = v3_norm(v3_cross((VEC3){ 0.0f, 1.0f, 0.0f }, app->boids[i].vel));
        float lat = v3_dot(v3_sub(app->boids[i].vel, old_v), side);
        float target_bank = clampf(-lat * 1.8f, -0.95f, 0.95f);
        app->boids[i].bank += (target_bank - app->boids[i].bank) * clampf(dt * 5.0f, 0.0f, 1.0f);

        app->boids[i].pos = v3_add(app->boids[i].pos, v3_mul(app->boids[i].vel, dt));
        app->boids[i].pos.y = clampf(app->boids[i].pos.y, -5.8f, 7.5f);
        app->boids[i].wing_phase += dt * (7.5f + sp * 0.5f);
    }
}

static uint32_t App_Render(BOIDS_APP *app) {
    static const float squad_rgb[4][3] = {
        { 1.00f, 0.80f, 0.20f }, /* Gold */
        { 0.95f, 0.28f, 0.25f }, /* Crimson */
        { 0.25f, 0.72f, 1.00f }, /* Sky */
        { 0.28f, 0.95f, 0.55f }  /* Emerald */
    };
    uint32_t tris = 0u;
    HX_ID3DDEVICE7 *dev = app->dev;

    /* Compute flock centroid for camera modes */
    VEC3 cent = { 0, 0, 0 };
    for (uint32_t i = 0u; i < NUM_BOIDS; i++) cent = v3_add(cent, app->boids[i].pos);
    cent = v3_mul(cent, 1.0f / (float)NUM_BOIDS);

    VEC3 eye, at;
    float yaw = app->cam_yaw_off + app->sim_time * 0.22f;
    if (app->cam_mode == 1u) {
        /* Boid #0 chase cam */
        VEC3 f = v3_norm(app->boids[0].vel);
        eye = v3_add(v3_sub(app->boids[0].pos, v3_mul(f, 7.5f)), (VEC3){ 0.0f, 2.2f, 0.0f });
        at  = v3_add(app->boids[0].pos, v3_mul(f, 4.0f));
    } else if (app->cam_mode == 2u) {
        /* Elevated arena overview */
        eye = (VEC3){ bd_sinf(yaw) * 26.0f, 15.0f, bd_cosf(yaw) * 26.0f };
        at  = (VEC3){ 0.0f, 0.0f, 0.0f };
    } else {
        /* Orbiting flock centroid tracker */
        eye = v3_add(cent, (VEC3){ bd_sinf(yaw) * 18.0f, 5.0f, bd_cosf(yaw) * 18.0f });
        at  = cent;
    }

    HX_D3DMATRIX mV, mP, mW, mB, mO;
    mat_lookat_lh(&mV, eye, at, (VEC3){ 0.0f, 1.0f, 0.0f });
    mat_persp_lh(&mP, 1.75f, (float)g_res_w / (float)g_res_h, 0.8f, 95.0f);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_VIEW, &mV);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_PROJECTION, &mP);

    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_FOGENABLE, app->fog_en);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SPECULARENABLE, app->spec_en);

    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER, FOG_COLOR_RGB, 1.0f, 0u);
    if (dev->lpVtbl->BeginScene(dev) != HX_D3D_OK) return 0u;

    HX_D3DMATERIAL7 mat;
    zero_mem(&mat, sizeof(mat));
    mat.diffuse.r = mat.diffuse.g = mat.diffuse.b = mat.diffuse.a = 1.0f;
    mat.ambient.r = mat.ambient.g = mat.ambient.b = 0.7f;
    mat.specular.r = mat.specular.g = mat.specular.b = 0.6f;
    mat.power = 18.0f;
    dev->lpVtbl->SetMaterial(dev, &mat);

    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_MODULATE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG2, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetTextureStageState(dev, 1u, HX_D3DTSS_COLOROP, HX_D3DTOP_DISABLE);

    /* 1. Horizon reference grid (fades smoothly into linear vertex fog) */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_CCW);
    mat_ident(&mW);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
    dev->lpVtbl->SetTexture(dev, 0u, app->tex_grid);
    dev->lpVtbl->DrawIndexedPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, app->vb_grid, 0u, GRID_VERTS,
                                        g_grid_idx, GRID_INDICES, 0u);
    tris += GRID_N * GRID_N * 2u;

    /* 2. 4 metallic obstacle spheres */
    dev->lpVtbl->SetTexture(dev, 0u, app->tex_metal);
    for (uint32_t i = 0u; i < NUM_OBSTACLES; i++) {
        mat_scale_trans(&mW, app->obs[i].radius, app->obs[i].pos);
        dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
        dev->lpVtbl->DrawIndexedPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, app->vb_sphere, 0u, SPHERE_VERTS,
                                            g_sphere_idx, SPHERE_INDICES, 0u);
        tris += SPHERE_STACKS * SPHERE_SLICES * 2u;
    }

    /* 3. Glowing golden goal orb */
    mat.emissive.r = 0.55f; mat.emissive.g = 0.42f; mat.emissive.b = 0.08f;
    dev->lpVtbl->SetMaterial(dev, &mat);
    dev->lpVtbl->SetTexture(dev, 0u, app->tex_goal);
    mat_scale_trans(&mW, 0.95f + bd_sinf(app->sim_time * 4.0f) * 0.12f, app->goal_pos);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
    dev->lpVtbl->DrawIndexedPrimitiveVB(dev, HX_D3DPT_TRIANGLELIST, app->vb_sphere, 0u, SPHERE_VERTS,
                                        g_sphere_idx, SPHERE_INDICES, 0u);
    tris += SPHERE_STACKS * SPHERE_SLICES * 2u;

    /* 4. 24 flocking boids (4 squadron materials + wing flap + turn-bank roll) */
    dev->lpVtbl->SetTexture(dev, 0u, HX_NULL);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_DISABLE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_NONE);
    mat.emissive.r = mat.emissive.g = mat.emissive.b = 0.0f;
    mat.specular.r = mat.specular.g = mat.specular.b = 0.85f;
    mat.power = 24.0f;

    for (uint32_t i = 0u; i < NUM_BOIDS; i++) {
        const BOID *b = &app->boids[i];
        uint32_t sq = b->squad;
        mat.diffuse.r = squad_rgb[sq][0];
        mat.diffuse.g = squad_rgb[sq][1];
        mat.diffuse.b = squad_rgb[sq][2];
        mat.ambient.r = squad_rgb[sq][0] * 0.45f;
        mat.ambient.g = squad_rgb[sq][1] * 0.45f;
        mat.ambient.b = squad_rgb[sq][2] * 0.45f;
        dev->lpVtbl->SetMaterial(dev, &mat);

        VEC3 f = v3_norm(b->vel);
        VEC3 r = v3_norm(v3_cross((VEC3){ 0.0f, 1.0f, 0.0f }, f));
        VEC3 u = v3_cross(f, r);
        mat_ident(&mO);
        mO._11 = r.x; mO._12 = r.y; mO._13 = r.z;
        mO._21 = u.x; mO._22 = u.y; mO._23 = u.z;
        mO._31 = f.x; mO._32 = f.y; mO._33 = f.z;
        mO._41 = b->pos.x; mO._42 = b->pos.y; mO._43 = b->pos.z;
        mat_rot_z(&mB, b->bank);
        mat_mul(&mW, &mB, &mO);
        dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);

        fill_boid_mesh(bd_sinf(b->wing_phase) * 0.55f);
        dev->lpVtbl->DrawIndexedPrimitive(dev, HX_D3DPT_TRIANGLELIST, HX_D3DFVF_VERTEX,
                                          g_boid_dyn, 16u, (uint16_t *)g_boid_idx, 36u, 0u);
        tris += 12u;
    }

    dev->lpVtbl->EndScene(dev);
    return tris;
}

static void App_DeleteDeviceObjects(BOIDS_APP *app) {
    if (app->vb_grid)   { app->vb_grid->lpVtbl->Release(app->vb_grid);     app->vb_grid = HX_NULL; }
    if (app->vb_sphere) { app->vb_sphere->lpVtbl->Release(app->vb_sphere); app->vb_sphere = HX_NULL; }
    if (app->tex_goal)  { app->tex_goal->lpVtbl->Release(app->tex_goal);   app->tex_goal = HX_NULL; }
    if (app->tex_grid)  { app->tex_grid->lpVtbl->Release(app->tex_grid);   app->tex_grid = HX_NULL; }
    if (app->tex_metal) { app->tex_metal->lpVtbl->Release(app->tex_metal); app->tex_metal = HX_NULL; }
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
    log_str("=== HX-DOS-X DX7BOIDS (DX7 SDK boids Adaptation) ===\r\n");
    log_str("  DEV="); log_str(dev_name);
    log_str(" RES="); log_u32(g_res_w); log_str("x"); log_u32(g_res_h); log_str("x"); log_u32(g_res_bpp);
    log_str(" SEC="); log_u32(g_run_sec);
    log_str(" VSYNC="); log_u32(g_use_vsync);
    log_str("\r\n");

    if (g_dev_mode == DEV_V2 && (g_res_bpp != 16u || g_res_w > 800u)) {
        log_str("DX7BOIDS_RESULT=FAIL (Voodoo2 supports 640x480x16 or 800x600x16 only)\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    SetEnvironmentVariableA("HX_D3D", dev_name);

    BOIDS_APP app;
    zero_mem(&app, sizeof(app));

    if (DirectDrawCreateEx(HX_NULL, (void **)&app.dd7, &HX_IID_IDirectDraw7, HX_NULL) != HX_DD_OK || !app.dd7) {
        log_str("DX7BOIDS_RESULT=FAIL (DirectDrawCreateEx)\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    app.dd7->lpVtbl->SetCooperativeLevel(app.dd7, HX_NULL, HX_DDSCL_EXCLUSIVE | HX_DDSCL_FULLSCREEN);
    if (app.dd7->lpVtbl->SetDisplayMode(app.dd7, g_res_w, g_res_h, g_res_bpp, 0u, 0u) != HX_DD_OK) {
        log_str("DX7BOIDS_RESULT=FAIL (SetDisplayMode)\r\n");
        app.dd7->lpVtbl->Release(app.dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    if (app.dd7->lpVtbl->QueryInterface(app.dd7, &HX_IID_IDirect3D7, (void **)&app.d3d7) != HX_S_OK || !app.d3d7) {
        log_str("DX7BOIDS_RESULT=FAIL (QI IDirect3D7)\r\n");
        app.dd7->lpVtbl->RestoreDisplayMode(app.dd7);
        app.dd7->lpVtbl->Release(app.dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    HX_DDSURFACEDESC2 psd;
    zero_mem(&psd, sizeof(psd));
    psd.dwSize = sizeof(psd);
    psd.dwFlags = HX_DDSD_CAPS | HX_DDSD_BACKBUFFERCOUNT;
    psd.ddsCaps.dwCaps = HX_DDSCAPS_PRIMARYSURFACE | HX_DDSCAPS_FLIP | HX_DDSCAPS_COMPLEX | HX_DDSCAPS_3DDEVICE;
    psd.dwBackBufferCount = 1u;
    HX_DDS7 *primary = HX_NULL, *back = HX_NULL, *zbuf = HX_NULL;
    if (app.dd7->lpVtbl->CreateSurface(app.dd7, &psd, (void **)&primary, HX_NULL) != HX_DD_OK) {
        log_str("DX7BOIDS_RESULT=FAIL (CreatePrimary)\r\n");
        app.d3d7->lpVtbl->Release(app.d3d7);
        app.dd7->lpVtbl->RestoreDisplayMode(app.dd7);
        app.dd7->lpVtbl->Release(app.dd7);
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
        if (app.dd7->lpVtbl->CreateSurface(app.dd7, &zsd, (void **)&zbuf, HX_NULL) == HX_DD_OK && zbuf) {
            back->lpVtbl->AddAttachedSurface(back, zbuf);
        }
    }

    const hx_guid_t *dev_guid = (g_dev_mode == DEV_SW) ? &HX_IID_IDirect3DRGBDevice
                              : (g_dev_mode == DEV_V2) ? &HX_IID_IDirect3DHALDevice
                                                       : &HX_IID_IDirect3DTnLHalDevice;
    uint32_t cd_hr = app.d3d7->lpVtbl->CreateDevice(app.d3d7, dev_guid, back, &app.dev);
    if (cd_hr != HX_D3D_OK || !app.dev || !App_InitDeviceObjects(&app)) {
        log_str("DX7BOIDS_RESULT=FAIL (InitDevice hr="); log_hex8(cd_hr); log_str(")\r\n");
        App_DeleteDeviceObjects(&app);
        if (app.dev) app.dev->lpVtbl->Release(app.dev);
        if (zbuf) zbuf->lpVtbl->Release(zbuf);
        if (back) back->lpVtbl->Release(back);
        primary->lpVtbl->Release(primary);
        app.d3d7->lpVtbl->Release(app.d3d7);
        app.dd7->lpVtbl->RestoreDisplayMode(app.dd7);
        app.dd7->lpVtbl->Release(app.dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    uint32_t flip_flags = g_use_vsync ? HX_DDFLIP_WAIT : HX_DDFLIP_NOVSYNC;
    for (uint32_t i = 0u; i < 2u; i++) {
        (void)App_Render(&app);
        primary->lpVtbl->Flip(primary, HX_NULL, HX_DDFLIP_WAIT);
    }
    if (g_settle_ms > 0u) Sleep(g_settle_ms);

    uint64_t t_start = qpc_now(), t_prev = t_start;
    uint64_t target_ticks = (uint64_t)g_run_sec * g_qpf;
    uint32_t frames = 0u, min_us = 0xFFFFFFFFu, max_us = 0u;
    uint64_t sum_us = 0u, tris_total = 0u;

    while (!g_key_esc) {
        uint64_t now = qpc_now();
        if (now - t_start >= target_ticks) break;
        uint32_t dt_us = qpc_to_us(now - t_prev);
        t_prev = now;
        if (dt_us > 100000u) dt_us = 100000u;
        float dt = (float)dt_us * 1e-6f;

        poll_input();
        if (g_key_left)  app.cam_yaw_off -= dt * 1.5f;
        if (g_key_right) app.cam_yaw_off += dt * 1.5f;
        if (g_key_cam_req)  { g_key_cam_req = 0u; app.cam_mode = (app.cam_mode + 1u) % 3u; app.cam_timer = 0.0f; app.cam_switches++; }
        if (g_key_fog_req)  { g_key_fog_req = 0u; app.fog_en ^= 1u; }
        if (g_key_spec_req) { g_key_spec_req = 0u; app.spec_en ^= 1u; }
        if (g_key_jump_req) { g_key_jump_req = 0u; jump_goal(&app); }

        App_FrameMove(&app, dt);
        uint64_t rf0 = qpc_now();
        uint32_t ftris = App_Render(&app);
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

    log_str("  FRAMES="); log_u32(frames);
    log_str(" ELAPSED_MS="); log_u32(total_ms);
    log_str(" FPS_X10="); log_u32(fps_x10);
    log_str("\r\n");
    log_str("  FRAME_US min="); log_u32((min_us == 0xFFFFFFFFu) ? 0u : min_us);
    log_str(" avg="); log_u32(avg_us);
    log_str(" max="); log_u32(max_us);
    log_str(" TRIS="); log_u32((uint32_t)tris_total);
    log_str("\r\n");
    log_str("  FOG_EN="); log_u32(app.fog_en);
    log_str(" SPEC_EN="); log_u32(app.spec_en);
    log_str(" CAM_SW="); log_u32(app.cam_switches);
    log_str(" GOAL_JUMPS="); log_u32(app.goal_jumps);
    log_str("\r\n");

    if (g_dev_mode == DEV_NV11) {
        HX_D3D7_NV11_HWINFO hi;
        zero_mem(&hi, sizeof(hi));
        app.dev->lpVtbl->GetInfo(app.dev, HX_D3D7_DEVINFOID_NV11_HW, &hi, sizeof(hi));
        log_str("  NV11_HW fifoDw="); log_u32(hi.fifo_dwords);
        log_str(" trisOut="); log_u32(hi.tris_out);
        log_str(" texUp="); log_u32(hi.tex_uploads);
        log_str(" PGRAPH_INTR="); log_hex8(hi.pgraph_intr);
        log_str("\r\n");
        if (hi.pgraph_intr != 0u || hi.tris_out == 0u) hw_ok = 0u;
    } else if (g_dev_mode == DEV_V2) {
        HX_D3D7_V2_HWINFO vi;
        zero_mem(&vi, sizeof(vi));
        app.dev->lpVtbl->GetInfo(app.dev, HX_D3D7_DEVINFOID_V2_HW, &vi, sizeof(vi));
        log_str("  V2_HW CLK="); log_u32(vi.grx_clk_mhz);
        log_str("MHz HOLES="); log_u32(vi.cmdfifo_holes);
        log_str(" SWAPS="); log_u32(vi.swaps);
        log_str(" trisOut="); log_u32(vi.fbi_tris_out);
        log_str("\r\n");
        if (vi.cmdfifo_holes != 0u || vi.fbi_tris_out == 0u) hw_ok = 0u;
    } else {
        HX_D3D7_STATS st;
        zero_mem(&st, sizeof(st));
        app.dev->lpVtbl->GetInfo(app.dev, HX_D3D7_DEVINFOID_STATS, &st, sizeof(st));
        log_str("  SW_STATS drawn="); log_u32(st.tris_drawn);
        log_str(" FAULT="); log_u32(st.faulted);
        log_str("\r\n");
        if (st.faulted != 0u || st.tris_drawn == 0u) hw_ok = 0u;
    }

    App_DeleteDeviceObjects(&app);
    app.dev->lpVtbl->Release(app.dev);
    if (zbuf) zbuf->lpVtbl->Release(zbuf);
    if (back) back->lpVtbl->Release(back);
    primary->lpVtbl->Release(primary);
    app.d3d7->lpVtbl->Release(app.d3d7);
    app.dd7->lpVtbl->RestoreDisplayMode(app.dd7);
    app.dd7->lpVtbl->Release(app.dd7);

    uint32_t pass = (hw_ok && frames > 0u) ? 1u : 0u;
    log_str("DX7BOIDS_RESULT="); log_str(pass ? "PASS\r\n" : "FAIL\r\n");
    if (g_hLog != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(g_hLog);
        CloseHandle(g_hLog);
    }
    ExitProcess(pass ? 0u : 1u);
}
