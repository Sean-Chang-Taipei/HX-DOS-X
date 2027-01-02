/*
 * MIPDXT.EXE - HX-DOS-X Direct3D 7 Mipmap & S3TC/DXT1-DXT5 Verifier + Showcase
 *
 * Strictly freestanding Win32 C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero CRT, zero libgcc, zero libm, zero SSE2.
 * Follows GEMINI.md Rule 5: defaults to 60Hz VSync (DDFLIP_WAIT).
 *
 * Usage:
 *   MIPDXT.EXE [--dev nv11|v2|sw] [--bpp 16|32] [--frames N]
 *              [--settle ms] [--novsync] [--noparity] [--log <file>]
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
} MD_INPUT_RECORD;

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

typedef struct md_dd7_vtbl {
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
} MD_DD7_VTBL;
typedef struct { const MD_DD7_VTBL *lpVtbl; } MD_DD7;

/* ============================================================================
 * Freestanding Helpers (Zero CRT / Zero libgcc / Zero libm / Zero SSE2)
 * ============================================================================ */
static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;

static HX_NO_SSE void md_zero(void *p, uint32_t n) { uint8_t *d = (uint8_t *)p; for (uint32_t i = 0u; i < n; i++) d[i] = 0u; }
static HX_NO_SSE void md_copy(char *d, const char *s, uint32_t maxn) {
    uint32_t i = 0u; while (s[i] && i + 1u < maxn) { d[i] = s[i]; i++; } d[i] = '\0';
}
static HX_NO_SSE uint32_t md_len(const char *s) { uint32_t n = 0u; while (s[n]) n++; return n; }
static HX_NO_SSE uint32_t md_eqi(const char *a, const char *b) {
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
    uint32_t n = md_len(s), w = 0u;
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
static HX_NO_SSE uint32_t poll_escape(void) {
    if (!g_hIn) return 0u;
    uint32_t cnt = 0u;
    while (GetNumberOfConsoleInputEvents(g_hIn, &cnt) && cnt > 0u) {
        MD_INPUT_RECORD rec; uint32_t rd = 0u;
        if (!ReadConsoleInputA(g_hIn, &rec, 1u, &rd) || !rd) break;
        if (rec.EventType == KEY_EVENT && rec.bKeyDown) {
            if (rec.wVirtualKeyCode == VK_ESCAPE || rec.UnicodeChar != 0u) return 1u;
        }
    }
    return 0u;
}

HX_NO_SSE static float md_sin(float x) {
    float r = x; __asm__ volatile("fsin" : "+t"(r)); return r;
}
HX_NO_SSE static float md_cos(float x) {
    float r = x; __asm__ volatile("fcos" : "+t"(r)); return r;
}
HX_NO_SSE static float md_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x; __asm__ volatile("fsqrt" : "+t"(r)); return r;
}

static void mat_ident(HX_D3DMATRIX *m) { md_zero(m, sizeof(*m)); m->_11 = m->_22 = m->_33 = m->_44 = 1.0f; }
static void mat_trans(HX_D3DMATRIX *m, float x, float y, float z) { mat_ident(m); m->_41 = x; m->_42 = y; m->_43 = z; }
static void mat_rot_z(HX_D3DMATRIX *m, float a) {
    float c = md_cos(a), s = md_sin(a);
    mat_ident(m); m->_11 = c; m->_12 = s; m->_21 = -s; m->_22 = c;
}
static void mat_persp_lh(HX_D3DMATRIX *m, float cot_fov, float aspect, float zn, float zf) {
    md_zero(m, sizeof(*m));
    m->_11 = cot_fov / aspect; m->_22 = cot_fov;
    m->_33 = zf / (zf - zn); m->_34 = 1.0f; m->_43 = (-zn * zf) / (zf - zn);
}

static void wr_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)(v >> 8); }
static void wr_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
}
static uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* ============================================================================
 * Device Enumeration & Texture Builders
 * ============================================================================ */
static uint32_t g_has_nv11 = 0u, g_has_v2 = 0u;
static uint32_t g_tfmt_cnt = 0u, g_dxt_mask = 0u;

static uint32_t HX_STDCALL cb_enum_dev(char *desc, char *name, HX_D3DDEVICEDESC7 *dd, void *ctx) {
    (void)name; (void)ctx;
    log_str("  DEV: "); log_str(desc ? desc : "?");
    log_str(" mip="); log_u32((dd->dpcTriCaps.dwTextureCaps & HX_D3DPTEXTURECAPS_MIPMAP) ? 1u : 0u);
    log_str(" trilin="); log_u32((dd->dpcTriCaps.dwTextureFilterCaps & HX_D3DPTFILTERCAPS_MIPFLINEAR) ? 1u : 0u);
    log_str("\r\n");
    if (guid_eq(&dd->deviceGUID, &HX_IID_IDirect3DTnLHalDevice)) g_has_nv11 = 1u;
    else if (guid_eq(&dd->deviceGUID, &HX_IID_IDirect3DHALDevice)) g_has_v2 = 1u;
    return HX_D3DENUMRET_OK;
}

static uint32_t HX_STDCALL cb_enum_tfmt(HX_DDPIXELFORMAT *pf, void *ctx) {
    (void)ctx;
    g_tfmt_cnt++;
    if (pf->dwFlags & HX_DDPF_FOURCC) {
        if (pf->dwFourCC == HX_FOURCC_DXT1) g_dxt_mask |= 1u;
        if (pf->dwFourCC == HX_FOURCC_DXT3) g_dxt_mask |= 2u;
        if (pf->dwFourCC == HX_FOURCC_DXT5) g_dxt_mask |= 4u;
    }
    return HX_D3DENUMRET_OK;
}

static HX_DDS7 *create_rgb565_mip_tex(MD_DD7 *dd7, uint32_t w, uint32_t h) {
    HX_DDSURFACEDESC2 sd; md_zero(&sd, sizeof(sd));
    sd.dwSize = sizeof(sd);
    sd.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    sd.dwWidth = w; sd.dwHeight = h;
    sd.ddsCaps.dwCaps = HX_DDSCAPS_TEXTURE | HX_DDSCAPS_MIPMAP | HX_DDSCAPS_COMPLEX | HX_DDSCAPS_SYSTEMMEMORY;
    sd.ddpfPixelFormat.dwSize = 32u;
    sd.ddpfPixelFormat.dwFlags = HX_DDPF_RGB;
    sd.ddpfPixelFormat.dwRGBBitCount = 16u;
    sd.ddpfPixelFormat.dwRBitMask = 0xF800u;
    sd.ddpfPixelFormat.dwGBitMask = 0x07E0u;
    sd.ddpfPixelFormat.dwBBitMask = 0x001Fu;
    HX_DDS7 *s = HX_NULL;
    return (dd7->lpVtbl->CreateSurface(dd7, &sd, (void **)&s, HX_NULL) == HX_DD_OK) ? s : HX_NULL;
}

