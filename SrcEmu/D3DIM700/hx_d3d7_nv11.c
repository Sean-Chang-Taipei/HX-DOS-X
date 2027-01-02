/*
 * HX-DOS-X Milestone 4 Phase 4C-1: NVIDIA GeForce2 MX (NV11 Celsius 0x0096) HAL
 *
 * Implements freestanding Direct3D 7 hardware 3D rasterization on NV10/NV11/NV15:
 *   - Reuses DDDRAW.DLL's PFIFO/PRAMIN DMA ring buffer & 64 MB VRAM allocator
 *   - Lazy Celsius Transform Pipe RAM initialization (nvkm_nv10.c verified)
 *   - 16bpp (R5G6B5 + Z16) and 32bpp (X8R8G8B8 + Z24S8) linear render targets
 *   - 640x480, 800x600, and 1024x768 resolutions
 *   - Fast 2D GdiRect solid fills for Color & Z16/Z24S8 Clear()
 *   - Morton-swizzled POW2 texture cache in VRAM (RGB565/1555/4444/8888, up to 2048)
 *   - 2-stage Register Combiners + Final Combiner (D3DTOP + specular + fog)
 *   - Immediate-mode Celsius vertex submission fed by Katmai SSE1 T&L + clipper
 *   - Opt-in HX_NV11_TRACE=1 flushed bring-up trace + PGRAPH trap diagnostics
 *
 * Register offsets and programming sequences verified against MIT-licensed
 * Mesa nouveau_vieux (nv10_3d.xml.h, nv10_context.c, nv10_state_*.c) and
 * Linux nvkm (nvkm_nv10.c, nvkm_nv15.c, nvkm_nv04.c).
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2, zero CRT / libgcc / libm.
 */

#include "hx_d3d7_internal.h"
#include "hxdosx/nv11_2d.h"

/* DKRNL32 file I/O for opt-in flushed bring-up trace (HX_NV11_TRACE=1) */
#define NV11_GENERIC_WRITE   0x40000000u
#define NV11_CREATE_ALWAYS   2u
#define NV11_FILE_ATTR_NORM  0x00000080u
#define NV11_INVALID_HANDLE  ((void *)(intptr_t)-1)

extern void *  HX_STDCALL CreateFileA(const char *p, uint32_t a, uint32_t s, void *sec,
                                      uint32_t d, uint32_t at, void *t);
extern HX_BOOL HX_STDCALL WriteFile(void *h, const void *buf, uint32_t len, uint32_t *w, void *ov);
extern HX_BOOL HX_STDCALL FlushFileBuffers(void *h);
extern HX_BOOL HX_STDCALL CloseHandle(void *h);

/* ============================================================================
 * NV10 / NV11 / NV15 Celsius Method Offsets (nv10_3d.xml.h)
 * ============================================================================ */
#define NV10_3D_NOP                         0x0100u
#define NV11_3D_FLIP_SET_READ               0x0120u
#define NV10_3D_DMA_NOTIFY                  0x0180u
#define NV10_3D_DMA_TEXTURE0                0x0184u
#define NV10_3D_DMA_TEXTURE1                0x0188u
#define NV10_3D_DMA_VTXBUF                  0x018Cu
#define NV10_3D_DMA_STATE                   0x0190u
#define NV10_3D_DMA_COLOR                   0x0194u
#define NV10_3D_DMA_ZETA                    0x0198u

#define NV10_3D_RT_HORIZ                    0x0200u
#define NV10_3D_RT_VERT                     0x0204u
#define NV10_3D_RT_FORMAT                   0x0208u
#define NV10_3D_RT_FORMAT_TYPE_LINEAR       0x0100u
#define NV10_3D_RT_FORMAT_DEPTH_Z24S8       0x0000u
#define NV10_3D_RT_FORMAT_DEPTH_Z16         0x0010u
#define NV10_3D_RT_FORMAT_COLOR_R5G6B5      0x0003u
#define NV10_3D_RT_FORMAT_COLOR_X8R8G8B8    0x0005u
#define NV10_3D_RT_FORMAT_COLOR_A8R8G8B8    0x0008u
#define NV10_3D_RT_PITCH                    0x020Cu
#define NV10_3D_COLOR_OFFSET                0x0210u
#define NV10_3D_ZETA_OFFSET                 0x0214u

#define NV10_3D_TEX_OFFSET(i)               (0x0218u + 4u * (i))
#define NV10_3D_TEX_FORMAT(i)               (0x0220u + 4u * (i))
#define NV10_3D_TEX_ENABLE(i)               (0x0228u + 4u * (i))
#define NV10_3D_TEX_FILTER(i)               (0x0248u + 4u * (i))

#define NV10_3D_TEX_FMT_DMA0                0x00000001u
#define NV10_3D_TEX_FMT_A1R5G5B5            0x00000100u
#define NV10_3D_TEX_FMT_A4R4G4B4            0x00000200u
#define NV10_3D_TEX_FMT_R5G6B5              0x00000280u
#define NV10_3D_TEX_FMT_A8R8G8B8            0x00000300u
#define NV10_3D_TEX_FMT_X8R8G8B8            0x00000380u
#define NV10_3D_TEX_FMT_DXT1                0x00000600u
#define NV10_3D_TEX_FMT_DXT3                0x00000700u
#define NV10_3D_TEX_FMT_DXT5                0x00000780u
#define NV10_3D_TEX_FMT_MIPMAP              0x00008000u
#define NV10_3D_TEX_ENABLE_ENABLE           0x40000000u

#define NV10_3D_TEX_MIN_NEAREST                 1u
#define NV10_3D_TEX_MIN_LINEAR                  2u
#define NV10_3D_TEX_MIN_NEAREST_MIPMAP_NEAREST  3u
#define NV10_3D_TEX_MIN_LINEAR_MIPMAP_NEAREST   4u
#define NV10_3D_TEX_MIN_NEAREST_MIPMAP_LINEAR   5u
#define NV10_3D_TEX_MIN_LINEAR_MIPMAP_LINEAR    6u

#define NV10_3D_RC_IN_ALPHA(i)              (0x0260u + 4u * (i))
#define NV10_3D_RC_IN_RGB(i)                (0x0268u + 4u * (i))
#define NV10_3D_RC_COLOR(i)                 (0x0270u + 4u * (i))
#define NV10_3D_RC_OUT_ALPHA(i)             (0x0278u + 4u * (i))
#define NV10_3D_RC_OUT_RGB(i)               (0x0280u + 4u * (i))
#define NV10_3D_RC_FINAL0                   0x0288u
#define NV10_3D_RC_FINAL1                   0x028Cu
#define NV10_3D_RC_FINAL1_COLOR_SUM_CLAMP   0x00000080u

#define NV10_3D_UNK0290                     0x0290u
#define NV10_3D_LIGHT_MODEL                 0x0294u
#define NV10_3D_FOG_MODE                    0x029Cu
#define NV10_3D_FOG_COORD                   0x02A0u
#define NV10_3D_FOG_ENABLE                  0x02A4u
#define NV10_3D_FOG_COLOR                   0x02A8u
#define NV10_3D_VIEWPORT_CLIP_MODE          0x02B4u
#define NV10_3D_VIEWPORT_CLIP_HORIZ(i)      (0x02C0u + 4u * (i))
#define NV10_3D_VIEWPORT_CLIP_VERT(i)       (0x02E0u + 4u * (i))

#define NV10_3D_ALPHA_FUNC_ENABLE           0x0300u
#define NV10_3D_BLEND_FUNC_ENABLE           0x0304u
#define NV10_3D_CULL_FACE_ENABLE            0x0308u
#define NV10_3D_DEPTH_TEST_ENABLE           0x030Cu
#define NV10_3D_DITHER_ENABLE               0x0310u
#define NV10_3D_LINE_SMOOTH_ENABLE          0x0320u
#define NV10_3D_POLYGON_SMOOTH_ENABLE       0x0324u
#define NV10_3D_VERTEX_WEIGHT_ENABLE        0x0328u
#define NV10_3D_STENCIL_ENABLE              0x032Cu
#define NV10_3D_POLYGON_OFFSET_POINT_EN     0x0330u

#define NV10_3D_ALPHA_FUNC_FUNC             0x033Cu
#define NV10_3D_ALPHA_FUNC_REF              0x0340u
#define NV10_3D_BLEND_FUNC_SRC              0x0344u
#define NV10_3D_BLEND_FUNC_DST              0x0348u
#define NV10_3D_BLEND_COLOR                 0x034Cu
#define NV10_3D_BLEND_EQUATION              0x0350u
#define NV10_3D_DEPTH_FUNC                  0x0354u
#define NV10_3D_COLOR_MASK                  0x0358u
#define NV10_3D_DEPTH_WRITE_ENABLE          0x035Cu
#define NV10_3D_STENCIL_MASK                0x0360u
#define NV10_3D_STENCIL_FUNC_FUNC           0x0364u
#define NV10_3D_STENCIL_FUNC_REF            0x0368u
#define NV10_3D_STENCIL_FUNC_MASK           0x036Cu
#define NV10_3D_STENCIL_OP_FAIL             0x0370u
#define NV10_3D_STENCIL_OP_ZFAIL            0x0374u
#define NV10_3D_STENCIL_OP_ZPASS            0x0378u
#define NV10_3D_SHADE_MODEL                 0x037Cu
#define NV10_3D_LINE_WIDTH                  0x0380u
#define NV10_3D_POLYGON_OFFSET_FACTOR       0x0384u
#define NV10_3D_POLYGON_MODE_FRONT          0x038Cu
#define NV10_3D_POLYGON_MODE_BACK           0x0390u
#define NV10_3D_DEPTH_RANGE_NEAR            0x0394u
#define NV10_3D_DEPTH_RANGE_FAR             0x0398u
#define NV10_3D_CULL_FACE                   0x039Cu
#define NV10_3D_FRONT_FACE                  0x03A0u
#define NV10_3D_NORMALIZE_ENABLE            0x03A4u
#define NV10_3D_SEPARATE_SPECULAR_ENABLE    0x03B8u
#define NV10_3D_ENABLED_LIGHTS              0x03BCu
#define NV10_3D_TEX_GEN_MODE(i, j)          (0x03C0u + 0x10u * (i) + 4u * (j))
#define NV10_3D_TEX_MATRIX_ENABLE(i)        (0x03E0u + 4u * (i))
#define NV10_3D_VIEW_MATRIX_ENABLE          0x03E8u
#define NV10_3D_POINT_SIZE                  0x03ECu
#define NV10_3D_POINT_PARAMETERS_ENABLE     0x0318u
#define NV10_3D_UNK03F4                     0x03F4u

#define NV10_3D_MODELVIEW_MATRIX(i, j)      (0x0400u + 0x40u * (i) + 4u * (j))
#define NV10_3D_PROJECTION_MATRIX(i)        (0x0500u + 4u * (i))
#define NV10_3D_FOG_COEFF(i)                (0x0680u + 4u * (i))
#define NV10_3D_VIEWPORT_TRANSLATE_X        0x06E8u
#define NV10_3D_EYE_DIRECTION_X             0x072Cu

#define NV10_3D_VERTEX_POS_4F_X             0x0C18u
#define NV10_3D_VERTEX_NOR_3F_X             0x0C30u
#define NV10_3D_VERTEX_COL_4F_R             0x0C50u
#define NV10_3D_VERTEX_COL_4I               0x0C6Cu
#define NV10_3D_VERTEX_COL2_3F_R            0x0C80u
#define NV10_3D_VERTEX_COL2_3I              0x0C8Cu
#define NV10_3D_VERTEX_TX0_2F_S             0x0C90u
#define NV10_3D_VERTEX_TX0_4F_S             0x0CA0u
#define NV10_3D_VERTEX_TX1_2F_S             0x0CB8u
#define NV10_3D_VERTEX_TX1_4F_S             0x0CC8u
#define NV10_3D_VERTEX_FOG_1F               0x0CE0u
#define NV10_3D_EDGEFLAG_ENABLE             0x0CECu

#define NV10_3D_VERTEX_BEGIN_END            0x0DFCu
#define NV10_3D_VTXBUF_BEGIN_END            0x13FCu
#define NV10_3D_BEGIN_STOP                  0u
#define NV10_3D_BEGIN_POINTS                1u
#define NV10_3D_BEGIN_LINES                 2u
#define NV10_3D_BEGIN_TRIANGLES             5u

/* Register combiner field encodings */
#define RC_SRC_ZERO                         0x0u
#define RC_SRC_CONSTANT0                    0x1u
#define RC_SRC_FOG                          0x3u
#define RC_SRC_PRIMARY                      0x4u
#define RC_SRC_SECONDARY                    0x5u
#define RC_SRC_TEX0                         0x8u
#define RC_SRC_TEX1                         0x9u
#define RC_SRC_SPARE0                       0xCu
#define RC_SRC_E_TIMES_F                    0xFu

#define RC_USE_RGB                          0x00u
#define RC_USE_ALPHA                        0x10u

#define RC_MAP_IDENTITY                     0x00u
#define RC_MAP_INVERT                       0x20u

