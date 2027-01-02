/*
 * FONTTEST.EXE - Freestanding Unicode HXFNT1 Font Atlas Verifier & Demo
 *
 * Strictly freestanding Win32 C11, zero CRT/libgcc, zero SSE2 instructions.
 * Dual-logs to stdout and FONT_LOG.TXT.
 *
 * Usage:
 *   FONTTEST.EXE <font16.hxf> [font24.hxf] [--auto] [--res 800|640] [--log <file>]
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"
#include "hxdosx/dsound_mix.h"
#include "hxdosx/font_atlas.h"

#define STD_INPUT_HANDLE      ((uint32_t)-10)
#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define HX_GENERIC_READ       0x80000000u
#define HX_GENERIC_WRITE      0x40000000u
#define HX_FILE_SHARE_RD      0x00000001u
#define HX_OPEN_EXISTING      3u
#define HX_CREATE_ALWAYS      2u
#define HX_FILE_ATTR_NORM     0x00000080u
#define HX_INVALID_HANDLE     ((void *)(intptr_t)-1)
#define HX_MEM_COMMIT         0x00001000u
#define HX_MEM_RELEASE        0x00008000u
#define HX_PAGE_RW            0x00000004u
#define KEY_EVENT             0x0001u

#define DD_OK                 0x00000000u
#define DDSCL_FULLSCREEN      0x00000001u
#define DDSCL_EXCLUSIVE       0x00000010u
#define DDSD_CAPS             0x00000001u
#define DDSD_HEIGHT           0x00000002u
#define DDSD_WIDTH            0x00000004u
#define DDSD_PIXELFORMAT      0x00001000u
#define DDSCAPS_OFFSCREENPLAIN 0x00000040u
#define DDSCAPS_PRIMARYSURFACE 0x00000200u
#define DDSCAPS_SYSTEMMEMORY  0x00000800u
#define DDPF_RGB              0x00000040u
#define DDLOCK_WAIT           0x00000001u

extern void *   HX_STDCALL GetStdHandle(uint32_t n);
extern char *   HX_STDCALL GetCommandLineA(void);
extern void *   HX_STDCALL CreateFileA(const char *p, uint32_t acc, uint32_t sh, void *sec, uint32_t disp, uint32_t attr, void *tpl);
extern HX_BOOL  HX_STDCALL ReadFile(void *hf, void *b, uint32_t n, uint32_t *nr, void *ov);
extern HX_BOOL  HX_STDCALL WriteFile(void *hf, const void *b, uint32_t n, uint32_t *nw, void *ov);
extern uint32_t HX_STDCALL GetFileSize(void *hf, uint32_t *hi);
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

typedef struct { uint32_t lo, hi; } FT_DDCOLORKEY;
typedef struct { uint32_t dwCaps; } FT_DDSCAPS;
typedef struct {
    uint32_t dwSize, dwFlags, dwFourCC, dwRGBBitCount;
    uint32_t dwRBitMask, dwGBitMask, dwBBitMask, dwRGBAlphaBitMask;
} FT_DDPIXELFORMAT;
typedef struct {
    uint32_t         dwSize, dwFlags, dwHeight, dwWidth;
    int32_t          lPitch;
    uint32_t         dwBackBufferCount, dwRefreshRate, dwAlphaBitDepth, dwReserved;
    void            *lpSurface;
    FT_DDCOLORKEY    ddckCKDestOverlay, ddckCKDestBlt, ddckCKSrcOverlay, ddckCKSrcBlt;
    FT_DDPIXELFORMAT ddpfPixelFormat;
    FT_DDSCAPS       ddsCaps;
} FT_DDSURFACEDESC;
typedef struct __attribute__((packed)) {
    uint16_t EventType, Pad;
    int32_t  bKeyDown;
    uint16_t wRepeatCount, wVirtualKeyCode, wVirtualScanCode, UnicodeChar;
    uint32_t dwControlKeyState;
} FT_INPUT_RECORD;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *Compact)(void *);
    uint32_t (HX_STDCALL *CreateClipper)(void *, uint32_t, void **, void *);
    uint32_t (HX_STDCALL *CreatePalette)(void *, uint32_t, void *, void **, void *);
    uint32_t (HX_STDCALL *CreateSurface)(void *, FT_DDSURFACEDESC *, void **, void *);
    uint32_t (HX_STDCALL *DuplicateSurface)(void *, void *, void **);
    uint32_t (HX_STDCALL *EnumDisplayModes)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *EnumSurfaces)(void *, uint32_t, void *, void *, void *);
    uint32_t (HX_STDCALL *FlipToGDISurface)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, void *, void *);
    uint32_t (HX_STDCALL *GetDisplayMode)(void *, FT_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *GetFourCCCodes)(void *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetGDISurface)(void *, void **);
    uint32_t (HX_STDCALL *GetMonitorFrequency)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetScanLine)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetVerticalBlankStatus)(void *, int32_t *);
    uint32_t (HX_STDCALL *Initialize)(void *, const hx_guid_t *);
    uint32_t (HX_STDCALL *RestoreDisplayMode)(void *);
    uint32_t (HX_STDCALL *SetCooperativeLevel)(void *, void *, uint32_t);
    uint32_t (HX_STDCALL *SetDisplayMode2)(void *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
} FT_DD7_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *AddAttachedSurface)(void *, void *);
    uint32_t (HX_STDCALL *AddOverlayDirtyRect)(void *, void *);
    uint32_t (HX_STDCALL *Blt)(void *, void *, void *, void *, uint32_t, void *);
    uint32_t (HX_STDCALL *BltBatch)(void *, void *, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *BltFast)(void *, uint32_t, uint32_t, void *, void *, uint32_t);
    uint32_t (HX_STDCALL *DeleteAttachedSurface)(void *, uint32_t, void *);
    uint32_t (HX_STDCALL *EnumAttachedSurfaces)(void *, void *, void *);
    uint32_t (HX_STDCALL *EnumOverlayZOrders)(void *, uint32_t, void *, void *);
    uint32_t (HX_STDCALL *Flip)(void *, void *, uint32_t);
    uint32_t (HX_STDCALL *GetAttachedSurface)(void *, FT_DDSCAPS *, void **);
    uint32_t (HX_STDCALL *GetBltStatus)(void *, uint32_t);
    uint32_t (HX_STDCALL *GetCaps)(void *, FT_DDSCAPS *);
    uint32_t (HX_STDCALL *GetClipper)(void *, void **);
    uint32_t (HX_STDCALL *GetColorKey)(void *, uint32_t, FT_DDCOLORKEY *);
    uint32_t (HX_STDCALL *GetDC)(void *, void **);
    uint32_t (HX_STDCALL *GetFlipStatus)(void *, uint32_t);
    uint32_t (HX_STDCALL *GetOverlayPosition)(void *, int32_t *, int32_t *);
    uint32_t (HX_STDCALL *GetPalette)(void *, void **);
    uint32_t (HX_STDCALL *GetPixelFormat)(void *, FT_DDPIXELFORMAT *);
    uint32_t (HX_STDCALL *GetSurfaceDesc)(void *, FT_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *Initialize)(void *, void *, FT_DDSURFACEDESC *);
    uint32_t (HX_STDCALL *IsLost)(void *);
    uint32_t (HX_STDCALL *Lock)(void *, void *, FT_DDSURFACEDESC *, uint32_t, void *);
    uint32_t (HX_STDCALL *ReleaseDC)(void *, void *);
    uint32_t (HX_STDCALL *Restore)(void *);
    uint32_t (HX_STDCALL *SetClipper)(void *, void *);
    uint32_t (HX_STDCALL *SetColorKey)(void *, uint32_t, FT_DDCOLORKEY *);
    uint32_t (HX_STDCALL *SetOverlayPosition)(void *, int32_t, int32_t);
    uint32_t (HX_STDCALL *SetPalette)(void *, void *);
    uint32_t (HX_STDCALL *Unlock)(void *, void *);
} FT_DDS_VTBL;

#define VTBL(obj, T) (*(T **)(obj))

static const hx_guid_t kIID_IDirectDraw7 = {
    0x15E65EC0u, 0x3B9Cu, 0x11D2u, { 0xB9u, 0x2Fu, 0x00u, 0x60u, 0x97u, 0x97u, 0xEAu, 0x5Bu }
};

static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;
static void *g_hLog = HX_INVALID_HANDLE;
static uint64_t g_qpf = 1ULL;

static HX_NO_SSE uint32_t c_len(const char *s) { uint32_t n = 0u; while (s[n]) n++; return n; }
static HX_NO_SSE void c_zero(void *p, uint32_t n) { uint8_t *b = (uint8_t *)p; for (uint32_t i = 0u; i < n; i++) b[i] = 0u; }
static HX_NO_SSE void c_copy(void *d, const void *s, uint32_t n) {
    uint8_t *db = (uint8_t *)d; const uint8_t *sb = (const uint8_t *)s;
    for (uint32_t i = 0u; i < n; i++) db[i] = sb[i];
}
static HX_NO_SSE void log_str(const char *s) {
    uint32_t n = c_len(s), w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, n, &w, HX_NULL);
    if (g_hLog != HX_INVALID_HANDLE) WriteFile(g_hLog, s, n, &w, HX_NULL);
}
static HX_NO_SSE void log_u32(uint32_t v) {
    char b[16], r[16]; int i = 0, j = 0;
    if (!v) b[i++] = '0';
    else {
        while (v) { uint32_t q = v / 10u; r[j++] = (char)('0' + (v - q * 10u)); v = q; }
        while (j) b[i++] = r[--j];
    }
    b[i] = '\0'; log_str(b);
}
static HX_NO_SSE void log_hex(uint32_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char b[11]; b[0] = '0'; b[1] = 'x';
    for (int i = 0; i < 8; i++) b[2 + i] = hx[(v >> ((7 - i) * 4)) & 0xFu];
    b[10] = '\0'; log_str(b);
}
static HX_NO_SSE int32_t c_strieq(const char *a, const char *b) {
    while (*a && *b) {
        uint8_t ca = (uint8_t)*a++, cb = (uint8_t)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return (*a == '\0' && *b == '\0');
}
static HX_NO_SSE const char *next_arg(const char **pp, char *out, uint32_t out_sz) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') { *pp = p; return HX_NULL; }
    uint8_t q = 0u; if (*p == '"') { q = 1u; p++; }
    uint32_t i = 0u;
    while (*p && (q ? (*p != '"') : (*p != ' ' && *p != '\t'))) {
        if (i + 1u < out_sz) out[i++] = *p;
        p++;
    }
    if (q && *p == '"') p++;
    out[i] = '\0'; *pp = p; return out;
}
static HX_NO_SSE uint32_t parse_u32(const char *s) {
    uint32_t v = 0u; while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s - '0'); s++; } return v;
}
static HX_NO_SSE uint32_t crc32_bytes(const uint8_t *buf, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    return ~crc;
}
static HX_NO_SSE uint64_t qpc_now(void) {
    HX_LARGE_INTEGER li; li.QuadPart = 0; QueryPerformanceCounter(&li); return (uint64_t)li.QuadPart;
}

static HX_NO_SSE uint8_t *load_file_mem(const char *path, uint32_t *out_sz) {
    void *hf = CreateFileA(path, HX_GENERIC_READ, HX_FILE_SHARE_RD, HX_NULL,
                           HX_OPEN_EXISTING, HX_FILE_ATTR_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) return HX_NULL;
    uint32_t sz = GetFileSize(hf, HX_NULL);
    if (sz < 32u || sz > 24u * 1024u * 1024u) { CloseHandle(hf); return HX_NULL; }
    uint8_t *buf = (uint8_t *)VirtualAlloc(HX_NULL, sz, HX_MEM_COMMIT, HX_PAGE_RW);
    uint32_t nr = 0u;
    if (!buf || !ReadFile(hf, buf, sz, &nr, HX_NULL) || nr != sz) {
        if (buf) VirtualFree(buf, 0u, HX_MEM_RELEASE);
        CloseHandle(hf);
        return HX_NULL;
    }
    CloseHandle(hf);
    *out_sz = sz;
    return buf;
}

static HX_NO_SSE void fill_rect_565(uint16_t *fb, uint32_t pitch, uint32_t fw, uint32_t fh,
                                    uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t col) {
    for (uint32_t yy = y; yy < y + h && yy < fh; yy++) {
        uint16_t *row = (uint16_t *)((uint8_t *)fb + yy * pitch);
        for (uint32_t xx = x; xx < x + w && xx < fw; xx++) row[xx] = col;
    }
}

static HX_NO_SSE void blit_atlas_preview_565(uint16_t *fb, uint32_t pitch, uint32_t fw, uint32_t fh,
                                             const hx_font_t *f, uint32_t dx, uint32_t dy, uint32_t size) {
    uint32_t aw = f->hdr->atlas_w;
    uint32_t ah = f->hdr->atlas_h;
    const uint8_t *pg = f->pages;
    fill_rect_565(fb, pitch, fw, fh, dx - 1u, dy - 1u, size + 2u, size + 2u, 0x39E7u);
    for (uint32_t y = 0u; y < size && dy + y < fh; y++) {
        uint32_t sy = (y * ah) / size;
        uint16_t *row = (uint16_t *)((uint8_t *)fb + (dy + y) * pitch);
        for (uint32_t x = 0u; x < size && dx + x < fw; x++) {
            uint32_t sx = (x * aw) / size;
            uint8_t a = pg[sy * aw + sx];
            row[dx + x] = (uint16_t)(((a >> 3) << 11) | ((a >> 2) << 5) | (a >> 3));
        }
    }
}

static HX_NO_SSE void wait_any_key(void) {
    if (!g_hIn) { Sleep(3000u); return; }
    for (;;) {
        uint32_t cnt = 0u;
        if (GetNumberOfConsoleInputEvents(g_hIn, &cnt) && cnt > 0u) {
            FT_INPUT_RECORD rec; uint32_t rd = 0u;
            if (ReadConsoleInputA(g_hIn, &rec, 1u, &rd) && rd > 0u &&
                rec.EventType == KEY_EVENT && rec.bKeyDown) {
                return;
            }
        }
        Sleep(20u);
    }
}

static uint16_t g_test16[320 * 120];
static uint32_t g_test32[320 * 120];

HX_STDCALL HX_NO_SSE uint32_t main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);

    HX_LARGE_INTEGER li; li.QuadPart = 1; QueryPerformanceFrequency(&li);
    g_qpf = (uint64_t)(li.QuadPart > 0 ? li.QuadPart : 1);

    const char *cmd = GetCommandLineA();
    char tok[160], f1_path[160], f2_path[160], log_path[160];
    f1_path[0] = '\0'; f2_path[0] = '\0';
    c_copy(log_path, "FONT_LOG.TXT", 13u);
    uint8_t is_auto = 0u;
    uint32_t req_res = 800u;

    (void)next_arg(&cmd, tok, sizeof(tok));
    while (next_arg(&cmd, tok, sizeof(tok))) {
        if (c_strieq(tok, "--auto")) is_auto = 1u;
        else if (c_strieq(tok, "--res") && next_arg(&cmd, tok, sizeof(tok))) req_res = parse_u32(tok);
        else if (c_strieq(tok, "--log") && next_arg(&cmd, tok, sizeof(tok))) c_copy(log_path, tok, c_len(tok) + 1u);
        else if (f1_path[0] == '\0') c_copy(f1_path, tok, c_len(tok) + 1u);
        else if (f2_path[0] == '\0') c_copy(f2_path, tok, c_len(tok) + 1u);
    }

    g_hLog = CreateFileA(log_path, HX_GENERIC_WRITE, HX_FILE_SHARE_RD, HX_NULL,
                         HX_CREATE_ALWAYS, HX_FILE_ATTR_NORM, HX_NULL);

    log_str("=== HX-DOS-X FONTTEST (HXFNT1 Unicode Glyph Atlas) ===\r\n");
    if (f1_path[0] == '\0') {
        log_str("Usage: FONTTEST.EXE <font16.hxf> [font24.hxf] [--auto] [--res 800|640]\r\n");
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    uint32_t f1_sz = 0u, f2_sz = 0u;
    uint8_t *f1_buf = load_file_mem(f1_path, &f1_sz);
    hx_font_t f1, f2;
    c_zero(&f1, sizeof(f1)); c_zero(&f2, sizeof(f2));
    if (!f1_buf || !hx_font_init_from_memory(&f1, f1_buf, f1_sz)) {
        log_str("ERROR: failed loading font "); log_str(f1_path); log_str("\r\nFONTTEST_RESULT=FAIL\r\n");
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }
    log_str("  FONT1="); log_str(f1_path);
    log_str(" PX="); log_u32(f1.hdr->pixel_height);
    log_str(" GLYPHS="); log_u32(f1.hdr->glyph_count);
    log_str(" PAGES="); log_u32(f1.hdr->page_count);
    log_str(" ATLAS="); log_u32(f1.hdr->atlas_w); log_str("x"); log_u32(f1.hdr->atlas_h);
    log_str("\r\n");

    uint8_t *f2_buf = HX_NULL;
    uint8_t has_f2 = 0u;
    if (f2_path[0] != '\0') {
        f2_buf = load_file_mem(f2_path, &f2_sz);
        if (f2_buf && hx_font_init_from_memory(&f2, f2_buf, f2_sz)) {
            has_f2 = 1u;
            log_str("  FONT2="); log_str(f2_path);
            log_str(" PX="); log_u32(f2.hdr->pixel_height);
            log_str(" GLYPHS="); log_u32(f2.hdr->glyph_count);
            log_str(" PAGES="); log_u32(f2.hdr->page_count);
            log_str("\r\n");
        }
    }

    /* 1. UTF-8 decode + binary search lookup + fallback + measure check */
    const char *sample = "HX-DOS-X 中文測試";
    uint32_t mw = 0u, mh = 0u;
    hx_font_measure_utf8(&f1, sample, &mw, &mh);
    const hx_font_glyph_t *g_a = hx_font_find_exact(&f1, 'A');
    const hx_font_glyph_t *g_zh = hx_font_find_exact(&f1, 0x4E2Du); /* 中 */
    const hx_font_glyph_t *g_miss = hx_font_find_glyph(&f1, 0x1F600u); /* fallback -> '?' */
    uint32_t utf8_ok = (g_a != HX_NULL && g_zh != HX_NULL && g_miss != HX_NULL &&
                        g_miss->codepoint == '?' && mw > 40u && mh >= f1.hdr->pixel_height) ? 1u : 0u;
    log_str("  MEASURE_W="); log_u32(mw); log_str(" MEASURE_H="); log_u32(mh); log_str("\r\n");
    log_str(utf8_ok ? "FONT_UTF8_API=PASS\r\n" : "FONT_UTF8_API=FAIL\r\n");

    /* 2. Deterministic RGB565 & XRGB8888 rendering + CRC32 + shadow */
    for (uint32_t i = 0u; i < 320u * 120u; i++) { g_test16[i] = 0x0842u; g_test32[i] = 0x00101828u; }
    uint32_t d16 = hx_font_draw_rgb565(&f1, g_test16, 320u * 2u, 320u, 120u, 8, 8, sample, 0xFFE866u, 0x000000u, 1u);
    uint32_t d32 = hx_font_draw_xrgb8888(&f1, g_test32, 320u * 4u, 320u, 120u, 8, 8, sample, 0xFFE866u, 0x000000u, 1u);
    uint32_t crc16 = crc32_bytes((const uint8_t *)g_test16, sizeof(g_test16));
    uint32_t crc32 = crc32_bytes((const uint8_t *)g_test32, sizeof(g_test32));
    uint32_t nz16 = 0u, nz32 = 0u;
    for (uint32_t i = 0u; i < 320u * 120u; i++) {
        if (g_test16[i] != 0x0842u) nz16++;
        if (g_test32[i] != 0x00101828u) nz32++;
    }
    uint32_t ren_ok = (d16 == 13u && d32 == 13u && nz16 > 50u && nz32 > 50u) ? 1u : 0u;
    log_str("  FONT_CRC_16="); log_hex(crc16);
    log_str(" FONT_CRC_32="); log_hex(crc32);
    log_str(" NZ16="); log_u32(nz16);
    log_str(" NZ32="); log_u32(nz32);
    log_str("\r\n");
    log_str(ren_ok ? "FONT_RENDER_CRC=PASS\r\n" : "FONT_RENDER_CRC=FAIL\r\n");

    /* 3. RDTSC throughput benchmark */
    uint64_t t0 = qpc_now();
    uint32_t total_g = 0u;
    for (int it = 0; it < 100; it++) {
        total_g += hx_font_draw_rgb565(&f1, g_test16, 320u * 2u, 320u, 120u, 8, 40, sample, 0xFFFFFFu, 0x000000u, 0u);
    }
    uint64_t dt = qpc_now() - t0;
    uint32_t el_us = (uint32_t)hx_udiv64_32(dt * 1000000ULL, (uint32_t)(g_qpf > 0xFFFFFFFFULL ? 0xFFFFFFFFu : g_qpf));
    uint32_t gps = (el_us > 0u) ? hx_udiv64_32((uint64_t)total_g * 1000000ULL, el_us) : 0u;
    log_str("  BENCH_GLYPHS="); log_u32(total_g); log_str(" GLYPHS_PER_SEC="); log_u32(gps); log_str("\r\n");

    /* 4. Interactive full-screen showcase (skipped with --auto for fast CI) */
    if (!is_auto) {
        void *pDD7 = HX_NULL, *pPrim = HX_NULL;
        if (DirectDrawCreateEx(HX_NULL, &pDD7, &kIID_IDirectDraw7, HX_NULL) == DD_OK && pDD7) {
            uint32_t sw = (req_res == 640u) ? 640u : 800u;
            uint32_t sh = (req_res == 640u) ? 480u : 600u;
            (void)VTBL(pDD7, FT_DD7_VTBL)->SetCooperativeLevel(pDD7, HX_NULL, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE);
            if (VTBL(pDD7, FT_DD7_VTBL)->SetDisplayMode2(pDD7, sw, sh, 16u, 0u, 0u) != DD_OK) {
                sw = 640u; sh = 480u;
                (void)VTBL(pDD7, FT_DD7_VTBL)->SetDisplayMode2(pDD7, sw, sh, 16u, 0u, 0u);
            }
            FT_DDSURFACEDESC ddsd; c_zero(&ddsd, sizeof(ddsd));
            ddsd.dwSize = sizeof(ddsd); ddsd.dwFlags = DDSD_CAPS;
            ddsd.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
            if (VTBL(pDD7, FT_DD7_VTBL)->CreateSurface(pDD7, &ddsd, &pPrim, HX_NULL) == DD_OK && pPrim) {
                c_zero(&ddsd, sizeof(ddsd)); ddsd.dwSize = sizeof(ddsd);
                if (VTBL(pPrim, FT_DDS_VTBL)->Lock(pPrim, HX_NULL, &ddsd, DDLOCK_WAIT, HX_NULL) == DD_OK && ddsd.lpSurface) {
                    uint16_t *fb = (uint16_t *)ddsd.lpSurface;
                    uint32_t pitch = (uint32_t)ddsd.lPitch;
                    /* Gradient background + framed HUD card */
                    for (uint32_t y = 0u; y < sh; y++) {
                        uint16_t *row = (uint16_t *)((uint8_t *)fb + y * pitch);
                        uint16_t b = (uint16_t)(4u + (y * 18u) / sh);
                        uint16_t g = (uint16_t)(4u + (y * 10u) / sh);
                        uint16_t col = (uint16_t)((2u << 11) | (g << 5) | b);
                        for (uint32_t x = 0u; x < sw; x++) row[x] = col;
                    }
                    fill_rect_565(fb, pitch, sw, sh, 20u, 20u, sw - 40u, sh - 40u, 0x10A4u);
                    fill_rect_565(fb, pitch, sw, sh, 20u, 20u, sw - 40u, 2u, 0x67FFu);
                    fill_rect_565(fb, pitch, sw, sh, 20u, sh - 22u, sw - 40u, 2u, 0x67FFu);

                    const int32_t f2_is_larger = (has_f2 && f2.hdr->pixel_height >= f1.hdr->pixel_height) ? 1 : 0;
                    const int32_t f2_is_smaller = (has_f2 && f2.hdr->pixel_height < f1.hdr->pixel_height) ? 1 : 0;
                    const hx_font_t *title = f2_is_larger ? &f2 : &f1;
                    const uint32_t title_lh = hx_font_line_height(title);
                    const uint32_t body_lh = hx_font_line_height(&f1);
                    uint32_t prev_lbl_y, prev_y, prev_sz;

                    if (body_lh <= 20u) {
                        /* Spacious layout tuned for 16px anti-aliased fonts (e.g., IAN16 + IAN24) */
                        hx_font_draw_rgb565(title, fb, pitch, sw, sh, 40, 38,
                            "HX-DOS-X 繁體中文字型管線展示", 0xFFE66Du, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, 86,
                            "Open-Source TrueType -> HXFNT1 Multi-Page Unicode Glyph Atlas", 0x8CE7FFu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, 120,
                            "實機規格：Pentium III 500MHz Katmai (SSE1 Only, 0 SSE2)", 0xFFFFFFu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, 150,
                            "顯示與音效：GeForce2 MX NV11 / Voodoo2 12MB / GUS GF1", 0xFFFFFFu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, 192,
                            "日本語テスト：こんにちは世界！カタカナ・ひらがな表示OK", 0xA8FF9Eu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, 224,
                            "注音符號：ㄅㄆㄇㄈㄉㄊㄋㄌ　全形標點：「中文、英文、數字！」", 0xFFC288u, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, 266,
                            "「歡迎來到 1999 年的 DOS 遊戲開發工具鏈，一切皆在純 DOS 下即時運行！」", 0xFFFFFFu, 0x000000u, 1u);

                        prev_lbl_y = (sh >= 600u) ? 320u : 272u;
                        prev_y = (sh >= 600u) ? 348u : 298u;
                        prev_sz = (sh >= 600u) ? 200u : 112u;
                    } else {
                        /* Compact <= 720px layout tuned for 24px pixel fonts (e.g., CUB24 + CUB12) */
                        int32_t y_cur = 34;
                        hx_font_draw_rgb565(title, fb, pitch, sw, sh, 40, y_cur,
                            "HX-DOS-X 繁體中文字型管線展示", 0xFFE66Du, 0x000000u, 1u);

                        int32_t body_top = y_cur + (int32_t)title_lh + 12;
                        int32_t step = 36;
                        y_cur = body_top;
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, y_cur,
                            "TrueType -> HXFNT1 Multi-Page Unicode Atlas", 0x8CE7FFu, 0x000000u, 1u);
                        y_cur += step;
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, y_cur,
                            "CPU：P3 500MHz Katmai (SSE1 Only, 0 SSE2)", 0xFFFFFFu, 0x000000u, 1u);
                        y_cur += step;
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, y_cur,
                            "HW：GeForce2 MX / Voodoo2 12MB / GUS GF1", 0xFFFFFFu, 0x000000u, 1u);
                        y_cur += step;
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, y_cur,
                            "日本語：こんにちは世界！カタカナOK", 0xA8FF9Eu, 0x000000u, 1u);
                        y_cur += step;
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, y_cur,
                            "注音：ㄅㄆㄇㄈㄉㄊㄋㄌ　「中文、數字！」", 0xFFC288u, 0x000000u, 1u);
                        y_cur += step;
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 40, y_cur,
                            "「純 DOS 下的 1999 遊戲開發字型管線！」", 0xFFFFFFu, 0x000000u, 1u);

                        prev_lbl_y = (sh >= 600u) ? 312u : 272u;
                        prev_y = (sh >= 600u) ? 340u : 298u;
                        prev_sz = (sh >= 600u) ? 200u : 112u;
                    }

                    const hx_font_t *ui_f = f2_is_smaller ? &f2 : &f1;
                    hx_font_draw_rgb565(ui_f, fb, pitch, sw, sh, 40, (int32_t)prev_lbl_y,
                        "Page 0 Atlas Preview (256x256):", 0xC0D8FFu, 0x000000u, 1u);
                    blit_atlas_preview_565(fb, pitch, sw, sh, &f1, 40u, prev_y, prev_sz);

                    if (f2_is_smaller) {
                        int32_t rx = 264;
                        int32_t ry = (int32_t)prev_y;
                        int32_t rstep = (int32_t)hx_font_line_height(&f2) + 8;
                        hx_font_draw_rgb565(&f2, fb, pitch, sw, sh, rx, ry,
                            "1x Native Pixel Font (12px em-grid):", 0x8CE7FFu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f2, fb, pitch, sw, sh, rx, ry + rstep,
                            "實機：P3 500MHz / GeForce2 MX / Voodoo2 12MB", 0xFFFFFFu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f2, fb, pitch, sw, sh, rx, ry + rstep * 2,
                            "繁體中文・日本語・注音ㄅㄆㄇㄈ「點陣清晰！」", 0xA8FF9Eu, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f2, fb, pitch, sw, sh, rx, ry + rstep * 3,
                            "0123456789 ABCDEFG abcdefg !@#$%^&*()", 0xFFC288u, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f2, fb, pitch, sw, sh, rx, (int32_t)(prev_y + prev_sz - 46u),
                            "按任意鍵返回 DOS...", 0xFFE66Du, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f2, fb, pitch, sw, sh, rx, (int32_t)(prev_y + prev_sz - 24u),
                            "Press any key to exit...", 0xAAAAAAu, 0x000000u, 1u);
                    } else {
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 264, 380,
                            "按任意鍵返回 DOS...", 0xFFE66Du, 0x000000u, 1u);
                        hx_font_draw_rgb565(&f1, fb, pitch, sw, sh, 264, 410,
                            "Press any key to exit...", 0xAAAAAAu, 0x000000u, 1u);
                    }

                    (void)VTBL(pPrim, FT_DDS_VTBL)->Unlock(pPrim, HX_NULL);
                }
                wait_any_key();
                VTBL(pPrim, FT_DDS_VTBL)->Release(pPrim);
            }
            VTBL(pDD7, FT_DD7_VTBL)->RestoreDisplayMode(pDD7);
            VTBL(pDD7, FT_DD7_VTBL)->Release(pDD7);
        }
    }

    if (f2_buf) VirtualFree(f2_buf, 0u, HX_MEM_RELEASE);
    VirtualFree(f1_buf, 0u, HX_MEM_RELEASE);

    if (utf8_ok && ren_ok) {
        log_str("FONTTEST_RESULT=PASS\r\n");
        if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
        ExitProcess(0u);
    }
    log_str("FONTTEST_RESULT=FAIL\r\n");
    if (g_hLog != HX_INVALID_HANDLE) CloseHandle(g_hLog);
    ExitProcess(1u);
}
