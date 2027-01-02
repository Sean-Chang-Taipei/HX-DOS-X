#ifndef HX_D3D7_INTERNAL_H
#define HX_D3D7_INTERNAL_H

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/d3d7_abi.h"

/* ============================================================================
 * DKRNL32 Imports (Zero CRT / Zero libgcc)
 * ============================================================================ */
#define HX_MEM_COMMIT      0x00001000u
#define HX_MEM_RESERVE     0x00002000u
#define HX_MEM_RELEASE     0x00008000u
#define HX_PAGE_READWRITE  0x00000004u

extern void *   HX_STDCALL VirtualAlloc(void *addr, uint32_t size, uint32_t type, uint32_t prot);
extern HX_BOOL  HX_STDCALL VirtualFree(void *addr, uint32_t size, uint32_t type);
extern uint32_t HX_STDCALL GetEnvironmentVariableA(const char *name, char *buf, uint32_t sz);
extern HX_BOOL  HX_STDCALL SwitchToThread(void);

/* ============================================================================
 * Freestanding Memory & Math Helpers (Strict Zero-SSE2 / Zero libm)
 * ============================================================================ */
static inline void hx_d3d_memset(void *dst, uint8_t val, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0u; i < n; i++) d[i] = val;
}

static inline void hx_d3d_memcpy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0u; i < n; i++) d[i] = s[i];
}

static inline uint32_t hx_d3d_guid_eq(const hx_guid_t *a, const hx_guid_t *b) {
    const uint32_t *pa = (const uint32_t *)a;
    const uint32_t *pb = (const uint32_t *)b;
    return (pa[0] == pb[0] && pa[1] == pb[1] && pa[2] == pb[2] && pa[3] == pb[3]) ? 1u : 0u;
}

static inline float hx_d3d_fabsf(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    v.u &= 0x7FFFFFFFu;
    return v.f;
}