#define RC_OUT_AB_SPARE0                    0x000000C0u
#define RC_OUT_SUM_SPARE0                   0x00000C00u
#define RC_OUT_BIAS_NEG_HALF                0x00008000u
#define RC_OUT_SCALE_1X                     0x00000000u
#define RC_OUT_SCALE_2X                     0x00010000u
#define RC_OUT_SCALE_4X                     0x00020000u

/* ============================================================================
 * Texture Cache & Private Backend State
 * ============================================================================ */
#define NV11_TEX_CACHE_SLOTS 16u

typedef struct nv11_tex_entry {
    HX_DDS7  *surf;
    uint8_t  *src_bits;
    uint32_t  width;
    uint32_t  height;
    uint32_t  w_log2;
    uint32_t  h_log2;
    uint32_t  bpp;
    uint32_t  fourcc;
    uint32_t  mip_count;
    uint32_t  is_dxt;
    uint32_t  ck_enable;
    uint32_t  ck_low;
    uint32_t  hw_fmt;
    uint32_t  vram_off;
    void     *vram_ptr;
    uint32_t  last_used;
    uint32_t  valid;
} NV11_TEX_ENTRY;

typedef struct nv11_priv {
    uint32_t       vendor_id;
    uint32_t       device_id;
    uint32_t       revision;
    uint32_t       vram_bytes;
    uint32_t       is_nv10;

    uint32_t       rt_width;
    uint32_t       rt_height;
    uint32_t       rt_bpp;
    uint32_t       rt_pitch;
    uint32_t       rt_off;

    uint32_t       z_bpp;
    uint32_t       z_pitch;
    uint32_t       z_off;
    void          *z_ptr;
    uint32_t       z_alloc_bytes;

    uint32_t       vp_x, vp_y, vp_w, vp_h;
    uint32_t       rt_dirty;
    uint32_t       state_dirty;
    uint32_t       pipe_inited;

    uint32_t       in_prim_mode;
    uint32_t       batch_tris;
    uint32_t       tex0_active;
    uint32_t       tex1_active;
    uint32_t       spec_active;
    uint32_t       fog_active;

    uint32_t       tris_out;
    uint32_t       tex_uploads;
    uint32_t       tick;
    uint32_t       faulted;
    uint32_t       traced_first_clear;
    uint32_t       traced_first_draw;
    uint32_t       force_sw_dxt;

    HX_NV11_PGRAPH_DEBUG last_dbg;

    NV11_TEX_ENTRY tex_cache[NV11_TEX_CACHE_SLOTS];
    uint32_t       bound_tex[HX_D3D7_MAX_STAGES]; /* cache idx or 0xFFFFFFFF */

    void          *trace_h;
} NV11_PRIV;

/* ============================================================================
 * Small Freestanding Helpers
 * ============================================================================ */
static inline uint32_t nv11_f32_bits(float f) {
    union { float fv; uint32_t u; } v;
    v.fv = f;
    return v.u;
}

static inline uint32_t nv11_bridge_ok(void) {
    return (g_hx_d3d7_bridge.size >= sizeof(HX_DD7_D3D_BRIDGE) &&
            g_hx_d3d7_bridge.nv11_is_active != HX_NULL &&
            g_hx_d3d7_bridge.nv11_get_stats != HX_NULL &&
            g_hx_d3d7_bridge.nv11_vram_alloc != HX_NULL &&
            g_hx_d3d7_bridge.nv11_vram_free != HX_NULL &&
            g_hx_d3d7_bridge.nv11_ptr_to_offset != HX_NULL &&
            g_hx_d3d7_bridge.nv11_3d_init_pipe != HX_NULL &&
            g_hx_d3d7_bridge.nv11_3d_bind != HX_NULL &&
            g_hx_d3d7_bridge.nv11_dma_start != HX_NULL &&
            g_hx_d3d7_bridge.nv11_dma_next != HX_NULL &&
            g_hx_d3d7_bridge.nv11_kickoff != HX_NULL &&
            g_hx_d3d7_bridge.nv11_sync != HX_NULL &&
            g_hx_d3d7_bridge.nv11_2d_fill_rect != HX_NULL &&
            g_hx_d3d7_bridge.nv11_get_pgraph_debug != HX_NULL) ? 1u : 0u;
}

static inline uint32_t nv11_is_pow2(uint32_t v) {
    return (v != 0u && (v & (v - 1u)) == 0u) ? 1u : 0u;
}

static inline uint32_t nv11_log2(uint32_t v) {
    uint32_t r = 0u;
    while (v > 1u) { v >>= 1; r++; }
    return r;
}

/* ============================================================================
 * Opt-in Flushed Bring-Up Trace (HX_NV11_TRACE=1 -> NV11TRC.TXT, DOS 8.3)
 * ============================================================================ */
static HX_NO_SSE uint32_t nv11_trace_enabled(void) {
    char buf[16];
    uint32_t n = GetEnvironmentVariableA("HX_NV11_TRACE", buf, (uint32_t)sizeof(buf));
    return (n >= 1u && buf[0] == '1' && buf[1] == '\0') ? 1u : 0u;
}

static HX_NO_SSE uint32_t nv11_strlen(const char *s) {
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

static HX_NO_SSE void nv11_trace_raw(NV11_PRIV *priv, const char *s) {
    if (!priv || !priv->trace_h || priv->trace_h == NV11_INVALID_HANDLE) return;
    uint32_t w = 0u;
    WriteFile(priv->trace_h, s, nv11_strlen(s), &w, HX_NULL);
    FlushFileBuffers(priv->trace_h);
}

static HX_NO_SSE void nv11_trace_hex(NV11_PRIV *priv, const char *tag, uint32_t val) {
    static const char hx[] = "0123456789ABCDEF";
    char buf[64];
    uint32_t i = 0u;
    if (!priv || !priv->trace_h || priv->trace_h == NV11_INVALID_HANDLE) return;
    while (tag[i] != '\0' && i < 40u) { buf[i] = tag[i]; i++; }
    buf[i++] = '='; buf[i++] = '0'; buf[i++] = 'x';
    for (int32_t s = 28; s >= 0; s -= 4) buf[i++] = hx[(val >> s) & 0xFu];
    buf[i++] = '\r'; buf[i++] = '\n'; buf[i] = '\0';
    nv11_trace_raw(priv, buf);
}

/* ============================================================================
 * Public Detection & Caps Helpers
 * ============================================================================ */
uint32_t hx_d3d7_nv11_is_present(void) {
    if (!nv11_bridge_ok()) return 0u;
    uint32_t st[16];
    hx_d3d_memset(st, 0u, sizeof(st));
    g_hx_d3d7_bridge.nv11_get_stats(st);
    /* st[1] = hw_present, st[14] = faulted */
    return (st[1] != 0u && st[14] == 0u) ? 1u : 0u;
}

uint32_t hx_d3d7_nv11_is_active(void) {
    if (!nv11_bridge_ok()) return 0u;
    return g_hx_d3d7_bridge.nv11_is_active();
}

void hx_d3d7_nv11_fill_devdesc7(HX_D3DDEVICEDESC7 *d, uint32_t as_tnl) {
    hx_d3d_memset(d, 0u, sizeof(*d));
    d->dwDevCaps = HX_D3DDEVCAPS_FLOATTLVERTEX |
                   HX_D3DDEVCAPS_EXECUTESYSTEMMEMORY |
                   HX_D3DDEVCAPS_EXECUTEVIDEOMEMORY |
                   HX_D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                   HX_D3DDEVCAPS_TLVERTEXVIDEOMEMORY |
                   HX_D3DDEVCAPS_TEXTURESYSTEMMEMORY |
                   HX_D3DDEVCAPS_TEXTUREVIDEOMEMORY |
                   HX_D3DDEVCAPS_DRAWPRIMTLVERTEX |
                   HX_D3DDEVCAPS_CANRENDERAFTERFLIP |
                   HX_D3DDEVCAPS_DRAWPRIMITIVES2 |
                   HX_D3DDEVCAPS_DRAWPRIMITIVES2EX |
                   0x00080000u; /* D3DDEVCAPS_HWRASTERIZATION */
    if (as_tnl) {
        d->dwDevCaps |= 0x00010000u; /* D3DDEVCAPS_HWTRANSFORMANDLIGHT */
    }

    HX_D3DPRIMCAPS pc;
    hx_d3d_memset(&pc, 0u, sizeof(pc));
    pc.dwSize               = sizeof(pc);
    pc.dwMiscCaps           = HX_D3DPMISCCAPS_MASKZ | HX_D3DPMISCCAPS_CULLNONE |
                              HX_D3DPMISCCAPS_CULLCW | HX_D3DPMISCCAPS_CULLCCW;
    pc.dwRasterCaps         = HX_D3DPRASTERCAPS_ZTEST | HX_D3DPRASTERCAPS_SUBPIXEL |
                              HX_D3DPRASTERCAPS_FOGVERTEX | HX_D3DPRASTERCAPS_MIPMAPLODBIAS;
    pc.dwZCmpCaps           = HX_D3DPCMPCAPS_ALL;
    pc.dwSrcBlendCaps       = HX_D3DPBLENDCAPS_ALL;
    pc.dwDestBlendCaps      = HX_D3DPBLENDCAPS_ALL;
    pc.dwAlphaCmpCaps       = HX_D3DPCMPCAPS_ALL;
    pc.dwShadeCaps          = HX_D3DPSHADECAPS_COLORGOURAUDRGB |
                              HX_D3DPSHADECAPS_ALPHAFLATBLEND |
                              HX_D3DPSHADECAPS_ALPHAGOURAUDBLEND |
                              HX_D3DPSHADECAPS_FOGGOURAUD;
    pc.dwTextureCaps        = HX_D3DPTEXTURECAPS_PERSPECTIVE |
                              HX_D3DPTEXTURECAPS_POW2 |
                              HX_D3DPTEXTURECAPS_ALPHA |
                              HX_D3DPTEXTURECAPS_TRANSPARENCY |
                              HX_D3DPTEXTURECAPS_MIPMAP;
    pc.dwTextureFilterCaps  = HX_D3DPTFILTERCAPS_NEAREST | HX_D3DPTFILTERCAPS_LINEAR |
                              HX_D3DPTFILTERCAPS_MINFPOINT | HX_D3DPTFILTERCAPS_MINFLINEAR |
                              HX_D3DPTFILTERCAPS_MAGFPOINT | HX_D3DPTFILTERCAPS_MAGFLINEAR |
                              HX_D3DPTFILTERCAPS_MIPFPOINT | HX_D3DPTFILTERCAPS_MIPFLINEAR;
    pc.dwTextureBlendCaps   = HX_D3DPTBLENDCAPS_DECAL | HX_D3DPTBLENDCAPS_MODULATE |
                              HX_D3DPTBLENDCAPS_MODULATEALPHA | HX_D3DPTBLENDCAPS_COPY |
                              HX_D3DPTBLENDCAPS_ADD;
    pc.dwTextureAddressCaps = HX_D3DPTADDRESSCAPS_WRAP | HX_D3DPTADDRESSCAPS_MIRROR |
                              HX_D3DPTADDRESSCAPS_CLAMP | HX_D3DPTADDRESSCAPS_INDEPENDENTUV;
    d->dpcLineCaps = pc;
    d->dpcTriCaps  = pc;

    d->dwDeviceRenderBitDepth   = HX_DDBD_16 | HX_DDBD_32;
    d->dwDeviceZBufferBitDepth  = HX_DDBD_16 | HX_DDBD_24 | HX_DDBD_32;
    d->dwMinTextureWidth        = 1u;
    d->dwMinTextureHeight       = 1u;
    d->dwMaxTextureWidth        = 2048u;
    d->dwMaxTextureHeight       = 2048u;
    d->dwMaxTextureRepeat       = 2048u;
    d->dwMaxTextureAspectRatio  = 2048u;
    d->dwMaxAnisotropy          = 1u;
    d->dwStencilCaps            = HX_D3DSTENCILCAPS_ALL;
    d->dwFVFCaps                = 2u;
    d->dwTextureOpCaps          = HX_D3DTEXOPCAPS_SELECTARG1 | HX_D3DTEXOPCAPS_SELECTARG2 |
                                  HX_D3DTEXOPCAPS_MODULATE | HX_D3DTEXOPCAPS_MODULATE2X |
                                  HX_D3DTEXOPCAPS_ADD | HX_D3DTEXOPCAPS_ADDSIGNED |
                                  HX_D3DTEXOPCAPS_BLENDDIFFUSEALPHA |
                                  HX_D3DTEXOPCAPS_BLENDTEXTUREALPHA |
                                  HX_D3DTEXOPCAPS_BLENDFACTORALPHA |
                                  HX_D3DTEXOPCAPS_BLENDCURRENTALPHA;
    d->wMaxTextureBlendStages   = 2u;
    d->wMaxSimultaneousTextures = 2u;
    d->dwMaxActiveLights        = HX_D3D7_MAX_LIGHTS;
    d->dvMaxVertexW             = 10000.0f;
    d->deviceGUID               = as_tnl ? HX_IID_IDirect3DTnLHalDevice : HX_IID_IDirect3DHALDevice;
    d->dwVertexProcessingCaps   = HX_D3DVTXPCAPS_MATERIALSOURCE7 |
                                  HX_D3DVTXPCAPS_DIRECTIONALLIGHTS |
                                  HX_D3DVTXPCAPS_POSITIONALLIGHTS |
                                  HX_D3DVTXPCAPS_LOCALVIEWER;
}

/* ============================================================================
 * Subchannel 7 Pushbuffer Helpers (Celsius 3D)
 * ============================================================================ */
static HX_NO_SSE uint32_t nv11_emit1(uint32_t mthd, uint32_t v0) {
    if (!g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(mthd), 1u)) return 0u;
    g_hx_d3d7_bridge.nv11_dma_next(v0);
    return 1u;
}

