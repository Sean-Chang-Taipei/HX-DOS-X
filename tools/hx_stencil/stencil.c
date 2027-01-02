/*
 * STENCIL.EXE - HX-DOS-X Direct3D 7 Z24S8 Stencil & StateBlock Verifier
 *
 * Strictly freestanding Win32 C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero CRT, zero libgcc, zero libm, zero SSE2.
 *
 * Usage:
 *   STENCIL.EXE [--dev nv11|sw] [--sec N] [--settle ms] [--auto] [--log <file>]
 *
 * Part 1: Deterministic 6-quadrant Z24S8 stencil + StateBlock parity sheet
 *         (Portal mask, Z-fail INCR, Wrap 0xFE->0x00->0xFF & Invert->0x00,
 *          bit-plane writemask/readmask, independent Z/S Clear, StateBlock).
 *         When running on NV11, locks backbuffer and compares pixel-by-pixel
 *         against SW-SSE1 reference and asserts PGRAPH INTR == 0.
 *
 * Part 2: Interactive 4-pass 3D Stencil Mirror Room showcase (DX7 stencilmirror
 *         pattern: floor border -> stencil mark -> inverted-Y reflection ->
 *         translucent tinted glass -> real lit cube + orbiting satellite).
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"
#include "hxdosx/d3d7_abi.h"

#define STD_INPUT_HANDLE      ((uint32_t)-10)
#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define INVALID_HANDLE_VALUE  ((void *)(uintptr_t)-1)
#define GENERIC_WRITE         0x40000000u
#define CREATE_ALWAYS         2u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u
#define MEM_COMMIT            0x00001000u
#define MEM_RESERVE           0x00002000u
#define MEM_RELEASE           0x00008000u
#define PAGE_READWRITE        0x00000004u
#define KEY_EVENT             0x0001u
#define VK_ESCAPE             0x1Bu

#define W 640u
#define H 480u

typedef struct __attribute__((packed)) {
    uint16_t EventType, Pad;
    int32_t  bKeyDown;
    uint16_t wRepeatCount, wVirtualKeyCode, wVirtualScanCode, UnicodeChar;
    uint32_t dwControlKeyState;
} ST_INPUT_RECORD;

extern void *      HX_STDCALL GetStdHandle(uint32_t n);
extern const char *HX_STDCALL GetCommandLineA(void);
extern void *      HX_STDCALL CreateFileA(const char *p, uint32_t a, uint32_t s, void *sec, uint32_t d, uint32_t at, void *t);
extern HX_BOOL     HX_STDCALL WriteFile(void *h, const void *b, uint32_t n, uint32_t *w, void *ov);
extern HX_BOOL     HX_STDCALL FlushFileBuffers(void *h);
extern HX_BOOL     HX_STDCALL CloseHandle(void *h);
extern void *      HX_STDCALL VirtualAlloc(void *a, uint32_t sz, uint32_t t, uint32_t p);
extern HX_BOOL     HX_STDCALL VirtualFree(void *a, uint32_t sz, uint32_t t);
extern HX_BOOL     HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *f);
extern HX_BOOL     HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *c);
extern HX_BOOL     HX_STDCALL GetNumberOfConsoleInputEvents(void *h, uint32_t *c);
extern HX_BOOL     HX_STDCALL ReadConsoleInputA(void *h, void *r, uint32_t l, uint32_t *rd);
extern void        HX_STDCALL Sleep(uint32_t ms);
extern void        HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));
extern uint32_t    HX_STDCALL DirectDrawCreateEx(const hx_guid_t *lpGUID, void **lplpDD, const hx_guid_t *iid, void *pUnk);

typedef struct st_dd7_vtbl {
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
} ST_DD7_VTBL;
typedef struct { const ST_DD7_VTBL *lpVtbl; } ST_DD7;

/* ============================================================================
 * Freestanding Helpers
 * ============================================================================ */
static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;