static HX_DDS7 *create_dxt_tex(MD_DD7 *dd7, uint32_t w, uint32_t h, uint32_t fourcc, uint32_t mip) {
    HX_DDSURFACEDESC2 sd; md_zero(&sd, sizeof(sd));
    sd.dwSize = sizeof(sd);
    sd.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    sd.dwWidth = w; sd.dwHeight = h;
    sd.ddsCaps.dwCaps = HX_DDSCAPS_TEXTURE | HX_DDSCAPS_SYSTEMMEMORY |
                        (mip ? (HX_DDSCAPS_MIPMAP | HX_DDSCAPS_COMPLEX) : 0u);
    sd.ddpfPixelFormat.dwSize = 32u;
    sd.ddpfPixelFormat.dwFlags = HX_DDPF_FOURCC;
    sd.ddpfPixelFormat.dwFourCC = fourcc;
    HX_DDS7 *s = HX_NULL;
    return (dd7->lpVtbl->CreateSurface(dd7, &sd, (void **)&s, HX_NULL) == HX_DD_OK) ? s : HX_NULL;
}

static void fill_color_coded_mips(HX_DDS7 *tex) {
    static const uint16_t cols[8] = {
        0xF800u, /* L0: Red */
        0x07E0u, /* L1: Green */
        0x001Fu, /* L2: Blue */
        0xFFE0u, /* L3: Yellow */
        0x07FFu, /* L4: Cyan */
        0xF81Fu, /* L5: Magenta */
        0xFD20u, /* L6: Orange */
        0xFFFFu  /* L7: White */
    };
    HX_DDS7 *cur = tex; cur->lpVtbl->AddRef(cur);
    for (uint32_t lvl = 0u; lvl < 10u; lvl++) {
        HX_DDSURFACEDESC2 ld; md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
        if (cur->lpVtbl->Lock(cur, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
            uint16_t c = cols[(lvl < 8u) ? lvl : 7u];
            uint16_t b = 0x2104u; /* subtle dark grid border on large mips */
            for (uint32_t y = 0u; y < ld.dwHeight; y++) {
                uint16_t *row = (uint16_t *)((uint8_t *)ld.lpSurface + y * (uint32_t)ld.lPitch);
                for (uint32_t x = 0u; x < ld.dwWidth; x++) {
                    if (ld.dwWidth >= 16u && (x == 0u || y == 0u || x == ld.dwWidth - 1u || y == ld.dwHeight - 1u))
                        row[x] = b;
                    else
                        row[x] = c;
                }
            }
            cur->lpVtbl->Unlock(cur, HX_NULL);
        }
        HX_DDSCAPS2 mc = { HX_DDSCAPS_TEXTURE | HX_DDSCAPS_MIPMAP, 0u, 0u, 0u };
        HX_DDS7 *next = HX_NULL;
        if (cur->lpVtbl->GetAttachedSurface(cur, &mc, (void **)&next) != HX_DD_OK || !next) {
            cur->lpVtbl->Release(cur); break;
        }
        cur->lpVtbl->Release(cur); cur = next;
    }
}

static void fill_dxt1_checker_mips(HX_DDS7 *tex) {
    /* High-contrast stone/teal checkerboard across all mip levels */
    HX_DDS7 *cur = tex; cur->lpVtbl->AddRef(cur);
    for (uint32_t lvl = 0u; lvl < 10u; lvl++) {
        HX_DDSURFACEDESC2 ld; md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
        if (cur->lpVtbl->Lock(cur, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
            uint32_t bx_cnt = (ld.dwWidth + 3u) >> 2;  if (!bx_cnt) bx_cnt = 1u;
            uint32_t by_cnt = (ld.dwHeight + 3u) >> 2; if (!by_cnt) by_cnt = 1u;
            uint8_t *dst = (uint8_t *)ld.lpSurface;
            for (uint32_t by = 0u; by < by_cnt; by++) {
                for (uint32_t bx = 0u; bx < bx_cnt; bx++, dst += 8u) {
                    if (ld.dwWidth >= 16u) {
                        uint32_t check = ((bx >> 1) ^ (by >> 1)) & 1u;
                        uint16_t c0 = check ? rgb565(225u, 215u, 195u) : rgb565(56u, 88u, 128u);
                        uint16_t c1 = check ? rgb565(175u, 155u, 125u) : rgb565(32u, 52u, 84u);
                        if (c0 <= c1) { uint16_t t = c0; c0 = c1; c1 = t; }
                        /* Add crisp mortar/diagonal pattern inside each 4x4 block */
                        uint32_t bits = 0x5A5AA5A5u;
                        if ((bx & 1u) == 0u || (by & 1u) == 0u) bits = 0x00001111u;
                        wr_u16(dst, c0); wr_u16(dst + 2u, c1); wr_u32(dst + 4u, bits);
                    } else {
                        /* Blended neutral average for distant mips -> eliminates moire */
                        uint16_t c0 = rgb565(132u, 140u, 148u);
                        uint16_t c1 = rgb565(120u, 128u, 136u);
                        wr_u16(dst, c0); wr_u16(dst + 2u, c1); wr_u32(dst + 4u, 0x00000000u);
                    }
                }
            }
            cur->lpVtbl->Unlock(cur, HX_NULL);
        }
        HX_DDSCAPS2 mc = { HX_DDSCAPS_TEXTURE | HX_DDSCAPS_MIPMAP, 0u, 0u, 0u };
        HX_DDS7 *next = HX_NULL;
        if (cur->lpVtbl->GetAttachedSurface(cur, &mc, (void **)&next) != HX_DD_OK || !next) {
            cur->lpVtbl->Release(cur); break;
        }
        cur->lpVtbl->Release(cur); cur = next;
    }
}

static void fill_dxt1_alpha_diamond(HX_DDS7 *tex) {
    /* 64x64 DXT1 1-bit punchthrough diamond emblem (c0 <= c1 -> idx 3 is transparent) */
    HX_DDSURFACEDESC2 ld; md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
    if (tex->lpVtbl->Lock(tex, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK || !ld.lpSurface) return;
    uint32_t w = ld.dwWidth, h = ld.dwHeight;
    uint32_t bx_cnt = (w + 3u) >> 2, by_cnt = (h + 3u) >> 2;
    int32_t cx = (int32_t)(w >> 1), cy = (int32_t)(h >> 1), rad = (int32_t)(w * 7u / 16u);
    uint8_t *dst = (uint8_t *)ld.lpSurface;
    for (uint32_t by = 0u; by < by_cnt; by++) {
        for (uint32_t bx = 0u; bx < bx_cnt; bx++, dst += 8u) {
            uint16_t c0 = rgb565(255u, 180u, 20u);  /* smaller than c1 -> 3-color+alpha */
            uint16_t c1 = rgb565(255u, 250u, 120u);
            if (c0 > c1) { uint16_t t = c0; c0 = c1; c1 = t; }
            uint32_t idx_bits = 0u;
            for (uint32_t ty = 0u; ty < 4u; ty++) {
                for (uint32_t tx = 0u; tx < 4u; tx++) {
                    int32_t dx = (int32_t)(bx * 4u + tx) - cx; if (dx < 0) dx = -dx;
                    int32_t dy = (int32_t)(by * 4u + ty) - cy; if (dy < 0) dy = -dy;
                    uint32_t sel = ((dx + dy) <= rad) ? (((dx + dy) <= (rad >> 1)) ? 1u : 0u) : 3u;
                    idx_bits |= sel << ((ty * 4u + tx) * 2u);
                }
            }
            wr_u16(dst, c0); wr_u16(dst + 2u, c1); wr_u32(dst + 4u, idx_bits);
        }
    }
    tex->lpVtbl->Unlock(tex, HX_NULL);
}

static void fill_dxt3_alpha_ramp(HX_DDS7 *tex) {
    /* 64x64 DXT3 explicit 4-bit alpha gradient top(opaque) -> bottom(transparent) */
    HX_DDSURFACEDESC2 ld; md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
    if (tex->lpVtbl->Lock(tex, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK || !ld.lpSurface) return;
    uint32_t bx_cnt = (ld.dwWidth + 3u) >> 2, by_cnt = (ld.dwHeight + 3u) >> 2;
    uint8_t *dst = (uint8_t *)ld.lpSurface;
    for (uint32_t by = 0u; by < by_cnt; by++) {
        for (uint32_t bx = 0u; bx < bx_cnt; bx++, dst += 16u) {
            for (uint32_t ty = 0u; ty < 4u; ty++) {
                uint32_t y = by * 4u + ty;
                uint32_t a4 = (ld.dwHeight > 1u) ? (15u - (y * 15u) / (ld.dwHeight - 1u)) : 15u;
                uint8_t ab = (uint8_t)((a4 << 4) | a4);
                dst[ty * 2u + 0u] = ab;
                dst[ty * 2u + 1u] = ab;
            }
            uint16_t c0 = ((bx ^ by) & 1u) ? rgb565(255u, 110u, 30u) : rgb565(255u, 220u, 80u);
            uint16_t c1 = rgb565(255u, 255u, 255u);
            wr_u16(dst + 8u, c0); wr_u16(dst + 10u, c1); wr_u32(dst + 12u, 0x00005555u);
        }
    }
    tex->lpVtbl->Unlock(tex, HX_NULL);
}

static void fill_dxt5_radial_glow(HX_DDS7 *tex) {
    /* 64x64 DXT5 smooth interpolated radial alpha ring glow */
    HX_DDSURFACEDESC2 ld; md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
    if (tex->lpVtbl->Lock(tex, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK || !ld.lpSurface) return;
    uint32_t w = ld.dwWidth, h = ld.dwHeight;
    uint32_t bx_cnt = (w + 3u) >> 2, by_cnt = (h + 3u) >> 2;
    float cx = (float)w * 0.5f, cy = (float)h * 0.5f, rmax = (float)w * 0.48f;
    uint8_t *dst = (uint8_t *)ld.lpSurface;
    for (uint32_t by = 0u; by < by_cnt; by++) {
        for (uint32_t bx = 0u; bx < bx_cnt; bx++, dst += 16u) {
            uint8_t av[16];
            uint32_t amin = 255u, amax = 0u;
            for (uint32_t ty = 0u; ty < 4u; ty++) {
                for (uint32_t tx = 0u; tx < 4u; tx++) {
                    float dx = (float)(bx * 4u + tx) + 0.5f - cx;
                    float dy = (float)(by * 4u + ty) + 0.5f - cy;
                    float d = md_sqrt(dx * dx + dy * dy) / rmax;
                    float ring = 1.0f - (d > 0.65f ? (d - 0.65f) : (0.65f - d)) * 2.7f;
                    if (ring < 0.0f) ring = 0.0f;
                    if (ring > 1.0f) ring = 1.0f;
                    uint32_t a = (uint32_t)(ring * 255.0f + 0.5f);
                    av[ty * 4u + tx] = (uint8_t)a;
                    if (a < amin) amin = a;
                    if (a > amax) amax = a;
                }
            }
            if (amax == amin) { if (amax < 255u) amax++; else amin--; }
            dst[0] = (uint8_t)amax; dst[1] = (uint8_t)amin;
            uint32_t lo = 0u, hi = 0u;
            for (uint32_t i = 0u; i < 16u; i++) {
                uint32_t v = av[i];
                uint32_t best_k = 0u, best_e = 999u;
                for (uint32_t k = 0u; k < 8u; k++) {
                    uint32_t ak = (k == 0u) ? amax : ((k == 1u) ? amin :
                                  (((7u - k) * amax + (k - 1u) * amin + 3u) / 7u));
                    uint32_t e = (v > ak) ? (v - ak) : (ak - v);
                    if (e < best_e) { best_e = e; best_k = k; }
                }
                if (i < 8u) lo |= best_k << (i * 3u);
                else        hi |= best_k << ((i - 8u) * 3u);
            }
            dst[2] = (uint8_t)(lo & 0xFFu); dst[3] = (uint8_t)((lo >> 8) & 0xFFu); dst[4] = (uint8_t)((lo >> 16) & 0xFFu);
            dst[5] = (uint8_t)(hi & 0xFFu); dst[6] = (uint8_t)((hi >> 8) & 0xFFu); dst[7] = (uint8_t)((hi >> 16) & 0xFFu);
            wr_u16(dst + 8u, rgb565(90u, 245u, 255u));
            wr_u16(dst + 10u, rgb565(30u, 140u, 220u));
            wr_u32(dst + 12u, 0x00000000u);
        }
    }
    tex->lpVtbl->Unlock(tex, HX_NULL);
}

/* ============================================================================
 * Part 1: Deterministic 2x4 Parity Sheet
 * ============================================================================ */
static void draw_quad_uv(HX_ID3DDEVICE7 *dev, float x0, float y0, float x1, float y1,
                         float z, uint32_t col) {
    HX_D3DTLVERTEX q[4] = {
        { x0, y0, z, 1.0f, col, 0u, 0.0f, 0.0f },
        { x1, y0, z, 1.0f, col, 0u, 1.0f, 0.0f },
        { x0, y1, z, 1.0f, col, 0u, 0.0f, 1.0f },
        { x1, y1, z, 1.0f, col, 0u, 1.0f, 1.0f }
    };
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, HX_D3DFVF_TLVERTEX, q, 4u, 0u);
}

static void render_parity_sheet(HX_ID3DDEVICE7 *dev, HX_DDS7 *t_mip,
                                HX_DDS7 *t_d1, HX_DDS7 *t_d1a, HX_DDS7 *t_d3, HX_DDS7 *t_d5) {
    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER,
                       0x0014243Cu, 1.0f, 0u);
    dev->lpVtbl->BeginScene(dev);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_NONE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_FALSE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHATESTENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_FOGENABLE, 0u);

    /* Subtle striped backdrop behind DXT3/DXT5 cells to reveal alpha gradients */
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAOP, HX_D3DTOP_DISABLE);
    for (uint32_t i = 0u; i < 8u; i++) {
        uint32_t c = (i & 1u) ? 0x00305080u : 0x00182848u;
        float x0 = 328.0f + (float)(i * 16u);
        draw_quad_uv(dev, x0, 236.0f, x0 + 16.0f, 364.0f, 0.5f, c);
        x0 = 480.0f + (float)(i * 16u);
        draw_quad_uv(dev, x0, 236.0f, x0 + 16.0f, 364.0f, 0.5f, c);
    }

    /* Row 0: Mipmap color-coded LOD steps */
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAOP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTexture(dev, 0u, t_mip);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAGFILTER, HX_D3DTFG_POINT);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MINFILTER, HX_D3DTFN_POINT);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_POINT);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAXMIPLEVEL, 0u);

    draw_quad_uv(dev,  24.0f,  32.0f, 152.0f, 160.0f, 0.5f, 0xFFFFFFFFu); /* 128px L0 Red */
    draw_quad_uv(dev, 176.0f,  64.0f, 240.0f, 128.0f, 0.5f, 0xFFFFFFFFu); /* 64px  L1 Green */
    draw_quad_uv(dev, 264.0f,  80.0f, 296.0f, 112.0f, 0.5f, 0xFFFFFFFFu); /* 32px  L2 Blue */
    draw_quad_uv(dev, 320.0f,  88.0f, 336.0f, 104.0f, 0.5f, 0xFFFFFFFFu); /* 16px  L3 Yellow */

    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAXMIPLEVEL, 2u);
    draw_quad_uv(dev, 360.0f,  64.0f, 424.0f, 128.0f, 0.5f, 0xFFFFFFFFu); /* MAXMIP=2 -> Blue */

    /* Trilinear perspective ramp quad on right of Row 0 */
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAXMIPLEVEL, 0u);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MINFILTER, HX_D3DTFN_LINEAR);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAGFILTER, HX_D3DTFG_LINEAR);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_LINEAR);
    {
        float zn = 1.0f, zf = 18.0f;
        HX_D3DTLVERTEX ramp[4] = {
            { 448.0f, 160.0f, 0.2f, 1.0f / zn, 0xFFFFFFFFu, 0u, 0.0f, 0.0f },
            { 616.0f, 160.0f, 0.2f, 1.0f / zn, 0xFFFFFFFFu, 0u, 2.0f, 0.0f },
            { 504.0f,  32.0f, 0.8f, 1.0f / zf, 0xFFFFFFFFu, 0u, 0.0f, 8.0f },
            { 560.0f,  32.0f, 0.8f, 1.0f / zf, 0xFFFFFFFFu, 0u, 2.0f, 8.0f }
        };
        dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, HX_D3DFVF_TLVERTEX, ramp, 4u, 0u);
    }

    /* Row 1: S3TC DXT1, DXT1-Alpha, DXT3, DXT5 */
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_NONE);
    dev->lpVtbl->SetTexture(dev, 0u, t_d1);
    draw_quad_uv(dev,  24.0f, 236.0f, 152.0f, 364.0f, 0.5f, 0xFFFFFFFFu);

    dev->lpVtbl->SetTexture(dev, 0u, t_d1a);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHATESTENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHAFUNC, HX_D3DCMP_GREATER);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHAREF, 127u);
    draw_quad_uv(dev, 176.0f, 236.0f, 304.0f, 364.0f, 0.5f, 0xFFFFFFFFu);

    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHATESTENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SRCBLEND, HX_D3DBLEND_SRCALPHA);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_DESTBLEND, HX_D3DBLEND_INVSRCALPHA);
    dev->lpVtbl->SetTexture(dev, 0u, t_d3);
    draw_quad_uv(dev, 328.0f, 236.0f, 456.0f, 364.0f, 0.5f, 0xFFFFFFFFu);

    dev->lpVtbl->SetTexture(dev, 0u, t_d5);
    draw_quad_uv(dev, 480.0f, 236.0f, 608.0f, 364.0f, 0.5f, 0xFFFFFFFFu);

    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->EndScene(dev);
}