static HX_NO_SSE uint32_t nv11_emit2(uint32_t mthd, uint32_t v0, uint32_t v1) {
    if (!g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(mthd), 2u)) return 0u;
    g_hx_d3d7_bridge.nv11_dma_next(v0);
    g_hx_d3d7_bridge.nv11_dma_next(v1);
    return 1u;
}

static HX_NO_SSE uint32_t nv11_emit3(uint32_t mthd, uint32_t v0, uint32_t v1, uint32_t v2) {
    if (!g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(mthd), 3u)) return 0u;
    g_hx_d3d7_bridge.nv11_dma_next(v0);
    g_hx_d3d7_bridge.nv11_dma_next(v1);
    g_hx_d3d7_bridge.nv11_dma_next(v2);
    return 1u;
}

static HX_NO_SSE uint32_t nv11_emit4(uint32_t mthd, uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3) {
    if (!g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(mthd), 4u)) return 0u;
    g_hx_d3d7_bridge.nv11_dma_next(v0);
    g_hx_d3d7_bridge.nv11_dma_next(v1);
    g_hx_d3d7_bridge.nv11_dma_next(v2);
    g_hx_d3d7_bridge.nv11_dma_next(v3);
    return 1u;
}

static HX_NO_SSE uint32_t nv11_emit_identity(uint32_t mthd) {
    if (!g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(mthd), 16u)) return 0u;
    for (uint32_t r = 0u; r < 4u; r++) {
        for (uint32_t c = 0u; c < 4u; c++) {
            g_hx_d3d7_bridge.nv11_dma_next((r == c) ? 0x3F800000u : 0x00000000u);
        }
    }
    return 1u;
}

static HX_NO_SSE void nv11_close_batch(NV11_PRIV *priv) {
    if (priv->in_prim_mode != NV10_3D_BEGIN_STOP) {
        (void)nv11_emit1(NV10_3D_VERTEX_BEGIN_END, NV10_3D_BEGIN_STOP);
        priv->in_prim_mode = NV10_3D_BEGIN_STOP;
        priv->batch_tris = 0u;
    }
}

static HX_NO_SSE void nv11_capture_pgraph_dbg(NV11_PRIV *priv, const char *label) {
    g_hx_d3d7_bridge.nv11_get_pgraph_debug(&priv->last_dbg);
    if (priv->trace_h && priv->trace_h != NV11_INVALID_HANDLE) {
        nv11_trace_raw(priv, label);
        nv11_trace_raw(priv, "\r\n");
        nv11_trace_hex(priv, "  INTR", priv->last_dbg.intr);
        nv11_trace_hex(priv, "  NSTATUS", priv->last_dbg.nstatus);
        nv11_trace_hex(priv, "  NSOURCE", priv->last_dbg.nsource);
        nv11_trace_hex(priv, "  STATUS", priv->last_dbg.status);
        nv11_trace_hex(priv, "  TADDR", priv->last_dbg.trapped_addr);
        nv11_trace_hex(priv, "  TDATA", priv->last_dbg.trapped_data);
        nv11_trace_hex(priv, "  GET", priv->last_dbg.read_get);
        nv11_trace_hex(priv, "  PUT", priv->last_dbg.dma_put);
        nv11_trace_hex(priv, "  SURF", priv->last_dbg.surface);
        nv11_trace_hex(priv, "  STATE", priv->last_dbg.state);
        nv11_trace_hex(priv, "  BPIX", priv->last_dbg.bpixel);
        nv11_trace_hex(priv, "  BOFF2", priv->last_dbg.boffset2);
        nv11_trace_hex(priv, "  BLIM2", priv->last_dbg.blimit2);
        nv11_trace_hex(priv, "  CTXU", priv->last_dbg.ctx_user);
        nv11_trace_hex(priv, "  CTXS1", priv->last_dbg.ctx_switch1);
        nv11_trace_hex(priv, "  WCH0", priv->last_dbg.winclip_h0);
    }
}

/* ============================================================================
 * D3D -> NV10 Enum Mappers
 * ============================================================================ */
static uint32_t nv11_map_cmp(uint32_t cmp) {
    switch (cmp) {
        case HX_D3DCMP_NEVER:        return 0x200u;
        case HX_D3DCMP_LESS:         return 0x201u;
        case HX_D3DCMP_EQUAL:        return 0x202u;
        case HX_D3DCMP_LESSEQUAL:    return 0x203u;
        case HX_D3DCMP_GREATER:      return 0x204u;
        case HX_D3DCMP_NOTEQUAL:     return 0x205u;
        case HX_D3DCMP_GREATEREQUAL: return 0x206u;
        default:                     return 0x207u; /* ALWAYS */
    }
}

static uint32_t nv11_map_blend(uint32_t b) {
    switch (b) {
        case HX_D3DBLEND_ZERO:         return 0x0000u;
        case HX_D3DBLEND_ONE:          return 0x0001u;
        case HX_D3DBLEND_SRCCOLOR:     return 0x0300u;
        case HX_D3DBLEND_INVSRCCOLOR:  return 0x0301u;
        case HX_D3DBLEND_SRCALPHA:     return 0x0302u;
        case HX_D3DBLEND_INVSRCALPHA:  return 0x0303u;
        case HX_D3DBLEND_DESTALPHA:    return 0x0304u;
        case HX_D3DBLEND_INVDESTALPHA: return 0x0305u;
        case HX_D3DBLEND_DESTCOLOR:    return 0x0306u;
        case HX_D3DBLEND_INVDESTCOLOR: return 0x0307u;
        case HX_D3DBLEND_SRCALPHASAT:  return 0x0308u;
        default:                       return 0x0001u;
    }
}

static uint32_t nv11_map_wrap(uint32_t addr) {
    switch (addr) {
        case HX_D3DTADDRESS_MIRROR: return 2u;
        case HX_D3DTADDRESS_CLAMP:  return 3u; /* CLAMP_TO_EDGE */
        case HX_D3DTADDRESS_BORDER: return 4u; /* CLAMP_TO_BORDER */
        default:                    return 1u; /* REPEAT */
    }
}

static uint32_t nv11_map_stencil_op(uint32_t op) {
    switch (op) {
        case HX_D3DSTENCILOP_ZERO:    return 0x0000u; /* GL_ZERO */
        case HX_D3DSTENCILOP_REPLACE: return 0x1E01u; /* GL_REPLACE */
        case HX_D3DSTENCILOP_INCRSAT: return 0x1E02u; /* GL_INCR */
        case HX_D3DSTENCILOP_DECRSAT: return 0x1E03u; /* GL_DECR */
        case HX_D3DSTENCILOP_INVERT:  return 0x150Au; /* GL_INVERT */
        case HX_D3DSTENCILOP_INCR:    return 0x8507u; /* GL_INCR_WRAP_EXT */
        case HX_D3DSTENCILOP_DECR:    return 0x8508u; /* GL_DECR_WRAP_EXT */
        case HX_D3DSTENCILOP_KEEP:
        default:                      return 0x1E00u; /* GL_KEEP */
    }
}

/* ============================================================================
 * Celsius Hardware Context Init (verified against nv10_context.c:205-398)
 * ============================================================================ */
static HX_NO_SSE uint32_t nv11_3d_init_hwctx(NV11_PRIV *priv) {
    if (!g_hx_d3d7_bridge.nv11_3d_init_pipe()) {
        nv11_trace_raw(priv, "N01_PIPE_FAIL\r\n");
        priv->faulted = 1u;
        return 0u;
    }
    priv->pipe_inited = 1u;
    nv11_trace_raw(priv, "N01_PIPE_OK\r\n");

    if (!g_hx_d3d7_bridge.nv11_3d_bind()) {
        nv11_trace_raw(priv, "N02_BIND_FAIL\r\n");
        priv->faulted = 1u;
        return 0u;
    }

    (void)nv11_emit1(NV10_3D_DMA_NOTIFY, NV_OBJ_HANDLE_DMA_VRAM);
    (void)nv11_emit4(NV10_3D_DMA_TEXTURE0,
                     NV_OBJ_HANDLE_DMA_VRAM,
                     NV_OBJ_HANDLE_DMA_VRAM,
                     NV_OBJ_HANDLE_DMA_VRAM,
                     NV_OBJ_HANDLE_DMA_VRAM); /* TEXTURE0, TEXTURE1, VTXBUF, STATE */
    (void)nv11_emit2(NV10_3D_DMA_COLOR,
                     NV_OBJ_HANDLE_DMA_VRAM,
                     NV_OBJ_HANDLE_DMA_VRAM);
    (void)nv11_emit1(NV10_3D_NOP, 0u);

    (void)nv11_emit2(NV10_3D_RT_HORIZ, 0u, 0u);
    /* Do NOT emit NV10_3D_EYE_DIRECTION_X (0x072C): SW-trapped in NV11 silicon;
     * Pipe RAM 0x6A80..0x6A88 is already initialized by hx_nv11_3d_init_pipe(). */
    (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_MODE, 0u);
    (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_HORIZ(0), (0x7FFu << 16) | 0x0800u);
    (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_VERT(0),  (0x7FFu << 16) | 0x0800u);
    for (uint32_t i = 1u; i < 8u; i++) {
        (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_HORIZ(i), 0u);
        (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_VERT(i),  0u);
    }

    (void)nv11_emit1(NV10_3D_UNK0290, (0x10u << 16) | 1u);
    (void)nv11_emit1(NV10_3D_UNK03F4, 0u);
    (void)nv11_emit1(NV10_3D_NOP, 0u);

    if (!priv->is_nv10) {
        (void)nv11_emit3(NV11_3D_FLIP_SET_READ, 0u, 1u, 2u);
        (void)nv11_emit1(NV10_3D_NOP, 0u);
    }
    (void)nv11_emit1(NV10_3D_NOP, 0u);

    /* Default rasterizer state */
    (void)nv11_emit1(NV10_3D_FOG_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_ALPHA_FUNC_ENABLE, 0u);
    (void)nv11_emit2(NV10_3D_ALPHA_FUNC_FUNC, 0x207u, 0u);
    (void)nv11_emit2(NV10_3D_TEX_ENABLE(0), 0u, 0u);
    (void)nv11_emit1(NV10_3D_BLEND_FUNC_ENABLE, 0u);
    (void)nv11_emit2(NV10_3D_DITHER_ENABLE, 1u, 0u); /* dither=1, lighting=0 */
    (void)nv11_emit1(NV10_3D_LINE_SMOOTH_ENABLE, 0u);
    (void)nv11_emit2(NV10_3D_VERTEX_WEIGHT_ENABLE, 0u, 0u); /* weight=0, stencil=0 */
    (void)nv11_emit4(NV10_3D_BLEND_FUNC_SRC, 1u, 0u, 0u, 0x8006u);

    if (g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(NV10_3D_STENCIL_MASK), 8u)) {
        g_hx_d3d7_bridge.nv11_dma_next(0xFFu);
        g_hx_d3d7_bridge.nv11_dma_next(0x207u);
        g_hx_d3d7_bridge.nv11_dma_next(0u);
        g_hx_d3d7_bridge.nv11_dma_next(0xFFu);
        g_hx_d3d7_bridge.nv11_dma_next(0x1E00u);
        g_hx_d3d7_bridge.nv11_dma_next(0x1E00u);
        g_hx_d3d7_bridge.nv11_dma_next(0x1E00u);
        g_hx_d3d7_bridge.nv11_dma_next(0x1D01u); /* SHADE_MODEL = SMOOTH */
    }

    (void)nv11_emit1(NV10_3D_NORMALIZE_ENABLE, 0u);
    (void)nv11_emit2(NV10_3D_FOG_ENABLE, 0u, 0u);
    (void)nv11_emit1(NV10_3D_LIGHT_MODEL, 0u);
    (void)nv11_emit1(NV10_3D_SEPARATE_SPECULAR_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_ENABLED_LIGHTS, 0u);
    (void)nv11_emit3(NV10_3D_POLYGON_OFFSET_POINT_EN, 0u, 0u, 0u);
    (void)nv11_emit1(NV10_3D_DEPTH_FUNC, 0x203u); /* LEQUAL */
    (void)nv11_emit1(NV10_3D_DEPTH_WRITE_ENABLE, 1u);
    (void)nv11_emit1(NV10_3D_DEPTH_TEST_ENABLE, 0u);
    (void)nv11_emit2(NV10_3D_POLYGON_OFFSET_FACTOR, 0u, 0u);
    (void)nv11_emit1(NV10_3D_POINT_SIZE, 8u);
    (void)nv11_emit2(NV10_3D_POINT_PARAMETERS_ENABLE, 0u, 0u);
    (void)nv11_emit1(NV10_3D_LINE_WIDTH, 8u);
    (void)nv11_emit1(NV10_3D_POLYGON_MODE_FRONT, 0x1B02u);
    (void)nv11_emit1(NV10_3D_POLYGON_MODE_BACK,  0x1B02u);
    (void)nv11_emit2(NV10_3D_CULL_FACE, 0x405u, 0x901u);
    (void)nv11_emit1(NV10_3D_POLYGON_SMOOTH_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_CULL_FACE_ENABLE, 0u);

    if (g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(NV10_3D_TEX_GEN_MODE(0, 0)), 8u)) {
        for (uint32_t i = 0u; i < 8u; i++) g_hx_d3d7_bridge.nv11_dma_next(0u);
    }
    (void)nv11_emit2(NV10_3D_TEX_MATRIX_ENABLE(0), 0u, 0u);
    (void)nv11_emit3(NV10_3D_FOG_COEFF(0), nv11_f32_bits(2.0f), nv11_f32_bits(-1.0f), 0u);
    (void)nv11_emit1(NV10_3D_NOP, 0u);
    (void)nv11_emit2(NV10_3D_FOG_MODE, 0x2601u, 0u); /* LINEAR, FOG_COORD */
    /* VIEW_MATRIX_ENABLE must be 6 (MODELVIEW0 | PROJECTION) for texturing */
    (void)nv11_emit1(NV10_3D_VIEW_MATRIX_ENABLE, 6u);
    (void)nv11_emit1(NV10_3D_COLOR_MASK, 0x01010101u);

    /* Identity Modelview & Projection; pre-transformed screen coords + -2048 guard-band */
    (void)nv11_emit_identity(NV10_3D_MODELVIEW_MATRIX(0, 0));
    (void)nv11_emit_identity(NV10_3D_PROJECTION_MATRIX(0));
    (void)nv11_emit4(NV10_3D_VIEWPORT_TRANSLATE_X,
                     nv11_f32_bits(-2048.0f),
                     nv11_f32_bits(-2048.0f),
                     nv11_f32_bits(0.0f),
                     nv11_f32_bits(0.0f));

    /* Default vertex attributes */
    (void)nv11_emit4(NV10_3D_VERTEX_COL_4F_R,
                     0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
    (void)nv11_emit3(NV10_3D_VERTEX_COL2_3F_R, 0u, 0u, 0u);
    (void)nv11_emit3(NV10_3D_VERTEX_NOR_3F_X, 0u, 0u, 0x3F800000u);
    (void)nv11_emit4(NV10_3D_VERTEX_TX0_4F_S, 0u, 0u, 0u, 0x3F800000u);
    (void)nv11_emit4(NV10_3D_VERTEX_TX1_4F_S, 0u, 0u, 0u, 0x3F800000u);
    (void)nv11_emit1(NV10_3D_VERTEX_FOG_1F, 0u);
    (void)nv11_emit1(NV10_3D_EDGEFLAG_ENABLE, 1u);

    g_hx_d3d7_bridge.nv11_kickoff();
    g_hx_d3d7_bridge.nv11_sync();
    nv11_capture_pgraph_dbg(priv, "N02_HWCTX_DONE");
    if (priv->last_dbg.intr != 0u) {
        nv11_trace_raw(priv, "N02_WARN_PGRAPH_INTR\r\n");
    }
    return g_hx_d3d7_bridge.nv11_is_active();
}