static HX_NO_SSE void st_zero(void *p, uint32_t n) { uint8_t *d = (uint8_t *)p; for (uint32_t i = 0u; i < n; i++) d[i] = 0u; }
static HX_NO_SSE uint32_t st_len(const char *s) { uint32_t n = 0u; while (s[n]) n++; return n; }
static HX_NO_SSE void st_copy(char *d, const char *s, uint32_t maxn) {
    uint32_t i = 0u;
    while (s[i] && i + 1u < maxn) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static HX_NO_SSE uint32_t st_eqi(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0u;
    }
    return (*a == '\0' && *b == '\0') ? 1u : 0u;
}
static HX_NO_SSE const char *next_arg(const char **pp, char *out, uint32_t sz) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') { *pp = p; return HX_NULL; }
    uint32_t q = 0u; if (*p == '"') { q = 1u; p++; }
    uint32_t i = 0u;
    while (*p && (q ? (*p != '"') : (*p != ' ' && *p != '\t'))) {
        if (i + 1u < sz) out[i++] = *p;
        p++;
    }
    if (q && *p == '"') p++;
    out[i] = '\0'; *pp = p; return out;
}
static HX_NO_SSE uint32_t parse_u32(const char *s) {
    uint32_t v = 0u; while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s - '0'); s++; } return v;
}
static HX_NO_SSE void log_str(const char *s) {
    uint32_t n = st_len(s), w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, n, &w, HX_NULL);
    if (g_hLog != INVALID_HANDLE_VALUE) {
        WriteFile(g_hLog, s, n, &w, HX_NULL);
        for (uint32_t i = 0u; i < n; i++) if (s[i] == '\n') { FlushFileBuffers(g_hLog); break; }
    }
}
static HX_NO_SSE void log_u32(uint32_t v) {
    char b[16], r[16]; int i = 0, j = 0;
    if (!v) b[i++] = '0';
    else { while (v) { uint32_t q = v / 10u; r[j++] = (char)('0' + (v - q * 10u)); v = q; } while (j) b[i++] = r[--j]; }
    b[i] = '\0'; log_str(b);
}
static HX_NO_SSE void log_hex8(uint32_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char b[11]; b[0] = '0'; b[1] = 'x';
    for (int i = 0; i < 8; i++) b[2 + i] = hx[(v >> (28 - i * 4)) & 0xFu];
    b[10] = '\0'; log_str(b);
}
static HX_NO_SSE uint32_t guid_eq(const hx_guid_t *a, const hx_guid_t *b) {
    const uint32_t *pa = (const uint32_t *)a, *pb = (const uint32_t *)b;
    return (pa[0] == pb[0] && pa[1] == pb[1] && pa[2] == pb[2] && pa[3] == pb[3]) ? 1u : 0u;
}
static HX_NO_SSE uint32_t udiv64_32_lo(uint64_t n, uint32_t d) {
    if (!d) return 0u;
    uint64_t q = 0u, rem = 0u;
    for (int i = 63; i >= 0; i--) {
        rem = (rem << 1) | ((n >> i) & 1u);
        if (rem >= (uint64_t)d) { rem -= (uint64_t)d; q |= (1ull << i); }
    }
    return (uint32_t)q;
}
static HX_NO_SSE uint32_t crc32_buf(const uint8_t *d, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < n; i++) {
        c ^= d[i];
        for (uint32_t b = 0u; b < 8u; b++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(c & 1u)));
    }
    return ~c;
}
static HX_NO_SSE uint32_t poll_escape(void) {
    if (!g_hIn) return 0u;
    uint32_t cnt = 0u;
    while (GetNumberOfConsoleInputEvents(g_hIn, &cnt) && cnt > 0u) {
        ST_INPUT_RECORD rec; uint32_t rd = 0u;
        if (!ReadConsoleInputA(g_hIn, &rec, 1u, &rd) || !rd) break;
        if (rec.EventType == KEY_EVENT && rec.bKeyDown) {
            if (rec.wVirtualKeyCode == VK_ESCAPE || rec.UnicodeChar != 0u) return 1u;
        }
    }
    return 0u;
}

HX_NO_SSE static float st_sin(float x) {
    float r = x;
    __asm__ volatile("fsin" : "+t"(r));
    return r;
}
HX_NO_SSE static float st_cos(float x) {
    float r = x;
    __asm__ volatile("fcos" : "+t"(r));
    return r;
}
static float st_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x;
    __asm__ volatile("fsqrt" : "+t"(r));
    return r;
}

static void mat_ident(HX_D3DMATRIX *m) { st_zero(m, sizeof(*m)); m->_11 = m->_22 = m->_33 = m->_44 = 1.0f; }
static void mat_mul(HX_D3DMATRIX *o, const HX_D3DMATRIX *a, const HX_D3DMATRIX *b) {
    HX_D3DMATRIX r;
    const float *pa = &a->_11, *pb = &b->_11;
    float *pr = &r._11;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            pr[i * 4 + j] = pa[i * 4 + 0] * pb[0 * 4 + j] + pa[i * 4 + 1] * pb[1 * 4 + j] +
                            pa[i * 4 + 2] * pb[2 * 4 + j] + pa[i * 4 + 3] * pb[3 * 4 + j];
        }
    }
    *o = r;
}
static void mat_trans(HX_D3DMATRIX *m, float x, float y, float z) { mat_ident(m); m->_41 = x; m->_42 = y; m->_43 = z; }
static void mat_scale(HX_D3DMATRIX *m, float x, float y, float z) { mat_ident(m); m->_11 = x; m->_22 = y; m->_33 = z; }
static void mat_rot_x(HX_D3DMATRIX *m, float a) {
    float c = st_cos(a), s = st_sin(a);
    mat_ident(m); m->_22 = c; m->_23 = s; m->_32 = -s; m->_33 = c;
}
static void mat_rot_y(HX_D3DMATRIX *m, float a) {
    float c = st_cos(a), s = st_sin(a);
    mat_ident(m); m->_11 = c; m->_13 = -s; m->_31 = s; m->_33 = c;
}
static void mat_lookat_lh(HX_D3DMATRIX *m, float ex, float ey, float ez, float tx, float ty, float tz) {
    float zx = tx - ex, zy = ty - ey, zz = tz - ez;
    float zl = st_sqrt(zx * zx + zy * zy + zz * zz); if (zl < 1e-5f) zl = 1.0f;
    zx /= zl; zy /= zl; zz /= zl;
    float xx = zz, xy = 0.0f, xz = -zx; /* cross(up=(0,1,0), z) */
    float xl = st_sqrt(xx * xx + xy * xy + xz * xz); if (xl < 1e-5f) xl = 1.0f;
    xx /= xl; xy /= xl; xz /= xl;
    float yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
    mat_ident(m);
    m->_11 = xx; m->_12 = yx; m->_13 = zx;
    m->_21 = xy; m->_22 = yy; m->_23 = zy;
    m->_31 = xz; m->_32 = yz; m->_33 = zz;
    m->_41 = -(xx * ex + xy * ey + xz * ez);
    m->_42 = -(yx * ex + yy * ey + yz * ez);
    m->_43 = -(zx * ex + zy * ey + zz * ez);
}
static void mat_persp_lh(HX_D3DMATRIX *m, float cot_fov, float aspect, float zn, float zf) {
    st_zero(m, sizeof(*m));
    m->_11 = cot_fov / aspect; m->_22 = cot_fov;
    m->_33 = zf / (zf - zn); m->_34 = 1.0f; m->_43 = (-zn * zf) / (zf - zn);
}