static uint32_t read_rgb_px(const uint8_t *buf, int32_t pitch, uint32_t bpp, uint32_t x, uint32_t y) {
    if (bpp == 32u) return ((const uint32_t *)(buf + (int32_t)y * pitch))[x] & 0x00FFFFFFu;
    uint16_t p = ((const uint16_t *)(buf + (int32_t)y * pitch))[x];
    uint32_t r = (p >> 11) & 0x1Fu, g = (p >> 5) & 0x3Fu, b = p & 0x1Fu;
    return (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

static uint32_t compare_region(const uint8_t *a, const uint8_t *b, int32_t pitch, uint32_t bpp,
                               uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
    uint64_t sum = 0u;
    uint32_t cnt = 0u;
    for (uint32_t y = y0; y < y1; y += 2u) {
        for (uint32_t x = x0; x < x1; x += 2u) {
            uint32_t ca = read_rgb_px(a, pitch, bpp, x, y);
            uint32_t cb = read_rgb_px(b, pitch, bpp, x, y);
            int32_t dr = (int32_t)((ca >> 16) & 0xFFu) - (int32_t)((cb >> 16) & 0xFFu); if (dr < 0) dr = -dr;
            int32_t dg = (int32_t)((ca >>  8) & 0xFFu) - (int32_t)((cb >>  8) & 0xFFu); if (dg < 0) dg = -dg;
            int32_t db = (int32_t)( ca        & 0xFFu) - (int32_t)( cb        & 0xFFu); if (db < 0) db = -db;
            sum += (uint64_t)(dr + dg + db);
            cnt += 3u;
        }
    }
    return cnt ? udiv64_32_lo(sum, cnt) : 0u;
}

/* ============================================================================
 * Part 2: 3D Perspective Corridor Showcase
 * ============================================================================ */
static void render_corridor_frame(HX_ID3DDEVICE7 *dev, uint32_t frame,
                                  HX_DDS7 *t_mip, HX_DDS7 *t_d1, HX_DDS7 *t_d1a, HX_DDS7 *t_d5) {
    uint32_t phase = (frame / 120u) % 3u;
    float t = (float)frame * 0.045f;
    float z_scroll = (float)(frame % 60u) * (4.0f / 60.0f);
    float cam_x = md_sin(t * 0.7f) * 0.35f;
    float cam_y = md_cos(t * 0.5f) * 0.20f;

    HX_D3DMATRIX mW, mV, mP;
    mat_ident(&mW);
    mat_trans(&mV, -cam_x, -cam_y, z_scroll);
    mat_persp_lh(&mP, 1.5f, (float)W / (float)H, 0.5f, 64.0f);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_VIEW, &mV);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_PROJECTION, &mP);

    dev->lpVtbl->Clear(dev, 0u, HX_NULL, HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER,
                       0x00080C18u, 1.0f, 0u);
    dev->lpVtbl->BeginScene(dev);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_TRUE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZFUNC, HX_D3DCMP_LESSEQUAL);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_CULLMODE, HX_D3DCULL_NONE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_LIGHTING, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHATESTENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_MODULATE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG2, HX_D3DTA_DIFFUSE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAOP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ALPHAARG1, HX_D3DTA_TEXTURE);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ADDRESSU, HX_D3DTADDRESS_WRAP);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_ADDRESSV, HX_D3DTADDRESS_WRAP);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAXMIPLEVEL, 0u);

    if (phase == 0u) {
        dev->lpVtbl->SetTexture(dev, 0u, t_d1);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAGFILTER, HX_D3DTFG_POINT);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MINFILTER, HX_D3DTFN_POINT);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_NONE);
    } else if (phase == 1u) {
        dev->lpVtbl->SetTexture(dev, 0u, t_mip);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAGFILTER, HX_D3DTFG_LINEAR);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MINFILTER, HX_D3DTFN_LINEAR);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_LINEAR);
    } else {
        dev->lpVtbl->SetTexture(dev, 0u, t_d1);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MAGFILTER, HX_D3DTFG_LINEAR);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MINFILTER, HX_D3DTFN_LINEAR);
        dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_LINEAR);
    }

    const uint32_t fvf_l = HX_D3DFVF_XYZ | HX_D3DFVF_DIFFUSE | HX_D3DFVF_TEX1;
    typedef struct { float x, y, z; uint32_t c; float u, v; } LV;

    float cw = 2.2f, ch = 1.6f, z0 = -2.0f, z1 = 54.0f, uv_len = 14.0f;
    uint32_t c_near = 0xFFFFFFFFu, c_far = 0xFF384058u;
    LV floor_q[4] = {
        { -cw, -ch, z0, c_near, 0.0f, 0.0f }, {  cw, -ch, z0, c_near, 2.0f, 0.0f },
        { -cw, -ch, z1, c_far,  0.0f, uv_len }, {  cw, -ch, z1, c_far,  2.0f, uv_len }
    };
    LV ceil_q[4] = {
        { -cw,  ch, z0, c_near, 0.0f, 0.0f }, {  cw,  ch, z0, c_near, 2.0f, 0.0f },
        { -cw,  ch, z1, c_far,  0.0f, uv_len }, {  cw,  ch, z1, c_far,  2.0f, uv_len }
    };
    LV left_q[4] = {
        { -cw, -ch, z0, c_near, 0.0f, 0.0f }, { -cw,  ch, z0, c_near, 1.5f, 0.0f },
        { -cw, -ch, z1, c_far,  0.0f, uv_len }, { -cw,  ch, z1, c_far,  1.5f, uv_len }
    };
    LV right_q[4] = {
        {  cw, -ch, z0, c_near, 0.0f, 0.0f }, {  cw,  ch, z0, c_near, 1.5f, 0.0f },
        {  cw, -ch, z1, c_far,  0.0f, uv_len }, {  cw,  ch, z1, c_far,  1.5f, uv_len }
    };
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, fvf_l, floor_q, 4u, 0u);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, fvf_l, ceil_q,  4u, 0u);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, fvf_l, left_q,  4u, 0u);
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, fvf_l, right_q, 4u, 0u);

    /* Floating DXT1-alpha rotating diamond in center of corridor */
    HX_D3DMATRIX mR, mT;
    mat_rot_z(&mR, t);
    mat_trans(&mT, 0.0f, 0.0f, 10.0f);
    mR._41 = mT._41; mR._42 = mT._42; mR._43 = mT._43;
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mR);
    dev->lpVtbl->SetTexture(dev, 0u, t_d1a);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_MIPFILTER, HX_D3DTFP_NONE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHATESTENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHAFUNC, HX_D3DCMP_GREATER);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHAREF, 127u);
    LV emblem[4] = {
        { -0.9f, -0.9f, 0.0f, 0xFFFFFFFFu, 0.0f, 0.0f },
        {  0.9f, -0.9f, 0.0f, 0xFFFFFFFFu, 1.0f, 0.0f },
        { -0.9f,  0.9f, 0.0f, 0xFFFFFFFFu, 0.0f, 1.0f },
        {  0.9f,  0.9f, 0.0f, 0xFFFFFFFFu, 1.0f, 1.0f }
    };
    dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, fvf_l, emblem, 4u, 0u);

    /* Floating DXT5-alpha glowing rings along corridor */
    mat_ident(&mW);
    dev->lpVtbl->SetTransform(dev, HX_D3DTS_WORLD, &mW);
    dev->lpVtbl->SetTexture(dev, 0u, t_d5);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHATESTENABLE, 0u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_SRCBLEND, HX_D3DBLEND_SRCALPHA);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_DESTBLEND, HX_D3DBLEND_INVSRCALPHA);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 0u);
    for (int i = 2; i >= 0; i--) {
        float rz = 6.0f + (float)i * 6.0f;
        LV ring[4] = {
            { -1.4f, -1.2f, rz, 0xFFFFFFFFu, 0.0f, 0.0f },
            {  1.4f, -1.2f, rz, 0xFFFFFFFFu, 1.0f, 0.0f },
            { -1.4f,  1.2f, rz, 0xFFFFFFFFu, 0.0f, 1.0f },
            {  1.4f,  1.2f, rz, 0xFFFFFFFFu, 1.0f, 1.0f }
        };
        dev->lpVtbl->DrawPrimitive(dev, HX_D3DPT_TRIANGLESTRIP, fvf_l, ring, 4u, 0u);
    }

    /* Phase indicator bar (Red=NoMip, Yellow=DebugMip, Green=DXT1+Trilinear) */
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZWRITEENABLE, 1u);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ZENABLE, HX_D3DZB_FALSE);
    dev->lpVtbl->SetRenderState(dev, HX_D3DRS_ALPHABLENDENABLE, 0u);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLOROP, HX_D3DTOP_SELECTARG1);
    dev->lpVtbl->SetTextureStageState(dev, 0u, HX_D3DTSS_COLORARG1, HX_D3DTA_DIFFUSE);
    uint32_t bar_col = (phase == 0u) ? 0x00FF2020u : ((phase == 1u) ? 0x00FFE020u : 0x0020FF40u);
    draw_quad_uv(dev, 16.0f, 14.0f, 128.0f, 26.0f, 0.1f, bar_col);
    dev->lpVtbl->EndScene(dev);
}