/* ============================================================================
 * Render Target & Hardware Z-Buffer Resolution
 * ============================================================================ */
static uint32_t nv11_ensure_zbuf(NV11_PRIV *priv, uint32_t w, uint32_t h, uint32_t rt_bpp) {
    uint32_t z_bpp   = (rt_bpp == 32u) ? 32u : 16u;
    uint32_t z_pitch = (w * (z_bpp >> 3) + 63u) & ~63u;
    uint32_t need    = z_pitch * h;

    if (priv->z_ptr && priv->z_bpp == z_bpp && priv->z_pitch == z_pitch && priv->z_alloc_bytes >= need) {
        return 1u;
    }
    if (priv->z_ptr) {
        g_hx_d3d7_bridge.nv11_vram_free(priv->z_ptr);
        priv->z_ptr = HX_NULL;
        priv->z_off = 0u;
        priv->z_alloc_bytes = 0u;
    }
    void *zp = g_hx_d3d7_bridge.nv11_vram_alloc(need);
    if (!zp) {
        nv11_trace_raw(priv, "N03_ZALLOC_FAIL\r\n");
        return 0u;
    }
    uint32_t zoff = 0u;
    if (!g_hx_d3d7_bridge.nv11_ptr_to_offset(zp, &zoff)) {
        g_hx_d3d7_bridge.nv11_vram_free(zp);
        nv11_trace_raw(priv, "N03_ZOFF_FAIL\r\n");
        return 0u;
    }
    priv->z_ptr         = zp;
    priv->z_off         = zoff;
    priv->z_bpp         = z_bpp;
    priv->z_pitch       = z_pitch;
    priv->z_alloc_bytes = need;
    priv->rt_dirty      = 1u;
    nv11_trace_hex(priv, "N03_ZALLOC_OFF", zoff);
    return 1u;
}

static uint32_t nv11_resolve_rt(HX_D3D7_DEVICE *dev, NV11_PRIV *priv) {
    if (!dev->rt.rt_surf) return 0u;

    HX_DDSURFACEDESC2 sd;
    hx_d3d_memset(&sd, 0u, sizeof(sd));
    sd.dwSize = sizeof(sd);
    if (dev->rt.rt_surf->lpVtbl->Lock(dev->rt.rt_surf, HX_NULL, &sd, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK) {
        return 0u;
    }
    void    *surf_ptr = sd.lpSurface;
    uint32_t w        = sd.dwWidth;
    uint32_t h        = sd.dwHeight;
    uint32_t pitch    = (uint32_t)sd.lPitch;
    uint32_t bpp      = sd.ddpfPixelFormat.dwRGBBitCount;
    dev->rt.rt_surf->lpVtbl->Unlock(dev->rt.rt_surf, HX_NULL);

    if (bpp != 16u && bpp != 32u) return 0u;
    if (w == 0u || h == 0u || (pitch & 63u) != 0u) return 0u;

    uint32_t rt_off = 0u;
    if (!g_hx_d3d7_bridge.nv11_ptr_to_offset(surf_ptr, &rt_off)) {
        nv11_trace_hex(priv, "N04_RTOFF_FAIL_PTR", (uint32_t)(uintptr_t)surf_ptr);
        return 0u;
    }
    if (!nv11_ensure_zbuf(priv, w, h, bpp)) {
        return 0u;
    }

    uint32_t vpx = dev->vp.dwX;
    uint32_t vpy = dev->vp.dwY;
    uint32_t vpw = dev->vp.dwWidth ? dev->vp.dwWidth : w;
    uint32_t vph = dev->vp.dwHeight ? dev->vp.dwHeight : h;
    if (vpx + vpw > w) vpw = (vpx < w) ? (w - vpx) : 0u;
    if (vpy + vph > h) vph = (vpy < h) ? (h - vpy) : 0u;

    if (priv->rt_dirty ||
        priv->rt_off != rt_off || priv->rt_pitch != pitch ||
        priv->rt_width != w || priv->rt_height != h || priv->rt_bpp != bpp ||
        priv->vp_x != vpx || priv->vp_y != vpy || priv->vp_w != vpw || priv->vp_h != vph) {

        nv11_close_batch(priv);
        if (!g_hx_d3d7_bridge.nv11_3d_bind()) return 0u;

        /* NV11 RT switch quirk: 6x NOP before changing COLOR/ZETA/RT_FORMAT */
        for (uint32_t i = 0u; i < 6u; i++) {
            (void)nv11_emit1(NV10_3D_NOP, 0u);
        }

        /* Real NV11 Rev B2 silicon invariant: color & depth bpp are coupled in HW
         * (R5G6B5 -> Z16, A8R8G8B8 -> Z24S8) and RT_FORMAT[5:4] must be 0x00.
         * Setting DEPTH_Z16 (0x10) traps BAD_ARGUMENT (0x02000000) at mthd 0x0208.
         * Verified in nvOpenGL.dll sub_69527900: 0x0103 (16bpp), 0x0108 (32bpp). */
        uint32_t rt_fmt = NV10_3D_RT_FORMAT_TYPE_LINEAR |
                          ((bpp == 32u) ? NV10_3D_RT_FORMAT_COLOR_A8R8G8B8
                                        : NV10_3D_RT_FORMAT_COLOR_R5G6B5);
        float z_max = (priv->z_bpp == 32u) ? 16777215.0f : 65535.0f;

        (void)nv11_emit1(NV10_3D_COLOR_OFFSET, rt_off);
        (void)nv11_emit1(NV10_3D_ZETA_OFFSET,  priv->z_off);
        (void)nv11_emit2(NV10_3D_RT_FORMAT, rt_fmt, (priv->z_pitch << 16) | (pitch & 0xFFFFu));
        (void)nv11_emit2(NV10_3D_RT_HORIZ, (vpw << 16) | (vpx & 0xFFFFu), (vph << 16) | (vpy & 0xFFFFu));
        (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_HORIZ(0), ((w - 1u) << 16) | 0x08000800u);
        (void)nv11_emit1(NV10_3D_VIEWPORT_CLIP_VERT(0),  ((h - 1u) << 16) | 0x08000800u);
        (void)nv11_emit2(NV10_3D_DEPTH_RANGE_NEAR, nv11_f32_bits(0.0f), nv11_f32_bits(z_max));

        /* Program viewport scale in PROJECTION_MATRIX and center offset in
         * VIEWPORT_TRANSLATE so clip-space [-w,+w] maps directly to screen coords
         * (verified in nvOpenGL.dll sub_69505CC0/sub_69506380 and nv10_state_fb.c). */
        if (g_hx_d3d7_bridge.nv11_dma_start(NV_SUBCH7_TAG(NV10_3D_PROJECTION_MATRIX(0)), 16u)) {
            uint32_t sx = nv11_f32_bits((float)w * 0.5f);
            uint32_t sy = nv11_f32_bits((float)h * 0.5f);
            uint32_t sz = nv11_f32_bits(z_max);
            g_hx_d3d7_bridge.nv11_dma_next(sx);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(sy);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(sz);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0u);
            g_hx_d3d7_bridge.nv11_dma_next(0x3F800000u);
        }
        (void)nv11_emit4(NV10_3D_VIEWPORT_TRANSLATE_X,
                         nv11_f32_bits((float)w * 0.5f - 2048.0f),
                         nv11_f32_bits((float)h * 0.5f - 2048.0f),
                         0x00000000u,
                         0x00000000u);

        priv->rt_width  = w;
        priv->rt_height = h;
        priv->rt_bpp    = bpp;
        priv->rt_pitch  = pitch;
        priv->rt_off    = rt_off;
        priv->vp_x = vpx; priv->vp_y = vpy; priv->vp_w = vpw; priv->vp_h = vph;
        priv->rt_dirty = 0u;
        nv11_trace_hex(priv, "N04_RT_OFF", rt_off);
        nv11_trace_hex(priv, "N04_RT_FMT", rt_fmt);
        if (priv->trace_h && priv->trace_h != NV11_INVALID_HANDLE) {
            g_hx_d3d7_bridge.nv11_kickoff();
            g_hx_d3d7_bridge.nv11_sync();
            nv11_capture_pgraph_dbg(priv, "N04_RT_DBG");
        }
    }
    return 1u;
}

/* ============================================================================
 * Morton Swizzle & VRAM Texture Cache
 * ============================================================================ */
static uint32_t nv11_morton_offset(uint32_t x, uint32_t y, uint32_t w_log2, uint32_t h_log2) {
    uint32_t min_l = (w_log2 < h_log2) ? w_log2 : h_log2;
    uint32_t off = 0u;
    uint32_t bit;
    for (bit = 0u; bit < min_l; bit++) {
        off |= ((x >> bit) & 1u) << (bit * 2u);
        off |= ((y >> bit) & 1u) << (bit * 2u + 1u);
    }
    if (w_log2 > min_l) {
        off |= (x >> min_l) << (min_l * 2u);
    } else if (h_log2 > min_l) {
        off |= (y >> min_l) << (min_l * 2u);
    }
    return off;
}