static uint32_t g_has_nv11 = 0u;
static uint32_t HX_STDCALL cb_enum(char *desc, char *name, HX_D3DDEVICEDESC7 *dd, void *ctx) {
    (void)name; (void)ctx;
    log_str("  DEV: "); log_str(desc ? desc : "?");
    log_str(" stencilCaps="); log_hex8(dd->dwStencilCaps); log_str("\r\n");
    if (guid_eq(&dd->deviceGUID, &HX_IID_IDirect3DTnLHalDevice)) g_has_nv11 = 1u;
    return HX_D3DENUMRET_OK;
}

/* ============================================================================
 * Part 1: Deterministic 6-Quadrant Z24S8 Stencil + StateBlock Sheet
 * ============================================================================ */
static void draw_quad_tl(HX_ID3DDEVICE7 *dev, float x0, float y0, float x1, float y1, float z, uint32_t col) {
    HX_D3DTLVERTEX q[4] = {
        { x0, y0, z, 1.0f, col, 0u, 0.0f, 0.0f },
        { x1, y0, z, 1.0f, col, 0u, 1.0f, 0.0f },
        { x0, y1, z, 1.0f, col, 0u, 0.0f, 1.0f },
        { x1, y1, z, 1.0f, col, 0u, 1.0f, 1.0f }
    };
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, HX_D3DFVF_TLVERTEX, q, 4u, 0u);
}

static void render_stencil_sheet(HX_ID3DDEVICE7 *dev) {
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAOP, HX_D3DTOP_DISABLE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_NONE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZFUNC, HX_D3DCMP_LESSEQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_LIGHTING, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_FOGENABLE, 0u);

    /* Q1..Q6 inside 640x480 grid (3x2 cells of 200x200 with margins) */
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER | HX_D3DCLEAR_STENCIL,
                       0x00101828u, 0.5f, 0u);
    /* Independent STENCIL clear preserving Z24=0.5 */
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_STENCIL, 0u, 0.9f, 5u);

    dev->lpVtbl->BeginScene(dev);

    /* Record StateBlocks for Q6 (write vs test) */
    uint32_t sb_write = 0u, sb_test = 0u;
    dev->lpVtbl->BeginStateBlock(dev);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SRCBLEND, HX_D3DBLEND_ZERO);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_DESTBLEND, HX_D3DBLEND_ONE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_ALWAYS);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILWRITEMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_REPLACE);
    dev->lpVtbl->EndStateBlock(dev, &sb_write);

    dev->lpVtbl->BeginStateBlock(dev);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_EQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->EndStateBlock(dev, &sb_test);

    /* Cell 1 (20,20)-(200,200): Independent Z/S Clear check (GREEN if Z=0.5, S=5) */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_EQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 5u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILWRITEMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFAIL, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILZFAIL, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_KEEP);
    draw_quad_tl(dev, 20.0f, 20.0f, 200.0f, 200.0f, 0.6f, 0x00FF0000u); /* FAIL Z */
    draw_quad_tl(dev, 20.0f, 20.0f, 200.0f, 200.0f, 0.4f, 0x0000E040u); /* PASS Z+S -> GREEN */

    /* Cell 2 (230,20)-(410,200): Portal mask (GREEN inside, BLUE outside) */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_FALSE);
    dev->lpVtbl->ApplyStateBlock(dev, sb_write);
    draw_quad_tl(dev, 270.0f, 60.0f, 370.0f, 160.0f, 0.2f, 0x00FFFFFFu);
    dev->lpVtbl->ApplyStateBlock(dev, sb_test);
    draw_quad_tl(dev, 230.0f, 20.0f, 410.0f, 200.0f, 0.2f, 0x0000E040u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_NOTEQUAL);
    draw_quad_tl(dev, 230.0f, 20.0f, 410.0f, 200.0f, 0.2f, 0x002060FFu);

    /* Cell 3 (440,20)-(620,200): Z-Fail INCRSAT -> CYAN */
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_ZBUFFER | HX_D3DCLEAR_STENCIL, 0u, 0.2f, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_ALWAYS);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILZFAIL, HX_D3DSTENCILOP_INCRSAT);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_KEEP);
    draw_quad_tl(dev, 440.0f, 20.0f, 620.0f, 200.0f, 0.8f, 0x00FF0000u); /* fails Z -> S=1 */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILZFAIL, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_EQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 1u);
    draw_quad_tl(dev, 440.0f, 20.0f, 620.0f, 200.0f, 0.1f, 0x0000D0E0u); /* CYAN */

    /* Cell 4 (20,250)-(200,430): Wrap INCR(2x)/DECR + INVERT (0xFE->0x00->0xFF->0x00) -> YELLOW */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_FALSE);
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_STENCIL, 0u, 1.0f, 0xFEu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_ALWAYS);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_INCR);
    draw_quad_tl(dev, 20.0f, 250.0f, 200.0f, 430.0f, 0.2f, 0u);
    draw_quad_tl(dev, 20.0f, 250.0f, 200.0f, 430.0f, 0.2f, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_DECR);
    draw_quad_tl(dev, 20.0f, 250.0f, 200.0f, 430.0f, 0.2f, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_INVERT);
    draw_quad_tl(dev, 20.0f, 250.0f, 200.0f, 430.0f, 0.2f, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_EQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 0u);
    draw_quad_tl(dev, 20.0f, 250.0f, 200.0f, 430.0f, 0.2f, 0x00F0D020u); /* YELLOW */

    /* Cell 5 (230,250)-(410,430): Bit-plane write/read mask (0xA0 | 0x0F -> 0xAF) -> MAGENTA */
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_STENCIL, 0u, 1.0f, 0xA0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILWRITEMASK, 0x0Fu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_ALWAYS);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_REPLACE);
    draw_quad_tl(dev, 230.0f, 250.0f, 410.0f, 430.0f, 0.2f, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILWRITEMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILMASK, 0x0Fu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_EQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 0xAFu);
    draw_quad_tl(dev, 230.0f, 250.0f, 410.0f, 430.0f, 0.2f, 0x00E040E0u); /* MAGENTA */

    /* Cell 6 (440,250)-(620,430): StateBlock portal diamond -> ORANGE inside */
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_STENCIL, 0u, 1.0f, 0u);
    dev->lpVtbl->ApplyStateBlock(dev, sb_write);
    HX_D3DTLVERTEX dia[4] = {
        { 530.0f, 270.0f, 0.2f, 1.0f, 0x00FFFFFFu, 0u, 0.0f, 0.0f },
        { 600.0f, 340.0f, 0.2f, 1.0f, 0x00FFFFFFu, 0u, 1.0f, 0.0f },
        { 460.0f, 340.0f, 0.2f, 1.0f, 0x00FFFFFFu, 0u, 0.0f, 1.0f },
        { 530.0f, 410.0f, 0.2f, 1.0f, 0x00FFFFFFu, 0u, 1.0f, 1.0f }
    };
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, HX_D3DFVF_TLVERTEX, dia, 4u, 0u);
    dev->lpVtbl->ApplyStateBlock(dev, sb_test);
    draw_quad_tl(dev, 440.0f, 250.0f, 620.0f, 430.0f, 0.2f, 0x00FF9020u); /* ORANGE */

    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILENABLE, 0u);
    dev->lpVtbl->DeleteStateBlock(dev, sb_write);
    dev->lpVtbl->DeleteStateBlock(dev, sb_test);
    dev->lpVtbl->EndScene(dev);
}