static inline float hx_d3d_clampf(float x, float lo, float hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static inline int32_t hx_d3d_clampi(int32_t x, int32_t lo, int32_t hi) {
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

static inline float hx_d3d_u32_to_f(uint32_t u) {
    union { uint32_t i; float f; } v;
    v.i = u;
    return v.f;
}

HX_NO_SSE static inline float hx_d3d_sqrtf_scalar(float x) {
    if (x <= 0.0f) return 0.0f;
    float r = x;
    __asm__ volatile("fsqrt" : "+t"(r));
    return r;
}

static inline float hx_d3d_sqrtf(float x) {
    return hx_d3d_sqrtf_scalar(x);
}

static inline float hx_d3d_powf_pos(float base, float exp) {
    if (base <= 0.0f || exp <= 0.0f) return 0.0f;
    if (base >= 1.0f) return 1.0f;
    uint32_t p = (uint32_t)(exp + 0.5f);
    if (p == 0u) return 1.0f;
    if (p > 128u) p = 128u;
    float acc = 1.0f;
    float cur = base;
    while (p != 0u) {
        if (p & 1u) acc *= cur;
        cur *= cur;
        p >>= 1;
    }
    return acc;
}

static inline uint32_t hx_d3d_pack_argb(float a, float r, float g, float b) {
    int32_t ia = (int32_t)(hx_d3d_clampf(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    int32_t ir = (int32_t)(hx_d3d_clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f);
    int32_t ig = (int32_t)(hx_d3d_clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f);
    int32_t ib = (int32_t)(hx_d3d_clampf(b, 0.0f, 1.0f) * 255.0f + 0.5f);
    return ((uint32_t)ia << 24) | ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
}

static inline uint32_t hx_d3d_fvf_stride(uint32_t fvf) {
    uint32_t sz = 0u;
    uint32_t pos = fvf & HX_D3DFVF_POSITION_MASK;
    if (pos == HX_D3DFVF_XYZ)         sz += 12u;
    else if (pos == HX_D3DFVF_XYZRHW) sz += 16u;
    if (fvf & HX_D3DFVF_NORMAL)       sz += 12u;
    if (fvf & HX_D3DFVF_RESERVED1)    sz += 4u;
    if (fvf & HX_D3DFVF_DIFFUSE)      sz += 4u;
    if (fvf & HX_D3DFVF_SPECULAR)     sz += 4u;
    uint32_t ntex = (fvf & HX_D3DFVF_TEXCOUNT_MASK) >> HX_D3DFVF_TEXCOUNT_SHIFT;
    sz += ntex * 8u;
    return sz;
}

/* ============================================================================
 * Internal Pipeline Vertex Structures
 * ============================================================================ */
#define HX_D3D7_MAX_LIGHTS     8u
#define HX_D3D7_MAX_STAGES     2u
#define HX_D3D7_MAX_MIPS       12u
#define HX_D3D7_MAX_CLIP_VERTS 16u
#define HX_D3D7_BATCH_VERTS    1024u
#define HX_D3D7_MAX_STATEBLOCKS 32u

typedef struct hx_d3d7_stateblock {
    uint32_t        used;
    uint32_t        rs_mask[5]; /* 5*32 = 160 >= HX_D3DRS_MAX */
    uint32_t        rs[HX_D3DRS_MAX];
    uint32_t        tss_mask[HX_D3D7_MAX_STAGES]; /* 32 >= HX_D3DTSS_MAX */
    uint32_t        tss[HX_D3D7_MAX_STAGES][HX_D3DTSS_MAX];
    uint32_t        tex_mask;
    HX_DDS7        *textures[HX_D3D7_MAX_STAGES];
    uint32_t        xform_mask; /* bit0=world, bit1=view, bit2=proj */
    HX_D3DMATRIX    mat_world;
    HX_D3DMATRIX    mat_view;
    HX_D3DMATRIX    mat_proj;
    uint32_t        has_vp;
    HX_D3DVIEWPORT7 vp;
    uint32_t        has_mat;
    HX_D3DMATERIAL7 material;
    uint32_t        light_mask;
    HX_D3DLIGHT7    lights[HX_D3D7_MAX_LIGHTS];
    uint32_t        light_en_mask;
    uint32_t        light_enabled[HX_D3D7_MAX_LIGHTS];
} HX_D3D7_STATEBLOCK;

/* Clip-space vertex emitted by T&L stage */
typedef struct hx_d3d7_cvert {
    float    cx, cy, cz, cw;     /* homogeneous clip-space position */
    float    r, g, b, a;         /* diffuse color [0..1] */
    float    sr, sg, sb, sa;     /* specular / fog factor in sa [0..1] */
    float    u0, v0;
    float    u1, v1;
    uint32_t clip_flags;
} HX_D3D7_CVERT;

/* Screen-space vertex ready for rasterization */
typedef struct hx_d3d7_svert {
    float sx, sy, sz, rhw;       /* viewport-mapped x,y,z and 1/w */
    float r, g, b, a;            /* diffuse color [0..1] */
    float sr, sg, sb;            /* specular color [0..1] */
    float fog;                   /* fog blend factor [0=full fog, 1=clear] */
    float u0, v0;
    float u1, v1;
} HX_D3D7_SVERT;

/* Locked mipmap level snapshot */
typedef struct hx_d3d7_mip_level {
    HX_DDS7  *surf;
    uint8_t  *bits;
    int32_t   pitch;
    uint32_t  width;
    uint32_t  height;
    uint32_t *s3tc_argb; /* decoded ARGB8888 buffer for SW/V2 or SWDXT */
} HX_D3D7_MIP_LEVEL;

/* Locked texture surface snapshot */
typedef struct hx_d3d7_tex_view {
    HX_DDS7  *surf;
    uint8_t  *bits;
    int32_t   pitch;
    uint32_t  width;
    uint32_t  height;
    uint32_t  bpp;
    uint32_t  rmask, gmask, bmask, amask;
    uint32_t  ck_enable;
    uint32_t  ck_low, ck_high;
    uint32_t  locked;
    uint32_t  pf_flags;
    uint32_t  fourcc;
    uint32_t  mip_count;
    HX_D3D7_MIP_LEVEL mips[HX_D3D7_MAX_MIPS];
} HX_D3D7_TEX_VIEW;

/* Locked render target / Z-buffer snapshot */
typedef struct hx_d3d7_rt_view {
    HX_DDS7  *rt_surf;
    uint8_t  *rt_bits;
    int32_t   rt_pitch;
    uint32_t  width;
    uint32_t  height;
    uint32_t  rt_bpp;
    uint32_t  rt_rmask, rt_gmask, rt_bmask;
    uint32_t  rt_locked;

    HX_DDS7  *zb_surf;
    uint8_t  *zb_bits;
    int32_t   zb_pitch;
    uint32_t  zb_bpp;
    uint32_t  zb_locked;
} HX_D3D7_RT_VIEW;

/* Forward declarations */
typedef struct hx_d3d7_obj    HX_D3D7_OBJ;
typedef struct hx_d3d7_device HX_D3D7_DEVICE;
typedef struct hx_d3d7_vb     HX_D3D7_VB;

/* Backend virtual table (SW-RGB Gold Ref, Phase 4B Voodoo2, Phase 4C NV11) */
typedef struct hx_d3d7_backend_ops {
    uint32_t backend_id;
    uint32_t (HX_STDCALL *init)(HX_D3D7_DEVICE *dev);
    uint32_t (HX_STDCALL *begin_scene)(HX_D3D7_DEVICE *dev);
    uint32_t (HX_STDCALL *end_scene)(HX_D3D7_DEVICE *dev);
    uint32_t (HX_STDCALL *clear)(HX_D3D7_DEVICE *dev, uint32_t count, const HX_D3DRECT *rects,
                                 uint32_t flags, HX_D3DCOLOR color, float z, uint32_t stencil);
    void     (HX_STDCALL *draw_tri)(HX_D3D7_DEVICE *dev,
                                    const HX_D3D7_SVERT *v0,
                                    const HX_D3D7_SVERT *v1,
                                    const HX_D3D7_SVERT *v2);
    void     (HX_STDCALL *draw_line)(HX_D3D7_DEVICE *dev,
                                     const HX_D3D7_SVERT *v0,
                                     const HX_D3D7_SVERT *v1);
    void     (HX_STDCALL *draw_point)(HX_D3D7_DEVICE *dev,
                                      const HX_D3D7_SVERT *v0);
    uint32_t (HX_STDCALL *get_info)(HX_D3D7_DEVICE *dev, uint32_t info_id, void *buf, uint32_t size);
    void     (HX_STDCALL *on_state_dirty)(HX_D3D7_DEVICE *dev);
    void     (HX_STDCALL *destroy)(HX_D3D7_DEVICE *dev);
} HX_D3D7_BACKEND_OPS;

struct hx_d3d7_obj {
    const HX_ID3D7_VTBL *lpVtbl;
    uint32_t             ref_count;
    void                *dd7;          /* parent IDirectDraw7 (weak ref to avoid cycle) */
    uint32_t             use_sse1;
    uint32_t             vb_created;
};

struct hx_d3d7_vb {
    const HX_ID3DVB7_VTBL  *lpVtbl;
    uint32_t                ref_count;
    HX_D3D7_OBJ            *d3d7;
    HX_D3DVERTEXBUFFERDESC  desc;
    uint32_t                stride;
    uint32_t                byte_size;
    uint8_t                *data;
    uint32_t                locked;
};

struct hx_d3d7_device {
    const HX_ID3DDEVICE7_VTBL *lpVtbl;
    uint32_t                   ref_count;
    HX_D3D7_OBJ               *d3d7;
    hx_guid_t                  dev_guid;
    const HX_D3D7_BACKEND_OPS *backend;
    void                      *backend_priv;

    HX_D3D7_RT_VIEW            rt;
    HX_D3DVIEWPORT7            vp;
    uint32_t                   in_scene;
    uint32_t                   use_sse1;

    /* Transforms */
    HX_D3DMATRIX               mat_world;
    HX_D3DMATRIX               mat_view;
    HX_D3DMATRIX               mat_proj;
    HX_D3DMATRIX               mat_wv;
    HX_D3DMATRIX               mat_wvp;
    uint32_t                   mat_dirty;

    /* Lighting & material */
    HX_D3DMATERIAL7            material;
    HX_D3DLIGHT7               lights[HX_D3D7_MAX_LIGHTS];
    uint32_t                   light_enabled[HX_D3D7_MAX_LIGHTS];

    /* Render & texture states */
    uint32_t                   rs[HX_D3DRS_MAX];
    uint32_t                   tss[HX_D3D7_MAX_STAGES][HX_D3DTSS_MAX];
    HX_DDS7                   *textures[HX_D3D7_MAX_STAGES];
    HX_D3D7_TEX_VIEW           tex_view[HX_D3D7_MAX_STAGES];
    uint32_t                   tex_dirty;

    /* Clip status & stats */
    HX_D3DCLIPSTATUS           clip_status;
    HX_D3D7_STATS              stats;

    /* Reusable scratch buffer (VirtualAlloc'd once per device) */
    HX_D3D7_CVERT             *cvert_buf;
    uint32_t                   cvert_cap;

    /* StateBlock table (lazily VirtualAlloc'd on first use) */
    HX_D3D7_STATEBLOCK        *stateblocks;
    uint32_t                   recording_sb; /* 0 = idle, 1..MAX_STATEBLOCKS */

    /* Persistent per-stage S3TC decode scratch buffers */
    uint32_t                  *s3tc_buf[HX_D3D7_MAX_STAGES];
    uint32_t                   s3tc_cap[HX_D3D7_MAX_STAGES]; /* bytes */
};

/* ============================================================================
 * Module Entry Points
 * ============================================================================ */
/* hx_d3d7_math.c */
uint32_t hx_d3d7_detect_sse1(void);
void     hx_d3d7_mat4_identity(HX_D3DMATRIX *m);
void     hx_d3d7_mat4_mul_sse1(HX_D3DMATRIX *out, const HX_D3DMATRIX *a, const HX_D3DMATRIX *b);
void     hx_d3d7_mat4_mul_scalar(HX_D3DMATRIX *out, const HX_D3DMATRIX *a, const HX_D3DMATRIX *b);
void     hx_d3d7_update_matrices(HX_D3D7_DEVICE *dev);
void     hx_d3d7_tnl_batch(HX_D3D7_DEVICE *dev,
                           uint32_t fvf,
                           const uint8_t *verts,
                           uint32_t stride,
                           const HX_D3DDRAWPRIMITIVESTRIDEDDATA *strided,
                           uint32_t start_vert,
                           uint32_t vert_count,
                           HX_D3D7_CVERT *out_cverts);
void     hx_d3d7_cvert_to_tlvert(const HX_D3D7_DEVICE *dev,
                                 const HX_D3D7_CVERT *cv,
                                 uint32_t out_fvf,
                                 uint8_t *out_ptr);

/* hx_d3d7_clip.c */
void hx_d3d7_draw_primitives(HX_D3D7_DEVICE *dev,
                             uint32_t prim_type,
                             const HX_D3D7_CVERT *cverts,
                             uint32_t vert_count,
                             const uint16_t *indices,
                             uint32_t idx_count,
                             uint32_t is_pretransformed);

/* hx_d3d7_com.c */
extern HX_DD7_D3D_BRIDGE g_hx_d3d7_bridge;

/* hx_d3d7_s3tc.c */
uint32_t hx_d3d7_is_s3tc_fourcc(uint32_t fourcc);
uint32_t hx_d3d7_s3tc_level_bytes(uint32_t fourcc, uint32_t w, uint32_t h);
void     hx_d3d7_decode_s3tc_argb8888(uint32_t fourcc, uint32_t w, uint32_t h,
                                      const uint8_t *src, uint32_t *dst);

/* hx_d3d7_sw.c */
extern const HX_D3D7_BACKEND_OPS g_hx_d3d7_sw_backend;

/* hx_d3d7_v2.c (Phase 4B: 3dfx Voodoo2 12MB SST-2 + ICS5342 HAL) */
uint32_t hx_d3d7_v2_is_present(void);
void     hx_d3d7_v2_fill_devdesc7(HX_D3DDEVICEDESC7 *d);
void     hx_d3d7_v2_emergency_shutdown(void);
extern const HX_D3D7_BACKEND_OPS g_hx_d3d7_v2_backend;

/* hx_d3d7_nv11.c (Phase 4C-1: NVIDIA GeForce2 MX NV11 Celsius 0x0096 HAL) */
uint32_t hx_d3d7_nv11_is_present(void);
uint32_t hx_d3d7_nv11_is_active(void);
void     hx_d3d7_nv11_fill_devdesc7(HX_D3DDEVICEDESC7 *d, uint32_t as_tnl);
extern const HX_D3D7_BACKEND_OPS g_hx_d3d7_nv11_backend;

#endif /* HX_D3D7_INTERNAL_H */