static uint32_t nv11_upload_texture(NV11_PRIV *priv, const HX_D3D7_TEX_VIEW *tv) {
    if (!tv->locked || !tv->bits || tv->width == 0u || tv->height == 0u) return 0xFFFFFFFFu;
    if (tv->width > 2048u || tv->height > 2048u) return 0xFFFFFFFFu;
    if (!nv11_is_pow2(tv->width) || !nv11_is_pow2(tv->height)) return 0xFFFFFFFFu;

    uint32_t wl = nv11_log2(tv->width);
    uint32_t hl = nv11_log2(tv->height);
    uint32_t max_possible_mips = ((wl > hl) ? wl : hl) + 1u;
    uint32_t num_mips = (tv->mip_count > 1u) ? tv->mip_count : 1u;
    if (num_mips > max_possible_mips) num_mips = max_possible_mips;
    if (num_mips > HX_D3D7_MAX_MIPS)  num_mips = HX_D3D7_MAX_MIPS;

    uint32_t is_s3tc = hx_d3d7_is_s3tc_fourcc(tv->fourcc);
    uint32_t is_dxt  = (is_s3tc && !priv->force_sw_dxt) ? 1u : 0u;

    /* Check cache hit */
    uint32_t oldest_idx = 0u;
    uint32_t oldest_tick = 0xFFFFFFFFu;
    uint32_t slot = NV11_TEX_CACHE_SLOTS;

    for (uint32_t i = 0u; i < NV11_TEX_CACHE_SLOTS; i++) {
        NV11_TEX_ENTRY *e = &priv->tex_cache[i];
        if (e->valid && e->surf == tv->surf && e->src_bits == tv->bits &&
            e->width == tv->width && e->height == tv->height &&
            e->bpp == tv->bpp && e->fourcc == tv->fourcc &&
            e->mip_count == num_mips && e->is_dxt == is_dxt &&
            e->ck_enable == tv->ck_enable && e->ck_low == tv->ck_low) {
            e->last_used = ++priv->tick;
            return i;
        }
        if (!e->valid && slot == NV11_TEX_CACHE_SLOTS) {
            slot = i;
        } else if (e->valid && e->last_used < oldest_tick) {
            oldest_tick = e->last_used;
            oldest_idx = i;
        }
    }

    if (slot == NV11_TEX_CACHE_SLOTS) {
        slot = oldest_idx;
        if (priv->tex_cache[slot].vram_ptr) {
            g_hx_d3d7_bridge.nv11_vram_free(priv->tex_cache[slot].vram_ptr);
        }
        hx_d3d_memset(&priv->tex_cache[slot], 0u, sizeof(NV11_TEX_ENTRY));
    }

    /* Choose HW format */
    uint32_t hw_fmt = 0u;
    uint32_t dst_bpe = 2u;
    uint32_t mode = 0u; /* 0=copy16, 1=copy32, 2=565->1555_ck, 3=sw_dxt_argb32, 4=hw_dxt */

    if (is_dxt) {
        if (tv->fourcc == HX_FOURCC_DXT1)      hw_fmt = NV10_3D_TEX_FMT_DXT1;
        else if (tv->fourcc == HX_FOURCC_DXT3) hw_fmt = NV10_3D_TEX_FMT_DXT3;
        else if (tv->fourcc == HX_FOURCC_DXT5) hw_fmt = NV10_3D_TEX_FMT_DXT5;
        else return 0xFFFFFFFFu;
        mode = 4u;
    } else if (is_s3tc) {
        hw_fmt = NV10_3D_TEX_FMT_A8R8G8B8;
        dst_bpe = 4u;
        mode = 3u;
    } else if (tv->bpp == 16u) {
        if (tv->amask == 0xF000u) {
            hw_fmt = NV10_3D_TEX_FMT_A4R4G4B4; dst_bpe = 2u; mode = 0u;
        } else if (tv->amask == 0x8000u) {
            hw_fmt = NV10_3D_TEX_FMT_A1R5G5B5; dst_bpe = 2u; mode = 0u;
        } else if (tv->ck_enable) {
            hw_fmt = NV10_3D_TEX_FMT_A1R5G5B5; dst_bpe = 2u; mode = 2u;
        } else {
            hw_fmt = NV10_3D_TEX_FMT_R5G6B5;   dst_bpe = 2u; mode = 0u;
        }
    } else if (tv->bpp == 32u) {
        hw_fmt = (tv->amask != 0u) ? NV10_3D_TEX_FMT_A8R8G8B8 : NV10_3D_TEX_FMT_X8R8G8B8;
        dst_bpe = 4u;
        mode = 1u;
    } else {
        return 0xFFFFFFFFu;
    }

    /* Compute NV10 mipmap tree byte offsets (Mesa nouveau_texture.c relayout_texture) */
    uint32_t mip_offs[HX_D3D7_MAX_MIPS];
    uint32_t mip_sizes[HX_D3D7_MAX_MIPS];
    uint32_t offset = 0u;
    for (uint32_t m = 0u; m < num_mips; m++) {
        uint32_t mw = tv->width >> m;  if (mw == 0u) mw = 1u;
        uint32_t mh = tv->height >> m; if (mh == 0u) mh = 1u;
        uint32_t lvl_sz = is_dxt ? hx_d3d7_s3tc_level_bytes(tv->fourcc, mw, mh)
                                 : (mw * mh * dst_bpe);
        if (lvl_sz > 16u) offset = (offset + 63u) & ~63u;
        mip_offs[m]  = offset;
        mip_sizes[m] = lvl_sz;
        offset += lvl_sz;
    }
    uint32_t total_bytes = (offset + 63u) & ~63u;

    /* 128-byte aligned base VRAM offset (keep raw_ptr for vram_free) */
    void *raw_ptr = g_hx_d3d7_bridge.nv11_vram_alloc(total_bytes + 128u);
    if (!raw_ptr) return 0xFFFFFFFFu;
    uint32_t raw_off = 0u;
    if (!g_hx_d3d7_bridge.nv11_ptr_to_offset(raw_ptr, &raw_off)) {
        g_hx_d3d7_bridge.nv11_vram_free(raw_ptr);
        return 0xFFFFFFFFu;
    }
    uint32_t aligned_off = (raw_off + 127u) & ~127u;
    uint8_t *base_ptr = (uint8_t *)raw_ptr + (aligned_off - raw_off);

    for (uint32_t m = 0u; m < num_mips; m++) {
        const HX_D3D7_MIP_LEVEL *ml = &tv->mips[m];
        uint32_t mw = tv->width >> m;  if (mw == 0u) mw = 1u;
        uint32_t mh = tv->height >> m; if (mh == 0u) mh = 1u;
        uint8_t *dst_lvl = base_ptr + mip_offs[m];

        if (is_dxt) {
            if (!ml->bits) continue;
            hx_d3d_memcpy(dst_lvl, ml->bits, mip_sizes[m]);
        } else if (mode == 3u) {
            if (!ml->s3tc_argb) continue;
            uint32_t mwl = nv11_log2(mw);
            uint32_t mhl = nv11_log2(mh);
            uint32_t *dst = (uint32_t *)dst_lvl;
            for (uint32_t y = 0u; y < mh; y++) {
                const uint32_t *row = ml->s3tc_argb + y * ml->width;
                for (uint32_t x = 0u; x < mw; x++) {
                    dst[nv11_morton_offset(x, y, mwl, mhl)] = row[x];
                }
            }
        } else if (dst_bpe == 2u) {
            if (!ml->bits) continue;
            uint32_t mwl = nv11_log2(mw);
            uint32_t mhl = nv11_log2(mh);
            uint16_t *dst = (uint16_t *)dst_lvl;
            for (uint32_t y = 0u; y < mh; y++) {
                const uint16_t *row = (const uint16_t *)(ml->bits + (int32_t)y * ml->pitch);
                for (uint32_t x = 0u; x < mw; x++) {
                    uint16_t p = row[x];
                    if (mode == 2u) {
                        if (p >= (uint16_t)tv->ck_low && p <= (uint16_t)tv->ck_high) {
                            p = 0x0000u;
                        } else {
                            uint32_t r = (p >> 11) & 0x1Fu;
                            uint32_t g = (p >> 6)  & 0x1Fu;
                            uint32_t b = p & 0x1Fu;
                            p = (uint16_t)(0x8000u | (r << 10) | (g << 5) | b);
                        }
                    } else if (tv->ck_enable && tv->amask == 0x8000u &&
                               p >= (uint16_t)tv->ck_low && p <= (uint16_t)tv->ck_high) {
                        p &= 0x7FFFu;
                    }
                    dst[nv11_morton_offset(x, y, mwl, mhl)] = p;
                }
            }
        } else {
            if (!ml->bits) continue;
            uint32_t mwl = nv11_log2(mw);
            uint32_t mhl = nv11_log2(mh);
            uint32_t *dst = (uint32_t *)dst_lvl;
            for (uint32_t y = 0u; y < mh; y++) {
                const uint32_t *row = (const uint32_t *)(ml->bits + (int32_t)y * ml->pitch);
                for (uint32_t x = 0u; x < mw; x++) {
                    uint32_t p = row[x];
                    if (tv->ck_enable && (p & 0x00FFFFFFu) >= (tv->ck_low & 0x00FFFFFFu) &&
                        (p & 0x00FFFFFFu) <= (tv->ck_high & 0x00FFFFFFu)) {
                        p &= 0x00FFFFFFu;
                    }
                    dst[nv11_morton_offset(x, y, mwl, mhl)] = p;
                }
            }
        }
    }

    NV11_TEX_ENTRY *e = &priv->tex_cache[slot];
    e->surf      = tv->surf;
    e->src_bits  = tv->bits;
    e->width     = tv->width;
    e->height    = tv->height;
    e->w_log2    = wl;
    e->h_log2    = hl;
    e->bpp       = tv->bpp;
    e->fourcc    = tv->fourcc;
    e->mip_count = num_mips;
    e->is_dxt    = is_dxt;
    e->ck_enable = tv->ck_enable;
    e->ck_low    = tv->ck_low;
    e->hw_fmt    = hw_fmt;
    e->vram_off  = aligned_off;
    e->vram_ptr  = raw_ptr;
    e->last_used = ++priv->tick;
    e->valid     = 1u;
    priv->tex_uploads++;
    return slot;
}

/* ============================================================================
 * 2-Stage Register Combiners (DX7 Texture Stages 0 & 1 -> NV10 RC)
 * ============================================================================ */
static uint32_t rc_map_arg(uint32_t arg, uint32_t stage, uint32_t has_tex, uint32_t is_alpha_ch) {
    uint32_t sel  = arg & HX_D3DTA_SELECTMASK;
    uint32_t inv  = (arg & HX_D3DTA_COMPLEMENT) ? RC_MAP_INVERT : RC_MAP_IDENTITY;
    uint32_t a_up = (arg & HX_D3DTA_ALPHAREPLICATE) ? RC_USE_ALPHA : (is_alpha_ch ? RC_USE_ALPHA : RC_USE_RGB);
    uint32_t src;

    switch (sel) {
        case HX_D3DTA_DIFFUSE:   src = RC_SRC_PRIMARY; break;
        case HX_D3DTA_SPECULAR:  src = RC_SRC_SECONDARY; break;
        case HX_D3DTA_TFACTOR:   src = RC_SRC_CONSTANT0; break;
        case HX_D3DTA_TEXTURE:
            if (has_tex) src = (stage == 0u) ? RC_SRC_TEX0 : RC_SRC_TEX1;
            else         src = RC_SRC_PRIMARY;
            break;
        case HX_D3DTA_CURRENT:
        default:
            src = (stage == 0u) ? RC_SRC_PRIMARY : RC_SRC_SPARE0;
            break;
    }
    return src | a_up | inv;
}

static inline uint32_t rc_pack(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return ((a & 0xFFu) << 24) | ((b & 0xFFu) << 16) | ((c & 0xFFu) << 8) | (d & 0xFFu);
}