/* ============================================================================
 * Part 2: 4-Pass 3D Stencil Mirror Showcase
 * ============================================================================ */
typedef struct { float x, y, z; uint32_t col; } C_VERT;

static const C_VERT g_cube[36] = {
    /* Front (+Z) red */
    {-1,-1, 1,0xFFFF4040u},{ 1,-1, 1,0xFFFF9040u},{ 1, 1, 1,0xFFFFFF60u},
    {-1,-1, 1,0xFFFF4040u},{ 1, 1, 1,0xFFFFFF60u},{-1, 1, 1,0xFFFF6080u},
    /* Back (-Z) blue */
    { 1,-1,-1,0xFF3060FFu},{-1,-1,-1,0xFF20A0FFu},{-1, 1,-1,0xFF40E0FFu},
    { 1,-1,-1,0xFF3060FFu},{-1, 1,-1,0xFF40E0FFu},{ 1, 1,-1,0xFF6080FFu},
    /* Left (-X) green */
    {-1,-1,-1,0xFF20D050u},{-1,-1, 1,0xFF50FF80u},{-1, 1, 1,0xFFA0FFA0u},
    {-1,-1,-1,0xFF20D050u},{-1, 1, 1,0xFFA0FFA0u},{-1, 1,-1,0xFF30E0A0u},
    /* Right (+X) magenta */
    { 1,-1, 1,0xFFE030E0u},{ 1,-1,-1,0xFFA020FFu},{ 1, 1,-1,0xFFFF60FFu},
    { 1,-1, 1,0xFFE030E0u},{ 1, 1,-1,0xFFFF60FFu},{ 1, 1, 1,0xFFFF90C0u},
    /* Top (+Y) yellow */
    {-1, 1, 1,0xFFFFFF60u},{ 1, 1, 1,0xFFFFD020u},{ 1, 1,-1,0xFFFFF0A0u},
    {-1, 1, 1,0xFFFFFF60u},{ 1, 1,-1,0xFFFFF0A0u},{-1, 1,-1,0xFFE0FF60u},
    /* Bottom (-Y) cyan */
    {-1,-1,-1,0xFF20B0FFu},{ 1,-1,-1,0xFF20FFE0u},{ 1,-1, 1,0xFF80FFFFu},
    {-1,-1,-1,0xFF20B0FFu},{ 1,-1, 1,0xFF80FFFFu},{-1,-1, 1,0xFF40D0D0u}
};