/* ============================================================================
 * Entry Point
 * ============================================================================ */
HX_NO_SSE void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);

    char dev_mode[16]; md_copy(dev_mode, "nv11", sizeof(dev_mode));
    char log_path[64]; md_copy(log_path, "MIPDXT.TXT", sizeof(log_path));
    uint32_t bpp = 16u, frames = 360u, settle_ms = 3500u;
    uint32_t novsync = 0u, noparity = 0u;

    const char *cp = GetCommandLineA();
    char tok[64];
    (void)next_arg(&cp, tok, sizeof(tok));
    while (next_arg(&cp, tok, sizeof(tok))) {
        if (md_eqi(tok, "--dev") && next_arg(&cp, tok, sizeof(tok))) md_copy(dev_mode, tok, sizeof(dev_mode));
        else if (md_eqi(tok, "--bpp") && next_arg(&cp, tok, sizeof(tok))) bpp = parse_u32(tok);
        else if (md_eqi(tok, "--frames") && next_arg(&cp, tok, sizeof(tok))) frames = parse_u32(tok);
        else if (md_eqi(tok, "--settle") && next_arg(&cp, tok, sizeof(tok))) settle_ms = parse_u32(tok);
        else if (md_eqi(tok, "--novsync")) novsync = 1u;
        else if (md_eqi(tok, "--noparity")) noparity = 1u;
        else if (md_eqi(tok, "--log") && next_arg(&cp, tok, sizeof(tok))) md_copy(log_path, tok, sizeof(log_path));
    }
    if (bpp != 32u) bpp = 16u;
    if (md_eqi(dev_mode, "v2")) bpp = 16u; /* Voodoo2 SST-2 is 16bpp only */

    g_hLog = CreateFileA(log_path, GENERIC_WRITE, 0u, HX_NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    log_str("=== HX-DOS-X MIPDXT (Mipmap + S3TC/DXT1-5) ===\r\n");
    log_str("MODE="); log_str(dev_mode);
    log_str(" BPP="); log_u32(bpp);
    log_str(" VSYNC="); log_u32(novsync ? 0u : 1u);
    log_str(" FRAMES="); log_u32(frames);
    log_str("\r\n");

    uint32_t exit_code = 1u;
    MD_DD7 *dd7 = HX_NULL;
    HX_ID3D7 *d3d7 = HX_NULL;
    HX_DDS7 *primary = HX_NULL, *back = HX_NULL, *zbuf = HX_NULL;
    HX_DDS7 *t_mip = HX_NULL, *t_d1 = HX_NULL, *t_d1a = HX_NULL, *t_d3 = HX_NULL, *t_d5 = HX_NULL;
    HX_ID3DDEVICE7 *dev = HX_NULL;

    if (DirectDrawCreateEx(HX_NULL, (void **)&dd7, &HX_IID_IDirectDraw7, HX_NULL) != HX_DD_OK || !dd7) {
        log_str("FAIL DirectDrawCreateEx\r\n"); goto done;
    }
    if (dd7->lpVtbl->QueryInterface(dd7, &HX_IID_IDirect3D7, (void **)&d3d7) != HX_S_OK || !d3d7) {
        log_str("FAIL QI IDirect3D7\r\n"); goto done;
    }
    d3d7->lpVtbl->EnumDevices(d3d7, cb_enum_dev, HX_NULL);

    if (dd7->lpVtbl->SetCooperativeLevel(dd7, HX_NULL, HX_DDSCL_EXCLUSIVE | HX_DDSCL_FULLSCREEN) != HX_DD_OK ||
        dd7->lpVtbl->SetDisplayMode(dd7, W, H, bpp, 0u, 0u) != HX_DD_OK) {
        log_str("FAIL SetDisplayMode\r\n"); goto done;
    }

    HX_DDSURFACEDESC2 pd; md_zero(&pd, sizeof(pd));
    pd.dwSize = sizeof(pd);
    pd.dwFlags = HX_DDSD_CAPS | HX_DDSD_BACKBUFFERCOUNT;
    pd.ddsCaps.dwCaps = HX_DDSCAPS_PRIMARYSURFACE | HX_DDSCAPS_FLIP | HX_DDSCAPS_COMPLEX | HX_DDSCAPS_3DDEVICE;
    pd.dwBackBufferCount = 1u;
    if (dd7->lpVtbl->CreateSurface(dd7, &pd, (void **)&primary, HX_NULL) != HX_DD_OK) {
        log_str("FAIL primary\r\n"); goto restore;
    }
    HX_DDSCAPS2 bc = { HX_DDSCAPS_BACKBUFFER, 0u, 0u, 0u };
    if (primary->lpVtbl->GetAttachedSurface(primary, &bc, (void **)&back) != HX_DD_OK) {
        log_str("FAIL backbuffer\r\n"); goto restore;
    }

    HX_DDSURFACEDESC2 zd; md_zero(&zd, sizeof(zd));
    zd.dwSize = sizeof(zd);
    zd.dwFlags = HX_DDSD_CAPS | HX_DDSD_WIDTH | HX_DDSD_HEIGHT | HX_DDSD_PIXELFORMAT;
    zd.dwWidth = W; zd.dwHeight = H;
    zd.ddsCaps.dwCaps = HX_DDSCAPS_ZBUFFER | HX_DDSCAPS_SYSTEMMEMORY;
    zd.ddpfPixelFormat.dwSize = 32u;
    if (bpp == 32u) {
        zd.ddpfPixelFormat.dwFlags = HX_DDPF_ZBUFFER | HX_DDPF_STENCILBUFFER;
        zd.ddpfPixelFormat.dwRGBBitCount = 32u;
        zd.ddpfPixelFormat.dwRBitMask = 8u;
        zd.ddpfPixelFormat.dwGBitMask = 0x00FFFFFFu;
        zd.ddpfPixelFormat.dwBBitMask = 0xFF000000u;
    } else {
        zd.ddpfPixelFormat.dwFlags = HX_DDPF_ZBUFFER;
        zd.ddpfPixelFormat.dwRGBBitCount = 16u;
        zd.ddpfPixelFormat.dwGBitMask = 0xFFFFu;
    }
    if (dd7->lpVtbl->CreateSurface(dd7, &zd, (void **)&zbuf, HX_NULL) != HX_DD_OK) {
        log_str("FAIL zbuf\r\n"); goto restore;
    }
    back->lpVtbl->AddAttachedSurface(back, zbuf);

    t_mip = create_rgb565_mip_tex(dd7, 128u, 128u);
    t_d1  = create_dxt_tex(dd7, 128u, 128u, HX_FOURCC_DXT1, 1u);
    t_d1a = create_dxt_tex(dd7,  64u,  64u, HX_FOURCC_DXT1, 0u);
    t_d3  = create_dxt_tex(dd7,  64u,  64u, HX_FOURCC_DXT3, 0u);
    t_d5  = create_dxt_tex(dd7,  64u,  64u, HX_FOURCC_DXT5, 0u);
    if (!t_mip || !t_d1 || !t_d1a || !t_d3 || !t_d5) {
        log_str("FAIL create textures\r\n"); goto restore;
    }
    fill_color_coded_mips(t_mip);
    fill_dxt1_checker_mips(t_d1);
    fill_dxt1_alpha_diamond(t_d1a);
    fill_dxt3_alpha_ramp(t_d3);
    fill_dxt5_radial_glow(t_d5);

    const hx_guid_t *target_guid = &HX_IID_IDirect3DRGBDevice;
    uint32_t is_nv11 = 0u, is_v2 = 0u;
    if (md_eqi(dev_mode, "nv11") && g_has_nv11) {
        target_guid = &HX_IID_IDirect3DTnLHalDevice; is_nv11 = 1u;
    } else if (md_eqi(dev_mode, "v2") && g_has_v2) {
        target_guid = &HX_IID_IDirect3DHALDevice; is_v2 = 1u;
    } else if (!md_eqi(dev_mode, "sw")) {
        log_str("WARN requested device unavailable, falling back to SW\r\n");
    }

    if (d3d7->lpVtbl->CreateDevice(d3d7, target_guid, back, &dev) != HX_D3D_OK || !dev) {
        log_str("FAIL CreateDevice\r\n"); goto restore;
    }
    dev->lpVtbl->EnumTextureFormats(dev, cb_enum_tfmt, HX_NULL);
    log_str("TEX_FMTS="); log_u32(g_tfmt_cnt);
    log_str(" DXT_MASK="); log_u32(g_dxt_mask);
    log_str("\r\n");

    uint32_t flip_flags = novsync ? HX_DDFLIP_NOVSYNC : HX_DDFLIP_WAIT;

    /* Part 1: Parity Sheet */
    render_parity_sheet(dev, t_mip, t_d1, t_d1a, t_d3, t_d5);
    primary->lpVtbl->Flip(primary, HX_NULL, flip_flags);

    uint32_t parity_ok = 1u;
    if (!noparity && is_nv11) {
        uint8_t *hw_copy = (uint8_t *)VirtualAlloc(HX_NULL, W * H * (bpp >> 3),
                                                   MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        HX_DDSURFACEDESC2 ld; md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
        if (hw_copy && back->lpVtbl->Lock(back, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
            /* Note: we flipped once, so re-render on backbuffer to capture clean HW pixels */
            back->lpVtbl->Unlock(back, HX_NULL);
            render_parity_sheet(dev, t_mip, t_d1, t_d1a, t_d3, t_d5);
            HX_D3D7_NV11_HWINFO hw; md_zero(&hw, sizeof(hw));
            dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_NV11_HW, &hw, sizeof(hw));

            md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
            if (back->lpVtbl->Lock(back, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
                uint32_t row_b = W * (bpp >> 3);
                for (uint32_t y = 0u; y < H; y++) {
                    const uint8_t *s = (const uint8_t *)ld.lpSurface + y * (uint32_t)ld.lPitch;
                    uint8_t *d = hw_copy + y * row_b;
                    for (uint32_t x = 0u; x < row_b; x++) d[x] = s[x];
                }
                back->lpVtbl->Unlock(back, HX_NULL);
            }
            /* Render SW-SSE1 reference into same backbuffer */
            HX_ID3DDEVICE7 *swdev = HX_NULL;
            if (d3d7->lpVtbl->CreateDevice(d3d7, &HX_IID_IDirect3DRGBDevice, back, &swdev) == HX_D3D_OK && swdev) {
                render_parity_sheet(swdev, t_mip, t_d1, t_d1a, t_d3, t_d5);
                swdev->lpVtbl->Release(swdev);
            }
            md_zero(&ld, sizeof(ld)); ld.dwSize = sizeof(ld);
            uint32_t d_mip = 999u, d_dxt = 999u;
            if (back->lpVtbl->Lock(back, HX_NULL, &ld, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK && ld.lpSurface) {
                d_mip = compare_region(hw_copy, (const uint8_t *)ld.lpSurface, ld.lPitch, bpp, 24u, 32u, 424u, 160u);
                d_dxt = compare_region(hw_copy, (const uint8_t *)ld.lpSurface, ld.lPitch, bpp, 24u, 236u, 608u, 364u);
                back->lpVtbl->Unlock(back, HX_NULL);
            }
            log_str("NV11_PARITY MIP_DIFF="); log_u32(d_mip);
            log_str(" DXT_DIFF="); log_u32(d_dxt);
            log_str(" PGRAPH_INTR="); log_hex8(hw.pgraph_intr);
            log_str(" TEX_UP="); log_u32(hw.tex_uploads);
            log_str("\r\n");
            parity_ok = (hw.pgraph_intr == 0u && d_mip <= 12u && d_dxt <= 12u) ? 1u : 0u;
            log_str("MIPDXT_PARITY="); log_str(parity_ok ? "PASS" : "FAIL"); log_str("\r\n");
            /* Restore HW parity sheet on screen during settle wait */
            render_parity_sheet(dev, t_mip, t_d1, t_d1a, t_d3, t_d5);
            primary->lpVtbl->Flip(primary, HX_NULL, flip_flags);
        }
        if (hw_copy) VirtualFree(hw_copy, 0u, MEM_RELEASE);
    } else if (is_v2) {
        log_str("MIPDXT_PARITY=SKIP_V2_HW_FB\r\n");
    }

    if (settle_ms > 0u) Sleep(settle_ms);

    /* Part 2: 3D Perspective Corridor Showcase */
    HX_LARGE_INTEGER qpf_li, t0, t1;
    qpf_li.QuadPart = 0; t0.QuadPart = 0; t1.QuadPart = 0;
    QueryPerformanceFrequency(&qpf_li);
    QueryPerformanceCounter(&t0);
    uint32_t done_frames = 0u;
    for (uint32_t f = 0u; f < frames; f++) {
        if (poll_escape()) break;
        render_corridor_frame(dev, f, t_mip, t_d1, t_d1a, t_d5);
        primary->lpVtbl->Flip(primary, HX_NULL, flip_flags);
        done_frames++;
    }
    QueryPerformanceCounter(&t1);

    uint32_t fps_x10 = 0u;
    if (qpf_li.QuadPart > 0 && done_frames > 0u && t1.QuadPart > t0.QuadPart) {
        uint64_t dt = (uint64_t)(t1.QuadPart - t0.QuadPart);
        uint32_t us = udiv64_32_lo(dt * 1000000ull, (uint32_t)qpf_li.QuadPart);
        if (us > 0u) fps_x10 = udiv64_32_lo((uint64_t)done_frames * 10000000ull, us);
    }
    log_str("CORRIDOR_FRAMES="); log_u32(done_frames);
    log_str(" FPS_X10="); log_u32(fps_x10);
    log_str("\r\n");

    if (is_nv11) {
        HX_D3D7_NV11_HWINFO hw; md_zero(&hw, sizeof(hw));
        dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_NV11_HW, &hw, sizeof(hw));
        log_str("END_INTR="); log_hex8(hw.pgraph_intr);
        log_str(" TRIS="); log_u32(hw.tris_out);
        log_str(" TEX_UP="); log_u32(hw.tex_uploads);
        log_str("\r\n");
        if (hw.pgraph_intr != 0u) parity_ok = 0u;
    } else if (is_v2) {
        HX_D3D7_V2_HWINFO v2i; md_zero(&v2i, sizeof(v2i));
        dev->lpVtbl->GetInfo(dev, HX_D3D7_DEVINFOID_V2_HW, &v2i, sizeof(v2i));
        log_str("V2_CLK="); log_u32(v2i.grx_clk_mhz);
        log_str(" SWAPS="); log_u32(v2i.swaps);
        log_str(" HOLES="); log_u32(v2i.cmdfifo_holes);
        log_str(" TRIS="); log_u32(v2i.fbi_tris_out);
        log_str(" PX_OUT="); log_u32(v2i.fbi_pixels_out);
        log_str("\r\n");
        if (v2i.cmdfifo_holes != 0u || v2i.fbi_tris_out == 0u) parity_ok = 0u;
    }

    exit_code = (parity_ok && g_dxt_mask == 7u && done_frames > 0u) ? 0u : 1u;
    log_str("MIPDXT_RESULT="); log_str((exit_code == 0u) ? "PASS" : "FAIL"); log_str("\r\n");

restore:
    if (dev) dev->lpVtbl->Release(dev);
    if (t_d5) t_d5->lpVtbl->Release(t_d5);
    if (t_d3) t_d3->lpVtbl->Release(t_d3);
    if (t_d1a) t_d1a->lpVtbl->Release(t_d1a);
    if (t_d1) t_d1->lpVtbl->Release(t_d1);
    if (t_mip) t_mip->lpVtbl->Release(t_mip);
    if (zbuf) zbuf->lpVtbl->Release(zbuf);
    if (back) back->lpVtbl->Release(back);
    if (primary) primary->lpVtbl->Release(primary);
    dd7->lpVtbl->RestoreDisplayMode(dd7);
done:
    if (d3d7) d3d7->lpVtbl->Release(d3d7);
    if (dd7) dd7->lpVtbl->Release(dd7);
    if (g_hLog != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_hLog); CloseHandle(g_hLog); }
    ExitProcess(exit_code);
}