static void rc_build_stage(uint32_t op, uint32_t arg1, uint32_t arg2,
                           uint32_t stage, uint32_t has_tex, uint32_t is_alpha_ch,
                           uint32_t *out_in, uint32_t *out_out) {
    const uint32_t ZERO = RC_SRC_ZERO | (is_alpha_ch ? RC_USE_ALPHA : RC_USE_RGB) | RC_MAP_IDENTITY;
    const uint32_t ONE  = RC_SRC_ZERO | (is_alpha_ch ? RC_USE_ALPHA : RC_USE_RGB) | RC_MAP_INVERT;
    uint32_t a1 = rc_map_arg(arg1, stage, has_tex, is_alpha_ch);
    uint32_t a2 = rc_map_arg(arg2, stage, has_tex, is_alpha_ch);

    switch (op) {
        case HX_D3DTOP_SELECTARG1:
            *out_in  = rc_pack(a1, ONE, ZERO, ZERO);
            *out_out = RC_OUT_AB_SPARE0 | RC_OUT_SCALE_1X;
            break;
        case HX_D3DTOP_SELECTARG2:
            *out_in  = rc_pack(a2, ONE, ZERO, ZERO);
            *out_out = RC_OUT_AB_SPARE0 | RC_OUT_SCALE_1X;
            break;
        case HX_D3DTOP_MODULATE:
            *out_in  = rc_pack(a1, a2, ZERO, ZERO);
            *out_out = RC_OUT_AB_SPARE0 | RC_OUT_SCALE_1X;
            break;
        case HX_D3DTOP_MODULATE2X:
            *out_in  = rc_pack(a1, a2, ZERO, ZERO);
            *out_out = RC_OUT_AB_SPARE0 | RC_OUT_SCALE_2X;
            break;
        case HX_D3DTOP_MODULATE4X:
            *out_in  = rc_pack(a1, a2, ZERO, ZERO);
            *out_out = RC_OUT_AB_SPARE0 | RC_OUT_SCALE_4X;
            break;
        case HX_D3DTOP_ADD:
            *out_in  = rc_pack(a1, ONE, a2, ONE);
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_SCALE_1X;
            break;
        case HX_D3DTOP_ADDSIGNED:
            *out_in  = rc_pack(a1, ONE, a2, ONE);
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_BIAS_NEG_HALF | RC_OUT_SCALE_1X;
            break;
        case HX_D3DTOP_SUBTRACT:
            *out_in  = rc_pack(a1, ONE, a2, (RC_SRC_ZERO | RC_USE_RGB | 0x40u)); /* -1 via EXPAND_NORMAL */
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_SCALE_1X;
            break;
        case HX_D3DTOP_BLENDDIFFUSEALPHA: {
            uint32_t fa  = RC_SRC_PRIMARY | RC_USE_ALPHA | RC_MAP_IDENTITY;
            uint32_t ifa = RC_SRC_PRIMARY | RC_USE_ALPHA | RC_MAP_INVERT;
            *out_in  = rc_pack(a1, fa, a2, ifa);
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_SCALE_1X;
            break;
        }
        case HX_D3DTOP_BLENDTEXTUREALPHA: {
            uint32_t tsrc = has_tex ? ((stage == 0u) ? RC_SRC_TEX0 : RC_SRC_TEX1) : RC_SRC_PRIMARY;
            uint32_t fa   = tsrc | RC_USE_ALPHA | RC_MAP_IDENTITY;
            uint32_t ifa  = tsrc | RC_USE_ALPHA | RC_MAP_INVERT;
            *out_in  = rc_pack(a1, fa, a2, ifa);
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_SCALE_1X;
            break;
        }
        case HX_D3DTOP_BLENDFACTORALPHA: {
            uint32_t fa  = RC_SRC_CONSTANT0 | RC_USE_ALPHA | RC_MAP_IDENTITY;
            uint32_t ifa = RC_SRC_CONSTANT0 | RC_USE_ALPHA | RC_MAP_INVERT;
            *out_in  = rc_pack(a1, fa, a2, ifa);
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_SCALE_1X;
            break;
        }
        case HX_D3DTOP_BLENDCURRENTALPHA: {
            uint32_t csrc = (stage == 0u) ? RC_SRC_PRIMARY : RC_SRC_SPARE0;
            uint32_t fa   = csrc | RC_USE_ALPHA | RC_MAP_IDENTITY;
            uint32_t ifa  = csrc | RC_USE_ALPHA | RC_MAP_INVERT;
            *out_in  = rc_pack(a1, fa, a2, ifa);
            *out_out = RC_OUT_SUM_SPARE0 | RC_OUT_SCALE_1X;
            break;
        }
        default: {
            /* DISABLE or unsupported -> pass previous */
            uint32_t prev = (stage == 0u) ? RC_SRC_PRIMARY : RC_SRC_SPARE0;
            *out_in  = rc_pack(prev | (is_alpha_ch ? RC_USE_ALPHA : RC_USE_RGB), ONE, ZERO, ZERO);
            *out_out = RC_OUT_AB_SPARE0 | RC_OUT_SCALE_1X;
            break;
        }
    }
}

/* ============================================================================
 * Flush Full D3D7 Render, Texture & Combiner State to Celsius Subchannel 7
 * ============================================================================ */
static void nv11_flush_state(HX_D3D7_DEVICE *dev, NV11_PRIV *priv) {
    nv11_close_batch(priv);
    if (!g_hx_d3d7_bridge.nv11_3d_bind()) return;

    /* Upload & bind textures for stages 0 & 1 */
    uint32_t stage_op[2];
    uint32_t stage_aop[2];
    uint32_t has_tex[2] = { 0u, 0u };
    uint32_t any_ck = 0u;

    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        stage_op[s]  = dev->tss[s][HX_D3DTSS_COLOROP];
        stage_aop[s] = dev->tss[s][HX_D3DTSS_ALPHAOP];
        if (stage_op[s] == HX_D3DTOP_DISABLE) {
            priv->bound_tex[s] = 0xFFFFFFFFu;
            (void)nv11_emit1(NV10_3D_TEX_ENABLE(s), 0u);
            continue;
        }
        if (dev->tex_view[s].locked && dev->tex_view[s].bits) {
            uint32_t idx = nv11_upload_texture(priv, &dev->tex_view[s]);
            if (idx != 0xFFFFFFFFu) {
                NV11_TEX_ENTRY *e = &priv->tex_cache[idx];
                uint32_t wrap_s = nv11_map_wrap(dev->tss[s][HX_D3DTSS_ADDRESSU]);
                uint32_t wrap_t = nv11_map_wrap(dev->tss[s][HX_D3DTSS_ADDRESSV]);
                uint32_t mag_f  = (dev->tss[s][HX_D3DTSS_MAGFILTER] == HX_D3DTFG_LINEAR) ? 2u : 1u;
                uint32_t min_lin = (dev->tss[s][HX_D3DTSS_MINFILTER] == HX_D3DTFN_LINEAR) ? 1u : 0u;
                uint32_t mip_f  = dev->tss[s][HX_D3DTSS_MIPFILTER];
                uint32_t use_mip = (e->mip_count > 1u && mip_f != HX_D3DTFP_NONE) ? 1u : 0u;
                uint32_t min_f;
                if (!use_mip) {
                    min_f = min_lin ? NV10_3D_TEX_MIN_LINEAR : NV10_3D_TEX_MIN_NEAREST;
                } else if (mip_f == HX_D3DTFP_LINEAR) {
                    min_f = min_lin ? NV10_3D_TEX_MIN_LINEAR_MIPMAP_LINEAR
                                    : NV10_3D_TEX_MIN_NEAREST_MIPMAP_LINEAR;
                } else {
                    min_f = min_lin ? NV10_3D_TEX_MIN_LINEAR_MIPMAP_NEAREST
                                    : NV10_3D_TEX_MIN_NEAREST_MIPMAP_NEAREST;
                }

                uint32_t tx_fmt = (wrap_t << 28) | (wrap_s << 24) |
                                  (e->h_log2 << 20) | (e->w_log2 << 16) |
                                  (1u << 12) | (5u << 4) |
                                  e->hw_fmt | NV10_3D_TEX_FMT_DMA0;
                uint32_t tx_flt = (mag_f << 28) | (min_f << 24);
                uint32_t tx_en  = NV10_3D_TEX_ENABLE_ENABLE;

                if (use_mip) {
                    uint32_t lod_max = e->mip_count - 1u;
                    if (lod_max > 15u) lod_max = 15u;
                    uint32_t lod_min = dev->tss[s][HX_D3DTSS_MAXMIPLEVEL];
                    if (lod_min > lod_max) lod_min = lod_max;
                    float bias_f = hx_d3d_u32_to_f(dev->tss[s][HX_D3DTSS_MIPMAPLODBIAS]);
                    int32_t ibias = (int32_t)(bias_f + (bias_f >= 0.0f ? 0.5f : -0.5f));
                    ibias = hx_d3d_clampi(ibias, 0, 15);
                    tx_fmt |= NV10_3D_TEX_FMT_MIPMAP;
                    tx_flt |= ((uint32_t)ibias & 0xFu) << 8;
                    tx_en  |= (lod_min << 26) | (lod_max << 14);
                }

                (void)nv11_emit1(NV10_3D_TEX_FORMAT(s), tx_fmt);
                (void)nv11_emit1(NV10_3D_TEX_OFFSET(s), e->vram_off);
                (void)nv11_emit1(NV10_3D_TEX_FILTER(s), tx_flt);
                (void)nv11_emit1(NV10_3D_TEX_ENABLE(s), tx_en);

                priv->bound_tex[s] = idx;
                has_tex[s] = 1u;
                if (e->ck_enable) any_ck = 1u;
                continue;
            }
        }
        priv->bound_tex[s] = 0xFFFFFFFFu;
        (void)nv11_emit1(NV10_3D_TEX_ENABLE(s), 0u);
    }

    priv->tex0_active = has_tex[0];
    priv->tex1_active = has_tex[1];

    /* 2-stage Register Combiners */
    uint32_t a0_in, a0_out, c0_in, c0_out;
    uint32_t a1_in = 0u, a1_out = 0u, c1_in = 0u, c1_out = 0u;
    uint32_t s0_on = (stage_op[0] != HX_D3DTOP_DISABLE) ? 1u : 0u;
    uint32_t s1_on = (s0_on && stage_op[1] != HX_D3DTOP_DISABLE) ? 1u : 0u;

    if (s0_on) {
        rc_build_stage(stage_op[0], dev->tss[0][HX_D3DTSS_COLORARG1], dev->tss[0][HX_D3DTSS_COLORARG2],
                       0u, has_tex[0], 0u, &c0_in, &c0_out);
        rc_build_stage((stage_aop[0] != HX_D3DTOP_DISABLE) ? stage_aop[0] : HX_D3DTOP_SELECTARG2,
                       dev->tss[0][HX_D3DTSS_ALPHAARG1], dev->tss[0][HX_D3DTSS_ALPHAARG2],
                       0u, has_tex[0], 1u, &a0_in, &a0_out);
    } else {
        rc_build_stage(HX_D3DTOP_SELECTARG1, HX_D3DTA_DIFFUSE, HX_D3DTA_DIFFUSE,
                       0u, 0u, 0u, &c0_in, &c0_out);
        rc_build_stage(HX_D3DTOP_SELECTARG1, HX_D3DTA_DIFFUSE, HX_D3DTA_DIFFUSE,
                       0u, 0u, 1u, &a0_in, &a0_out);
    }

    if (s1_on) {
        rc_build_stage(stage_op[1], dev->tss[1][HX_D3DTSS_COLORARG1], dev->tss[1][HX_D3DTSS_COLORARG2],
                       1u, has_tex[1], 0u, &c1_in, &c1_out);
        rc_build_stage((stage_aop[1] != HX_D3DTOP_DISABLE) ? stage_aop[1] : HX_D3DTOP_SELECTARG2,
                       dev->tss[1][HX_D3DTSS_ALPHAARG1], dev->tss[1][HX_D3DTSS_ALPHAARG2],
                       1u, has_tex[1], 1u, &a1_in, &a1_out);
        c1_out |= (0x5u << 27); /* 2 active general combiners */
    } else {
        c1_out |= (0x3u << 27); /* 1 active general combiner */
    }

    uint32_t tfactor = dev->rs[HX_D3DRS_TEXTUREFACTOR]; /* ARGB matches RC_COLOR */
    (void)nv11_emit1(NV10_3D_RC_IN_ALPHA(0),  a0_in);
    (void)nv11_emit1(NV10_3D_RC_IN_RGB(0),    c0_in);
    (void)nv11_emit1(NV10_3D_RC_COLOR(0),     tfactor);
    (void)nv11_emit1(NV10_3D_RC_OUT_ALPHA(0), a0_out);
    (void)nv11_emit1(NV10_3D_RC_OUT_RGB(0),   c0_out);

    (void)nv11_emit1(NV10_3D_RC_IN_ALPHA(1),  a1_in);
    (void)nv11_emit1(NV10_3D_RC_IN_RGB(1),    c1_in);
    (void)nv11_emit1(NV10_3D_RC_COLOR(1),     tfactor);
    (void)nv11_emit1(NV10_3D_RC_OUT_ALPHA(1), a1_out);
    (void)nv11_emit1(NV10_3D_RC_OUT_RGB(1),   c1_out);

    /* Final combiner: x = A*B + (1-A)*C + E*F, alpha = G */
    uint32_t spec_en = dev->rs[HX_D3DRS_SPECULARENABLE] ? 1u : 0u;
    uint32_t fog_en  = dev->rs[HX_D3DRS_FOGENABLE] ? 1u : 0u;
    priv->spec_active = spec_en;
    priv->fog_active  = fog_en;

    uint32_t final0;
    uint32_t final1;
    if (!fog_en && !spec_en) {
        final0 = 0x0000000Cu; /* D = SPARE0_RGB */
        final1 = 0x00001C80u; /* G = SPARE0_ALPHA | COLOR_SUM_CLAMP */
    } else {
        uint32_t fa = fog_en ? (RC_SRC_FOG | RC_USE_ALPHA | RC_MAP_IDENTITY)
                             : (RC_SRC_ZERO | RC_USE_ALPHA | RC_MAP_INVERT);
        uint32_t fb = RC_SRC_SPARE0 | RC_USE_RGB | RC_MAP_IDENTITY;
        uint32_t fc = fog_en ? (RC_SRC_FOG | RC_USE_RGB | RC_MAP_IDENTITY)
                             : (RC_SRC_ZERO | RC_USE_RGB | RC_MAP_IDENTITY);
        uint32_t fd = spec_en ? (RC_SRC_E_TIMES_F | RC_USE_RGB | RC_MAP_IDENTITY)
                              : (RC_SRC_ZERO | RC_USE_RGB | RC_MAP_IDENTITY);
        uint32_t fe = fog_en ? (RC_SRC_FOG | RC_USE_ALPHA | RC_MAP_IDENTITY)
                             : (RC_SRC_ZERO | RC_USE_ALPHA | RC_MAP_INVERT);
        uint32_t ff = spec_en ? (RC_SRC_SECONDARY | RC_USE_RGB | RC_MAP_IDENTITY)
                              : (RC_SRC_ZERO | RC_USE_RGB | RC_MAP_IDENTITY);
        uint32_t fg = RC_SRC_SPARE0 | RC_USE_ALPHA | RC_MAP_IDENTITY;

        final0 = rc_pack(fa, fb, fc, fd);
        final1 = ((fe & 0xFFu) << 24) | ((ff & 0xFFu) << 16) |
                 ((fg & 0xFFu) << 8)  | NV10_3D_RC_FINAL1_COLOR_SUM_CLAMP;
    }
    (void)nv11_emit2(NV10_3D_RC_FINAL0, final0, final1);

    /* Color mask & hardware 8-bit stencil (Z24S8 in 32bpp mode only) */
    (void)nv11_emit1(NV10_3D_COLOR_MASK, 0x01010101u);
    if (dev->rs[HX_D3DRS_STENCILENABLE] != 0u && priv->z_bpp == 32u) {
        (void)nv11_emit1(NV10_3D_STENCIL_ENABLE, 1u);
        (void)nv11_emit1(NV10_3D_STENCIL_MASK, dev->rs[HX_D3DRS_STENCILWRITEMASK] & 0xFFu);
        (void)nv11_emit3(NV10_3D_STENCIL_FUNC_FUNC,
                         nv11_map_cmp(dev->rs[HX_D3DRS_STENCILFUNC]),
                         dev->rs[HX_D3DRS_STENCILREF] & 0xFFu,
                         dev->rs[HX_D3DRS_STENCILMASK] & 0xFFu);
        (void)nv11_emit3(NV10_3D_STENCIL_OP_FAIL,
                         nv11_map_stencil_op(dev->rs[HX_D3DRS_STENCILFAIL]),
                         nv11_map_stencil_op(dev->rs[HX_D3DRS_STENCILZFAIL]),
                         nv11_map_stencil_op(dev->rs[HX_D3DRS_STENCILPASS]));
    } else {
        (void)nv11_emit1(NV10_3D_STENCIL_ENABLE, 0u);
        (void)nv11_emit1(NV10_3D_STENCIL_MASK, 0x00u);
    }

    /* Depth test / write / func */
    uint32_t z_en = (dev->rs[HX_D3DRS_ZENABLE] != HX_D3DZB_FALSE) ? 1u : 0u;
    uint32_t z_wr = dev->rs[HX_D3DRS_ZWRITEENABLE] ? 1u : 0u;
    (void)nv11_emit1(NV10_3D_DEPTH_TEST_ENABLE, z_en);
    (void)nv11_emit1(NV10_3D_DEPTH_WRITE_ENABLE, z_wr);
    (void)nv11_emit1(NV10_3D_DEPTH_FUNC, nv11_map_cmp(dev->rs[HX_D3DRS_ZFUNC]));

    /* Alpha test (auto-enabled for colorkeyed textures) */
    uint32_t at_en = dev->rs[HX_D3DRS_ALPHATESTENABLE] ? 1u : 0u;
    uint32_t at_fn = dev->rs[HX_D3DRS_ALPHAFUNC];
    uint32_t at_rf = dev->rs[HX_D3DRS_ALPHAREF] & 0xFFu;
    if (!at_en && any_ck && dev->rs[HX_D3DRS_COLORKEYENABLE]) {
        at_en = 1u;
        at_fn = HX_D3DCMP_GREATER;
        at_rf = 0u;
    }
    (void)nv11_emit1(NV10_3D_ALPHA_FUNC_ENABLE, at_en);
    (void)nv11_emit2(NV10_3D_ALPHA_FUNC_FUNC, nv11_map_cmp(at_fn), at_rf);

    /* Alpha blend */
    uint32_t bl_en = dev->rs[HX_D3DRS_ALPHABLENDENABLE] ? 1u : 0u;
    (void)nv11_emit1(NV10_3D_BLEND_FUNC_ENABLE, bl_en);
    if (bl_en) {
        (void)nv11_emit2(NV10_3D_BLEND_FUNC_SRC,
                         nv11_map_blend(dev->rs[HX_D3DRS_SRCBLEND]),
                         nv11_map_blend(dev->rs[HX_D3DRS_DESTBLEND]));
        (void)nv11_emit1(NV10_3D_BLEND_EQUATION, 0x8006u); /* FUNC_ADD */
    }

    /* Shade / Fill / Dither / Cull (clipper handles culling) */
    uint32_t shade = (dev->rs[HX_D3DRS_SHADEMODE] == HX_D3DSHADE_FLAT) ? 0x1D00u : 0x1D01u;
    uint32_t fill  = (dev->rs[HX_D3DRS_FILLMODE] == HX_D3DFILL_POINT) ? 0x1B00u :
                     (dev->rs[HX_D3DRS_FILLMODE] == HX_D3DFILL_WIREFRAME) ? 0x1B01u : 0x1B02u;
    (void)nv11_emit1(NV10_3D_SHADE_MODEL, shade);
    (void)nv11_emit2(NV10_3D_POLYGON_MODE_FRONT, fill, fill);
    (void)nv11_emit1(NV10_3D_DITHER_ENABLE, dev->rs[HX_D3DRS_DITHERENABLE] ? 1u : 0u);
    (void)nv11_emit1(NV10_3D_CULL_FACE_ENABLE, 0u);

    /* Fog (FOG_COLOR is ABGR: R in [7:0]) */
    (void)nv11_emit1(NV10_3D_FOG_ENABLE, fog_en);
    if (fog_en) {
        uint32_t fc_argb = dev->rs[HX_D3DRS_FOGCOLOR];
        uint32_t fc_abgr = ((fc_argb & 0x00FF0000u) >> 16) |
                           (fc_argb & 0x0000FF00u) |
                           ((fc_argb & 0x000000FFu) << 16) |
                           (fc_argb & 0xFF000000u);
        (void)nv11_emit1(NV10_3D_FOG_COLOR, fc_abgr);
    }

    /* Update RT_HORIZ / RT_VERT scissor if viewport changed mid-scene */
    if (priv->rt_width > 0u && priv->rt_height > 0u) {
        uint32_t vpx = dev->vp.dwX;
        uint32_t vpy = dev->vp.dwY;
        uint32_t vpw = dev->vp.dwWidth ? dev->vp.dwWidth : priv->rt_width;
        uint32_t vph = dev->vp.dwHeight ? dev->vp.dwHeight : priv->rt_height;
        if (vpx + vpw > priv->rt_width)  vpw = (vpx < priv->rt_width)  ? (priv->rt_width - vpx)  : 0u;
        if (vpy + vph > priv->rt_height) vph = (vpy < priv->rt_height) ? (priv->rt_height - vpy) : 0u;
        if (vpx != priv->vp_x || vpy != priv->vp_y || vpw != priv->vp_w || vph != priv->vp_h) {
            (void)nv11_emit2(NV10_3D_RT_HORIZ, (vpw << 16) | (vpx & 0xFFFFu), (vph << 16) | (vpy & 0xFFFFu));
            priv->vp_x = vpx; priv->vp_y = vpy; priv->vp_w = vpw; priv->vp_h = vph;
        }
    }

    priv->state_dirty = 0u;
}