/* 4 outer border strips framing the open [-2.6, +2.6] mirror hole */
static const C_VERT g_mirror_frame[24] = {
    /* North (+Z: 2.6..3.3) */
    {-3.3f, 0.0f, 2.6f, 0xFF3A4E70u},{ 3.3f, 0.0f, 2.6f, 0xFF3A4E70u},{ 3.3f, 0.0f, 3.3f, 0xFF283852u},
    {-3.3f, 0.0f, 2.6f, 0xFF3A4E70u},{ 3.3f, 0.0f, 3.3f, 0xFF283852u},{-3.3f, 0.0f, 3.3f, 0xFF283852u},
    /* South (-Z: -3.3..-2.6) */
    {-3.3f, 0.0f,-3.3f, 0xFF283852u},{ 3.3f, 0.0f,-3.3f, 0xFF283852u},{ 3.3f, 0.0f,-2.6f, 0xFF3A4E70u},
    {-3.3f, 0.0f,-3.3f, 0xFF283852u},{ 3.3f, 0.0f,-2.6f, 0xFF3A4E70u},{-3.3f, 0.0f,-2.6f, 0xFF3A4E70u},
    /* West (-X: -3.3..-2.6, Z: -2.6..2.6) */
    {-3.3f, 0.0f,-2.6f, 0xFF283852u},{-2.6f, 0.0f,-2.6f, 0xFF3A4E70u},{-2.6f, 0.0f, 2.6f, 0xFF3A4E70u},
    {-3.3f, 0.0f,-2.6f, 0xFF283852u},{-2.6f, 0.0f, 2.6f, 0xFF3A4E70u},{-3.3f, 0.0f, 2.6f, 0xFF283852u},
    /* East (+X: 2.6..3.3, Z: -2.6..2.6) */
    { 2.6f, 0.0f,-2.6f, 0xFF3A4E70u},{ 3.3f, 0.0f,-2.6f, 0xFF283852u},{ 3.3f, 0.0f, 2.6f, 0xFF283852u},
    { 2.6f, 0.0f,-2.6f, 0xFF3A4E70u},{ 3.3f, 0.0f, 2.6f, 0xFF283852u},{ 2.6f, 0.0f, 2.6f, 0xFF3A4E70u}
};

static const C_VERT g_mirror_quad[6] = {
    {-2.6f, 0.0f,-2.6f, 0x50183050u},{ 2.6f, 0.0f,-2.6f, 0x50183050u},{ 2.6f, 0.0f, 2.6f, 0x50183050u},
    {-2.6f, 0.0f,-2.6f, 0x50183050u},{ 2.6f, 0.0f, 2.6f, 0x50183050u},{-2.6f, 0.0f, 2.6f, 0x50183050u}
};

static void draw_actors(HX_ID3DDEVICE7 *dev, float t, const HX_D3DMATRIX *refl) {
    HX_D3DMATRIX rx, ry, ts, sc, mw, tmp;
    /* Main rotating cube floating above y=0 mirror */
    mat_rot_x(&rx, t * 0.9f);
    mat_rot_y(&ry, t * 1.3f);
    mat_trans(&ts, 0.0f, 1.75f + 0.15f * st_sin(t * 2.0f), 0.0f);
    mat_scale(&sc, 0.85f, 0.85f, 0.85f);
    mat_mul(&tmp, &sc, &rx);
    mat_mul(&mw, &tmp, &ry);
    mat_mul(&mw, &mw, &ts);
    if (refl) mat_mul(&mw, &mw, refl);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mw);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLELIST, HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE, (void *)g_cube, 36u, 0u);

    /* Orbiting satellite cube (passes beyond mirror edge to show stencil clip) */
    float ox = st_cos(t * 1.6f) * 2.35f;
    float oz = st_sin(t * 1.6f) * 2.35f;
    mat_rot_y(&ry, -t * 2.5f);
    mat_scale(&sc, 0.35f, 0.35f, 0.35f);
    mat_trans(&ts, ox, 1.05f + 0.25f * st_cos(t * 3.0f), oz);
    mat_mul(&mw, &sc, &ry);
    mat_mul(&mw, &mw, &ts);
    if (refl) mat_mul(&mw, &mw, refl);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mw);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLELIST, HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE, (void *)g_cube, 36u, 0u);
}