/* ============================================================================
 * Backend Ops Implementation
 * ============================================================================ */
static uint32_t HX_STDCALL nv11_be_init(HX_D3D7_DEVICE *dev) {
    if (!hx_d3d7_nv11_is_active()) {
        return HX_D3DERR_INVALID_DEVICE;
    }

    NV11_PRIV *priv = (NV11_PRIV *)VirtualAlloc(
        HX_NULL, sizeof(NV11_PRIV), HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!priv) return HX_E_OUTOFMEMORY;
    hx_d3d_memset(priv, 0u, sizeof(*priv));

    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        priv->bound_tex[s] = 0xFFFFFFFFu;
    }

    if (nv11_trace_enabled()) {
        priv->trace_h = CreateFileA("NV11TRC.TXT", NV11_GENERIC_WRITE, 0u,
                                    HX_NULL, NV11_CREATE_ALWAYS, NV11_FILE_ATTR_NORM, HX_NULL);
        if (priv->trace_h == NV11_INVALID_HANDLE) priv->trace_h = HX_NULL;
        nv11_trace_raw(priv, "NV11_TRACE_START\r\n");
    }
    {
        char swdxt_buf[8];
        uint32_t sn = GetEnvironmentVariableA("HX_NV11_SWDXT", swdxt_buf, sizeof(swdxt_buf));
        priv->force_sw_dxt = (sn > 0u && swdxt_buf[0] == '1') ? 1u : 0u;
    }

    uint32_t st[16];
    hx_d3d_memset(st, 0u, sizeof(st));
    g_hx_d3d7_bridge.nv11_get_stats(st);
    priv->vendor_id  = st[2];
    priv->device_id  = st[3];
    priv->revision   = st[4];
    priv->vram_bytes = st[5];
    priv->is_nv10    = (priv->device_id >= 0x0100u && priv->device_id <= 0x0103u) ? 1u : 0u;

    nv11_trace_hex(priv, "NV11_DID", priv->device_id);
    nv11_trace_hex(priv, "NV11_REV", priv->revision);
    nv11_trace_hex(priv, "NV11_VRAM", priv->vram_bytes);

    if (!nv11_3d_init_hwctx(priv)) {
        if (priv->trace_h) CloseHandle(priv->trace_h);
        VirtualFree(priv, 0u, HX_MEM_RELEASE);
        return HX_D3DERR_INITFAILED;
    }

    priv->rt_dirty    = 1u;
    priv->state_dirty = 1u;
    dev->backend_priv = priv;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL nv11_be_begin_scene(HX_D3D7_DEVICE *dev) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv || priv->faulted) return HX_E_FAIL;
    priv->state_dirty = 1u;
    if (!nv11_resolve_rt(dev, priv)) return HX_E_FAIL;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL nv11_be_end_scene(HX_D3D7_DEVICE *dev) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv) return HX_E_FAIL;
    nv11_close_batch(priv);
    g_hx_d3d7_bridge.nv11_kickoff();
    g_hx_d3d7_bridge.nv11_sync();
    nv11_capture_pgraph_dbg(priv, "N07_END_SCENE");
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL nv11_be_clear(HX_D3D7_DEVICE *dev, uint32_t count, const HX_D3DRECT *rects,
                                         uint32_t flags, HX_D3DCOLOR color, float z, uint32_t stencil) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv || priv->faulted) return HX_E_FAIL;
    if ((flags & (HX_D3DCLEAR_TARGET | HX_D3DCLEAR_ZBUFFER | HX_D3DCLEAR_STENCIL)) == 0u) {
        return HX_D3D_OK;
    }

    nv11_close_batch(priv);
    if (!nv11_resolve_rt(dev, priv)) return HX_E_FAIL;
    if (!g_hx_d3d7_bridge.nv11_3d_bind()) return HX_E_FAIL;

    /* Pure Celsius 3D quad clear on Subchannel 7 (zero 2D/3D PGRAPH switching) */
    const uint32_t ZERO_RGB = RC_SRC_ZERO | RC_USE_RGB   | RC_MAP_IDENTITY;
    const uint32_t ONE_RGB  = RC_SRC_ZERO | RC_USE_RGB   | RC_MAP_INVERT;
    const uint32_t ZERO_A   = RC_SRC_ZERO | RC_USE_ALPHA | RC_MAP_IDENTITY;
    const uint32_t ONE_A    = RC_SRC_ZERO | RC_USE_ALPHA | RC_MAP_INVERT;

    (void)nv11_emit2(NV10_3D_TEX_ENABLE(0), 0u, 0u);
    (void)nv11_emit1(NV10_3D_RC_IN_ALPHA(0),  rc_pack(RC_SRC_PRIMARY | RC_USE_ALPHA, ONE_A,   ZERO_A,   ZERO_A));
    (void)nv11_emit1(NV10_3D_RC_IN_RGB(0),    rc_pack(RC_SRC_PRIMARY | RC_USE_RGB,   ONE_RGB, ZERO_RGB, ZERO_RGB));
    (void)nv11_emit1(NV10_3D_RC_OUT_ALPHA(0), RC_OUT_AB_SPARE0);
    (void)nv11_emit1(NV10_3D_RC_OUT_RGB(0),   RC_OUT_AB_SPARE0);
    (void)nv11_emit1(NV10_3D_RC_OUT_ALPHA(1), 0u);
    (void)nv11_emit1(NV10_3D_RC_OUT_RGB(1),   (0x3u << 27));
    (void)nv11_emit2(NV10_3D_RC_FINAL0, 0x0000000Cu, 0x00001C80u);

    (void)nv11_emit1(NV10_3D_ALPHA_FUNC_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_BLEND_FUNC_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_FOG_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_CULL_FACE_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_DITHER_ENABLE, 0u);
    (void)nv11_emit1(NV10_3D_SHADE_MODEL, 0x1D00u); /* FLAT */
    (void)nv11_emit2(NV10_3D_POLYGON_MODE_FRONT, 0x1B02u, 0x1B02u);

    (void)nv11_emit1(NV10_3D_COLOR_MASK, (flags & HX_D3DCLEAR_TARGET) ? 0x01010101u : 0x00000000u);
    if (flags & HX_D3DCLEAR_ZBUFFER) {
        (void)nv11_emit1(NV10_3D_DEPTH_TEST_ENABLE, 1u);
        (void)nv11_emit1(NV10_3D_DEPTH_WRITE_ENABLE, 1u);
        (void)nv11_emit1(NV10_3D_DEPTH_FUNC, 0x207u); /* ALWAYS */
    } else {
        (void)nv11_emit1(NV10_3D_DEPTH_TEST_ENABLE, 0u);
        (void)nv11_emit1(NV10_3D_DEPTH_WRITE_ENABLE, 0u);
    }

    if ((flags & HX_D3DCLEAR_STENCIL) && priv->z_bpp == 32u) {
        (void)nv11_emit1(NV10_3D_STENCIL_ENABLE, 1u);
        (void)nv11_emit1(NV10_3D_STENCIL_MASK, 0xFFu);
        (void)nv11_emit3(NV10_3D_STENCIL_FUNC_FUNC, 0x207u, stencil & 0xFFu, 0xFFu);
        (void)nv11_emit3(NV10_3D_STENCIL_OP_FAIL, 0x1E01u, 0x1E01u, 0x1E01u);
    } else {
        (void)nv11_emit1(NV10_3D_STENCIL_ENABLE, 0u);
        (void)nv11_emit1(NV10_3D_STENCIL_MASK, 0x00u);
    }

    float inv255 = 1.0f / 255.0f;
    float cr = (float)((color >> 16) & 0xFFu) * inv255;
    float cg = (float)((color >> 8)  & 0xFFu) * inv255;
    float cb = (float)(color & 0xFFu) * inv255;
    float ca = (float)((color >> 24) & 0xFFu) * inv255;
    float inv_hw = 2.0f / (float)priv->rt_width;
    float inv_hh = 2.0f / (float)priv->rt_height;
    float z_ndc  = hx_d3d_clampf(z, 0.0f, 1.0f);

    (void)nv11_emit1(NV10_3D_VERTEX_BEGIN_END, NV10_3D_BEGIN_TRIANGLES);
    (void)nv11_emit4(NV10_3D_VERTEX_COL_4F_R,
                     nv11_f32_bits(cr), nv11_f32_bits(cg), nv11_f32_bits(cb), nv11_f32_bits(ca));

    uint32_t n = (count > 0u && rects != HX_NULL) ? count : 1u;
    for (uint32_t i = 0u; i < n; i++) {
        int32_t x0, y0, x1, y1;
        if (count > 0u && rects != HX_NULL) {
            x0 = rects[i].x1; y0 = rects[i].y1;
            x1 = rects[i].x2; y1 = rects[i].y2;
        } else {
            x0 = (int32_t)priv->vp_x; y0 = (int32_t)priv->vp_y;
            x1 = (int32_t)(priv->vp_x + priv->vp_w);
            y1 = (int32_t)(priv->vp_y + priv->vp_h);
        }
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (int32_t)priv->rt_width)  x1 = (int32_t)priv->rt_width;
        if (y1 > (int32_t)priv->rt_height) y1 = (int32_t)priv->rt_height;
        if (x1 <= x0 || y1 <= y0) continue;

        uint32_t fx0 = nv11_f32_bits((float)x0 * inv_hw - 1.0f);
        uint32_t fy0 = nv11_f32_bits((float)y0 * inv_hh - 1.0f);
        uint32_t fx1 = nv11_f32_bits((float)x1 * inv_hw - 1.0f);
        uint32_t fy1 = nv11_f32_bits((float)y1 * inv_hh - 1.0f);
        uint32_t fz  = nv11_f32_bits(z_ndc);
        uint32_t fw  = 0x3F800000u; /* 1.0f */

        (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X, fx0, fy0, fz, fw);
        (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X, fx1, fy0, fz, fw);
        (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X, fx1, fy1, fz, fw);
        (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X, fx0, fy0, fz, fw);
        (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X, fx1, fy1, fz, fw);
        (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X, fx0, fy1, fz, fw);
    }

    (void)nv11_emit1(NV10_3D_VERTEX_BEGIN_END, NV10_3D_BEGIN_STOP);
    (void)nv11_emit1(NV10_3D_COLOR_MASK, 0x01010101u);
    (void)nv11_emit1(NV10_3D_STENCIL_ENABLE, 0u);
    priv->state_dirty = 1u;

    if (priv->trace_h && priv->trace_h != NV11_INVALID_HANDLE && !priv->traced_first_clear) {
        priv->traced_first_clear = 1u;
        g_hx_d3d7_bridge.nv11_kickoff();
        g_hx_d3d7_bridge.nv11_sync();
        nv11_capture_pgraph_dbg(priv, "N05_CLEAR_DBG");
    }
    return HX_D3D_OK;
}

static inline void nv11_emit_vertex(const NV11_PRIV *priv, const HX_D3D7_SVERT *v) {
    /* Exact float immediate-mode methods verified in Mesa nv10_render.c (EMIT_IMM) */
    (void)nv11_emit4(NV10_3D_VERTEX_COL_4F_R,
                     nv11_f32_bits(hx_d3d_clampf(v->r, 0.0f, 1.0f)),
                     nv11_f32_bits(hx_d3d_clampf(v->g, 0.0f, 1.0f)),
                     nv11_f32_bits(hx_d3d_clampf(v->b, 0.0f, 1.0f)),
                     nv11_f32_bits(hx_d3d_clampf(v->a, 0.0f, 1.0f)));

    if (priv->spec_active) {
        (void)nv11_emit3(NV10_3D_VERTEX_COL2_3F_R,
                         nv11_f32_bits(hx_d3d_clampf(v->sr, 0.0f, 1.0f)),
                         nv11_f32_bits(hx_d3d_clampf(v->sg, 0.0f, 1.0f)),
                         nv11_f32_bits(hx_d3d_clampf(v->sb, 0.0f, 1.0f)));
    }
    if (priv->fog_active) {
        /* NV10 FOG_COEFF={2,-1,0} computes FOG_ALPHA = clamp(1.0 - c, 0, 1),
         * so pass c = 1.0 - v->fog to produce FOG_ALPHA = v->fog (1=clear, 0=fog). */
        float fog_c = 1.0f - hx_d3d_clampf(v->fog, 0.0f, 1.0f);
        (void)nv11_emit1(NV10_3D_VERTEX_FOG_1F, nv11_f32_bits(fog_c));
    }
    if (priv->tex0_active) {
        (void)nv11_emit4(NV10_3D_VERTEX_TX0_4F_S,
                         nv11_f32_bits(v->u0), nv11_f32_bits(v->v0),
                         0x00000000u, 0x3F800000u);
    }
    if (priv->tex1_active) {
        (void)nv11_emit4(NV10_3D_VERTEX_TX1_4F_S,
                         nv11_f32_bits(v->u1), nv11_f32_bits(v->v1),
                         0x00000000u, 0x3F800000u);
    }

    float w     = (v->rhw > 1e-6f) ? (1.0f / v->rhw) : 1.0f;
    float x_ndc = (v->sx * (2.0f / (float)priv->rt_width))  - 1.0f;
    float y_ndc = (v->sy * (2.0f / (float)priv->rt_height)) - 1.0f;
    float z_ndc = hx_d3d_clampf(v->sz, 0.0f, 1.0f);
    (void)nv11_emit4(NV10_3D_VERTEX_POS_4F_X,
                     nv11_f32_bits(x_ndc * w),
                     nv11_f32_bits(y_ndc * w),
                     nv11_f32_bits(z_ndc * w),
                     nv11_f32_bits(w));
}

static void HX_STDCALL nv11_be_draw_tri(HX_D3D7_DEVICE *dev,
                                        const HX_D3D7_SVERT *v0,
                                        const HX_D3D7_SVERT *v1,
                                        const HX_D3D7_SVERT *v2) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv || priv->faulted) return;
    if (priv->rt_dirty) {
        if (!nv11_resolve_rt(dev, priv)) return;
    }
    if (priv->state_dirty || dev->tex_dirty) {
        nv11_flush_state(dev, priv);
    }
    if (priv->in_prim_mode != NV10_3D_BEGIN_TRIANGLES) {
        nv11_close_batch(priv);
        (void)nv11_emit1(NV10_3D_VERTEX_BEGIN_END, NV10_3D_BEGIN_TRIANGLES);
        priv->in_prim_mode = NV10_3D_BEGIN_TRIANGLES;
    }
    nv11_emit_vertex(priv, v0);
    nv11_emit_vertex(priv, v1);
    nv11_emit_vertex(priv, v2);
    priv->tris_out++;
    if (priv->trace_h && priv->trace_h != NV11_INVALID_HANDLE && !priv->traced_first_draw) {
        priv->traced_first_draw = 1u;
        nv11_close_batch(priv);
        g_hx_d3d7_bridge.nv11_kickoff();
        g_hx_d3d7_bridge.nv11_sync();
        nv11_capture_pgraph_dbg(priv, "N06_FIRST_TRI_DBG");
    } else if (++priv->batch_tris >= 64u) {
        g_hx_d3d7_bridge.nv11_kickoff();
        priv->batch_tris = 0u;
    }
}

static void HX_STDCALL nv11_be_draw_line(HX_D3D7_DEVICE *dev,
                                         const HX_D3D7_SVERT *v0,
                                         const HX_D3D7_SVERT *v1) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv || priv->faulted) return;
    if (priv->state_dirty) nv11_flush_state(dev, priv);
    if (priv->in_prim_mode != NV10_3D_BEGIN_LINES) {
        nv11_close_batch(priv);
        (void)nv11_emit1(NV10_3D_VERTEX_BEGIN_END, NV10_3D_BEGIN_LINES);
        priv->in_prim_mode = NV10_3D_BEGIN_LINES;
    }
    nv11_emit_vertex(priv, v0);
    nv11_emit_vertex(priv, v1);
}

static void HX_STDCALL nv11_be_draw_point(HX_D3D7_DEVICE *dev,
                                          const HX_D3D7_SVERT *v0) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv || priv->faulted) return;
    if (priv->state_dirty) nv11_flush_state(dev, priv);
    if (priv->in_prim_mode != NV10_3D_BEGIN_POINTS) {
        nv11_close_batch(priv);
        (void)nv11_emit1(NV10_3D_VERTEX_BEGIN_END, NV10_3D_BEGIN_POINTS);
        priv->in_prim_mode = NV10_3D_BEGIN_POINTS;
    }
    nv11_emit_vertex(priv, v0);
}

static void HX_STDCALL nv11_be_on_state_dirty(HX_D3D7_DEVICE *dev) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (priv) {
        priv->state_dirty = 1u;
    }
}

static uint32_t HX_STDCALL nv11_be_get_info(HX_D3D7_DEVICE *dev, uint32_t info_id,
                                            void *buf, uint32_t size) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (info_id == HX_D3D7_DEVINFOID_NV11_HW && buf && size == sizeof(HX_D3D7_NV11_HWINFO)) {
        HX_D3D7_NV11_HWINFO info;
        uint32_t st[16];
        hx_d3d_memset(&info, 0u, sizeof(info));
        hx_d3d_memset(st, 0u, sizeof(st));
        g_hx_d3d7_bridge.nv11_get_stats(st);
        g_hx_d3d7_bridge.nv11_get_pgraph_debug(&priv->last_dbg);

        info.vendor_id    = priv->vendor_id;
        info.device_id    = priv->device_id;
        info.revision     = priv->revision;
        info.vram_bytes   = priv->vram_bytes;
        info.width        = priv->rt_width;
        info.height       = priv->rt_height;
        info.bpp          = priv->rt_bpp;
        info.z_bpp        = priv->z_bpp;
        info.rt_off       = priv->rt_off;
        info.z_off        = priv->z_off;
        info.fifo_dwords  = st[11]; /* g_stats.fifo_dwords */
        info.tris_out     = priv->tris_out;
        info.tex_uploads  = priv->tex_uploads;
        info.pgraph_intr  = priv->last_dbg.intr;
        info.trapped_addr = priv->last_dbg.trapped_addr;
        info.trapped_data = priv->last_dbg.trapped_data;
        hx_d3d_memcpy(buf, &info, sizeof(info));
        return HX_D3D_OK;
    }
    return HX_S_FALSE;
}

static void HX_STDCALL nv11_be_destroy(HX_D3D7_DEVICE *dev) {
    NV11_PRIV *priv = (NV11_PRIV *)dev->backend_priv;
    if (!priv) return;

    nv11_close_batch(priv);
    g_hx_d3d7_bridge.nv11_kickoff();
    g_hx_d3d7_bridge.nv11_sync();

    for (uint32_t i = 0u; i < NV11_TEX_CACHE_SLOTS; i++) {
        if (priv->tex_cache[i].valid && priv->tex_cache[i].vram_ptr) {
            g_hx_d3d7_bridge.nv11_vram_free(priv->tex_cache[i].vram_ptr);
        }
    }
    if (priv->z_ptr) {
        g_hx_d3d7_bridge.nv11_vram_free(priv->z_ptr);
        priv->z_ptr = HX_NULL;
    }
    nv11_capture_pgraph_dbg(priv, "N08_DESTROY");
    if (priv->trace_h) {
        CloseHandle(priv->trace_h);
        priv->trace_h = HX_NULL;
    }
    VirtualFree(priv, 0u, HX_MEM_RELEASE);
    dev->backend_priv = HX_NULL;
}

const HX_D3D7_BACKEND_OPS g_hx_d3d7_nv11_backend = {
    HX_D3D7_BACKEND_NV11,
    nv11_be_init,
    nv11_be_begin_scene,
    nv11_be_end_scene,
    nv11_be_clear,
    nv11_be_draw_tri,
    nv11_be_draw_line,
    nv11_be_draw_point,
    nv11_be_get_info,
    nv11_be_on_state_dirty,
    nv11_be_destroy
};