static void render_mirror_frame(HX_ID3DDEVICE7 *dev, float t) {
    HX_D3DMATRIX mI, mV, mP, mRefl;
    mat_ident(&mI);
    mat_scale(&mRefl, 1.0f, -1.0f, 1.0f);
    float cam_a = t * 0.25f;
    mat_lookat_lh(&mV, st_sin(cam_a) * 7.0f, 3.2f, -st_cos(cam_a) * 7.0f, 0.0f, 0.5f, 0.0f);
    mat_persp_lh(&mP, 1.75f, (float)W / (float)H, 0.5f, 50.0f);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_VIEW, &mV);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_PROJECTION, &mP);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mI);

    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAOP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAARG1, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_LIGHTING, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_NONE);

    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER | HX_D3DCLEAR_STENCIL,
                       0x000A1020u, 1.0f, 0u);
    dev->lpVtbl->BeginScene(dev);

    /* Pass 1: Stamp stencil=1 into mirror quad (Z untouched at 1.0f!) */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_FALSE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_ALWAYS);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILREF, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILWRITEMASK, 0xFFu);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFAIL, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILZFAIL, HX_D3DSTENCILOP_KEEP);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_REPLACE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SRCBLEND, HX_D3DBLEND_ZERO);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_DESTBLEND, HX_D3DBLEND_ONE);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLELIST, HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE, (void *)g_mirror_quad, 6u, 0u);

    /* Pass 2: Render inverted-Y reflected cubes clipped to stencil==1 */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILFUNC, HX_D3DCMP_EQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILPASS, HX_D3DSTENCILOP_KEEP);
    draw_actors(dev, t, &mRefl);

    /* Pass 3: Translucent tinted mirror glass surface (clipped to stencil==1) */
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mI);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_FALSE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SRCBLEND, HX_D3DBLEND_SRCALPHA);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_DESTBLEND, HX_D3DBLEND_INVSRCALPHA);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLELIST, HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE, (void *)g_mirror_quad, 6u, 0u);

    /* Pass 4: Reset Z-buffer and draw 4-strip mirror border frame */
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_ZBUFFER, 0u, 1.0f, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_STENCILENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLELIST, HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE, (void *)g_mirror_frame, 24u, 0u);

    /* Pass 5: Real cubes above the mirror */
    draw_actors(dev, t, HX_NULL);

    dev->lpVtbl->EndScene(dev);
}

/* ============================================================================
 * Entry Point
 * ============================================================================ */
HX_STDCALL HX_NO_SSE uint32_t main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);

    const char *cmd = GetCommandLineA();
    char tok[128], log_path[128];
    st_copy(log_path, "STEN_LOG.TXT", sizeof(log_path));
    uint32_t force_sw = 0u, is_auto = 0u, run_sec = 12u, settle_ms = 1500u;

    (void)next_arg(&cmd, tok, sizeof(tok));
    while (next_arg(&cmd, tok, sizeof(tok))) {
        if (st_eqi(tok, "--dev") && next_arg(&cmd, tok, sizeof(tok))) {
            if (st_eqi(tok, "sw")) force_sw = 1u;
        } else if (st_eqi(tok, "--sec") && next_arg(&cmd, tok, sizeof(tok))) run_sec = parse_u32(tok);
        else if (st_eqi(tok, "--settle") && next_arg(&cmd, tok, sizeof(tok))) settle_ms = parse_u32(tok);
        else if (st_eqi(tok, "--auto")) is_auto = 1u;
        else if (st_eqi(tok, "--log") && next_arg(&cmd, tok, sizeof(tok))) st_copy(log_path, tok, sizeof(log_path));
    }

    g_hLog = CreateFileA(log_path, GENERIC_WRITE, 0u, HX_NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    log_str("=== HX-DOS-X STENCIL.EXE (Z24S8 Stencil & StateBlock Gate) ===\r\n");

    HX_LARGE_INTEGER qpf_li; QueryPerformanceFrequency(&qpf_li);
    uint32_t qpf_us = udiv64_32_lo((uint64_t)(qpf_li.QuadPart > 0 ? qpf_li.QuadPart : 1), 1000000u);
    if (!qpf_us) qpf_us = 1u;

    ST_DD7 *dd7 = HX_NULL;
    if (DirectDrawCreateEx(HX_NULL, (void **)&dd7, &HX_IID_IDirectDraw7, HX_NULL) != HX_DD_OK || !dd7) {
        log_str("STENCIL_RESULT=FAIL (DirectDrawCreateEx)\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    dd7->lpVtbl->SetCooperativeLevel(dd7, HX_NULL, HX_DDSCL_EXCLUSIVE | HX_DDSCL_FULLSCREEN);
    if (dd7->lpVtbl->SetDisplayMode(dd7, W, H, 32u, 0u, 0u) != HX_DD_OK) {
        log_str("STENCIL_RESULT=FAIL (SetDisplayMode 640x480x32)\r\n");
        dd7->lpVtbl->Release(dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    HX_ID3D7 *d3d7 = HX_NULL;
    dd7->lpVtbl->QueryInterface(dd7, &HX_IID_IDirect3D7, (void **)&d3d7);
    if (!d3d7) {
        log_str("STENCIL_RESULT=FAIL (QI IDirect3D7)\r\n");
        dd7->lpVtbl->RestoreDisplayMode(dd7);
        dd7->lpVtbl->Release(dd7);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    d3d7->lpVtbl->EnumDevices(d3d7, cb_enum, HX_NULL);
    uint32_t use_nv11 = (!force_sw && g_has_nv11) ? 1u : 0u;
    log_str("  MODE=640x480x32 BACKEND="); log_str(use_nv11 ? "NV11" : "SW"); log_str("\r\n");

    HX_DDSURFACEDESC2 psd, osd, zsd;
    st_zero(&psd, sizeof(psd)); psd.dwSize = sizeof(psd);
    psd.dwFlags = HX_DDSD_CAPS | HX_DDSD_BACKBUFFERCOUNT;
    psd.ddsCaps.dwCaps = HX_DDSCAPS_PRIMARYSURFACE | HX_DDSCAPS_FLIP | HX_DDSCAPS_COMPLEX | HX_DDSCAPS_3DDEVICE;
    psd.dwBackBufferCount = 1u;
    HX_DDS7 *primary = HX_NULL, *back = HX_NULL, *swrt = HX_NULL, *zb = HX_NULL;
    dd7->lpVtbl->CreateSurface(dd7, &psd, (void **)&primary, HX_NULL);
    HX_DDSCAPS2 bc = { HX_DDSCAPS_BACKBUFFER, 0u, 0u, 0u };
    if (primary) primary->lpVtbl->GetAttachedSurface(primary, &bc, (void **)&back);

    st_zero(&zsd, sizeof(zsd)); zsd.dwSize = sizeof(zsd);
    zsd.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    zsd.dwWidth = W; zsd.dwHeight = H;
    zsd.ddsCaps.dwCaps = HX_DDSCAPS_ZBUFFER | HX_DDSCAPS_SYSTEMMEMORY;
    zsd.ddpfPixelFormat.dwSize = 32u;
    zsd.ddpfPixelFormat.dwFlags = HX_DDPF_ZBUFFER | HX_DDPF_STENCILBUFFER;
    zsd.ddpfPixelFormat.dwRGBBitCount = 32u;
    zsd.ddpfPixelFormat.dwRBitMask = 8u;
    zsd.ddpfPixelFormat.dwGBitMask = 0x00FFFFFFu;
    zsd.ddpfPixelFormat.dwBBitMask = 0xFF000000u;
    dd7->lpVtbl->CreateSurface(dd7, &zsd, (void **)&zb, HX_NULL);

    st_zero(&osd, sizeof(osd)); osd.dwSize = sizeof(osd);
    osd.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    osd.dwWidth = W; osd.dwHeight = H;
    osd.ddsCaps.dwCaps = HX_DDSCAPS_OFFSCREENPLAIN | HX_DDSCAPS_SYSTEMMEMORY;
    osd.ddpfPixelFormat.dwSize = 32u;
    osd.ddpfPixelFormat.dwFlags = HX_DDPF_RGB;
    osd.ddpfPixelFormat.dwRGBBitCount = 32u;
    osd.ddpfPixelFormat.dwRBitMask = 0x00FF0000u;
    osd.ddpfPixelFormat.dwGBitMask = 0x0000FF00u;
    osd.ddpfPixelFormat.dwBBitMask = 0x000000FFu;
    dd7->lpVtbl->CreateSurface(dd7, &osd, (void **)&swrt, HX_NULL);
    if (swrt && zb) swrt->lpVtbl->AddAttachedSurface(swrt, zb);

    uint32_t fb_bytes = W * H * 4u;
    uint32_t *sw_img = (uint32_t *)VirtualAlloc(HX_NULL, fb_bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint32_t *hw_img = (uint32_t *)VirtualAlloc(HX_NULL, fb_bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint32_t ok_parity = 0u, pgraph_intr = 0u;

    /* Part 1: SW-SSE1 reference sheet */
    HX_ID3DDEVICE7 *swdev = HX_NULL;
    if (swrt && d3d7->lpVtbl->CreateDevice(d3d7, &HX_IID_IDirect3DRGBDevice, swrt, &swdev) == HX_D3D_OK) {
        render_stencil_sheet(swdev);
        HX_DDSURFACEDESC2 ld; st_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
        if (swrt->lpVtbl->Lock(swrt, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
            for (uint32_t y = 0u; y < H; y++) {
                uint32_t *s = (uint32_t *)((uint8_t *)ld.lpSurface + y * (uint32_t)ld.lPitch);
                for (uint32_t x = 0u; x < W; x++) sw_img[y * W + x] = s[x] & 0x00FFFFFFu;
            }
            swrt->lpVtbl->Unlock(swrt, HX_NULL);
        }
        swdev->lpVtbl->Release(swdev);
    }
    uint32_t sw_crc = crc32_buf((const uint8_t *)sw_img, fb_bytes);
    /* Verify all 6 cells directly on SW reference */
    uint32_t sw_ok = (sw_img[110u * W + 110u] == 0x0000E040u &&
                      sw_img[110u * W + 320u] == 0x0000E040u &&
                      sw_img[ 35u * W + 250u] == 0x002060FFu &&
                      sw_img[110u * W + 530u] == 0x0000D0E0u &&
                      sw_img[340u * W + 110u] == 0x00F0D020u &&
                      sw_img[340u * W + 320u] == 0x00E040E0u &&
                      sw_img[340u * W + 530u] == 0x00FF9020u) ? 1u : 0u;
    log_str("  SW_SHEET_CRC="); log_hex8(sw_crc); log_str(" SW_PROBE="); log_u32(sw_ok); log_str("\r\n");

    HX_ID3DDEVICE7 *dev = HX_NULL;
    if (use_nv11 && back) {
        if (d3d7->lpVtbl->CreateDevice(d3d7, &HX_IID_IDirect3DTnLHalDevice, back, &dev) == HX_D3D_OK) {
            render_stencil_sheet(dev);
            HX_D3D7_NV11_HWINFO hwi; st_zero(&hwi, sizeof(hwi));
            dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_NV11_HW, &hwi, sizeof(hwi));
            pgraph_intr = hwi.pgraph_intr;
            HX_DDSURFACEDESC2 ld; st_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
            if (back->lpVtbl->Lock(back, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
                for (uint32_t y = 0u; y < H; y++) {
                    uint32_t *s = (uint32_t *)((uint8_t *)ld.lpSurface + y * (uint32_t)ld.lPitch);
                    for (uint32_t x = 0u; x < W; x++) hw_img[y * W + x] = s[x] & 0x00FFFFFFu;
                }
                back->lpVtbl->Unlock(back, HX_NULL);
            }
            uint64_t diff_sum = 0u;
            uint32_t nonbg = 0u, match = 0u;
            for (uint32_t i = 0u; i < W * H; i++) {
                uint32_t a = sw_img[i], b = hw_img[i];
                int32_t dr = (int32_t)((a >> 16) & 0xFFu) - (int32_t)((b >> 16) & 0xFFu);
                int32_t dg = (int32_t)((a >>  8) & 0xFFu) - (int32_t)((b >>  8) & 0xFFu);
                int32_t db = (int32_t)( a        & 0xFFu) - (int32_t)( b        & 0xFFu);
                if (dr < 0) dr = -dr; if (dg < 0) dg = -dg; if (db < 0) db = -db;
                uint32_t mx = (uint32_t)(dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db));
                diff_sum += (uint64_t)(dr + dg + db);
                if (a != 0x00101828u) { nonbg++; if (mx <= 12u) match++; }
            }
            uint32_t mean_d = udiv64_32_lo(diff_sum, W * H * 3u);
            uint32_t pct = (nonbg > 0u) ? udiv64_32_lo((uint64_t)match * 100u, nonbg) : 0u;
            log_str("  NV11_CRC="); log_hex8(crc32_buf((const uint8_t *)hw_img, fb_bytes));
            log_str(" MEAN_DIFF="); log_u32(mean_d);
            log_str(" NONBG_MATCH="); log_u32(pct); log_str("%");
            log_str(" PGRAPH_INTR="); log_hex8(pgraph_intr);
            log_str(" TADDR="); log_hex8(hwi.trapped_addr);
            log_str(" TDATA="); log_hex8(hwi.trapped_data);
            log_str("\r\n");
            ok_parity = (sw_ok && mean_d <= 4u && pct >= 95u && pgraph_intr == 0u) ? 1u : 0u;
            log_str(ok_parity ? "STENCIL_NV11_PARITY=PASS\r\n" : "STENCIL_NV11_PARITY=FAIL\r\n");
            primary->lpVtbl->Flip(primary, HX_NULL, HX_DDFLIP_WAIT);
            if (settle_ms > 0u && !is_auto) Sleep(settle_ms);
        }
    } else if (back) {
        if (zb) back->lpVtbl->AddAttachedSurface(back, zb);
        if (d3d7->lpVtbl->CreateDevice(d3d7, &HX_IID_IDirect3DRGBDevice, back, &dev) == HX_D3D_OK) {
            render_stencil_sheet(dev);
            primary->lpVtbl->Flip(primary, HX_NULL, HX_DDFLIP_WAIT);
            if (settle_ms > 0u && !is_auto) Sleep(settle_ms);
        }
        ok_parity = sw_ok;
        log_str(ok_parity ? "STENCIL_SW_REF=PASS\r\n" : "STENCIL_SW_REF=FAIL\r\n");
    }

    /* Part 2: Interactive 3D Stencil Mirror Showcase */
    if (!is_auto && dev) {
        HX_LARGE_INTEGER t0, t1; QueryPerformanceCounter(&t0);
        uint32_t frames = 0u, max_us = run_sec * 1000000u;
        for (;;) {
            if (poll_escape()) break;
            QueryPerformanceCounter(&t1);
            uint32_t el_us = udiv64_32_lo((uint64_t)(t1.QuadPart - t0.QuadPart), qpf_us);
            if (run_sec > 0u && el_us >= max_us) break;
            render_mirror_frame(dev, (float)el_us * 1e-6f);
            primary->lpVtbl->Flip(primary, HX_NULL, HX_DDFLIP_WAIT);
            frames++;
        }
        QueryPerformanceCounter(&t1);
        uint32_t el_ms = udiv64_32_lo((uint64_t)(t1.QuadPart - t0.QuadPart), qpf_us * 1000u);
        uint32_t fps_x10 = (el_ms > 0u) ? (frames * 10000u / el_ms) : 0u;
        log_str("  MIRROR_FRAMES="); log_u32(frames);
        log_str(" FPS_X10="); log_u32(fps_x10);
        if (use_nv11) {
            HX_D3D7_NV11_HWINFO hwi; st_zero(&hwi, sizeof(hwi));
            dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_NV11_HW, &hwi, sizeof(hwi));
            log_str(" END_INTR="); log_hex8(hwi.pgraph_intr);
            if (hwi.pgraph_intr != 0u) ok_parity = 0u;
        }
        log_str("\r\n");
    }

    if (dev) dev->lpVtbl->Release(dev);
    if (sw_img) VirtualFree(sw_img, 0u, MEM_RELEASE);
    if (hw_img) VirtualFree(hw_img, 0u, MEM_RELEASE);
    if (swrt) swrt->lpVtbl->Release(swrt);
    if (zb) zb->lpVtbl->Release(zb);
    if (back) back->lpVtbl->Release(back);
    if (primary) primary->lpVtbl->Release(primary);
    d3d7->lpVtbl->Release(d3d7);
    dd7->lpVtbl->RestoreDisplayMode(dd7);
    dd7->lpVtbl->Release(dd7);

    log_str(ok_parity ? "STENCIL_RESULT=PASS\r\n" : "STENCIL_RESULT=FAIL\r\n");
    if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
    ExitProcess(ok_parity ? 0u : 1u);
}
