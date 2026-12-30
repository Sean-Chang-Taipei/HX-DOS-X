#ifndef HXDOSX_DDRAW_BLT_H
#define HXDOSX_DDRAW_BLT_H

#include "types.h"

/* DirectDraw bit/flag constants shared between SURFACE.ASM and hx_ddraw_blt.c */
#define HX_DDBLT_COLORFILL        0x00000400u
#define HX_DDBLT_KEYDEST          0x00002000u
#define HX_DDBLT_KEYDESTOVERRIDE  0x00004000u
#define HX_DDBLT_KEYSRC           0x00008000u
#define HX_DDBLT_KEYSRCOVERRIDE   0x00010000u

#define HX_DDCKEY_DESTBLT         0x00000002u
#define HX_DDCKEY_DESTOVERLAY     0x00000004u
#define HX_DDCKEY_SRCBLT          0x00000008u
#define HX_DDCKEY_SRCOVERLAY      0x00000010u

#define HX_DDOVER_HIDE            0x00000200u
#define HX_DDOVER_KEYDEST         0x00000400u
#define HX_DDOVER_KEYDESTOVERRIDE 0x00000800u
#define HX_DDOVER_KEYSRC          0x00001000u
#define HX_DDOVER_KEYSRCOVERRIDE  0x00002000u
#define HX_DDOVER_SHOW            0x00004000u
#define HX_DDOVER_DDFX            0x00080000u

#define HX_FOURCC_YUY2            0x32595559u /* 'YUY2' */
#define HX_FOURCC_UYVY            0x59565955u /* 'UYVY' */
#define HX_FOURCC_YV12            0x32315659u /* 'YV12' */
#define HX_FOURCC_I420            0x30323449u /* 'I420' */

#define HX_DDSCAPS_OVERLAY        0x00000080u
#define HX_DDSCAPS_PRIMARYSURFACE 0x00000200u
#define HX_DDSCAPS_VIDEOMEMORY    0x00004000u

#define HX_DD_OK                  0x00000000u
#define HX_DDERR_GENERIC          0x80004005u
#define HX_DDERR_INVALIDPARAMS    0x80070057u
#define HX_DDERR_UNSUPPORTED      0x80004001u

typedef struct hx_dd_rect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} HX_DD_RECT;

_Static_assert(sizeof(HX_DD_RECT) == 16, "HX_DD_RECT must be 16 bytes");

typedef struct hx_dd_surface_info {
    void    *lpSurface;     /* +0  */
    uint32_t lPitch;        /* +4  */
    uint32_t dwWidth;       /* +8  */
    uint32_t dwHeight;      /* +12 */
    uint32_t dwBpp;         /* +16 */
    uint32_t dwRBitMask;    /* +20 */
    uint32_t dwGBitMask;    /* +24 */
    uint32_t dwBBitMask;    /* +28 */
    uint32_t dwCaps;        /* +32 */
    uint32_t dwSrcCkLow;    /* +36 */
    uint32_t dwSrcCkHigh;   /* +40 */
    uint32_t dwDstCkLow;    /* +44 */
    uint32_t dwDstCkHigh;   /* +48 */
    uint32_t dwCkFlags;     /* +52 */
    uint32_t dwFourCC;      /* +56 */
} HX_DD_SURFACE_INFO;

_Static_assert(sizeof(HX_DD_SURFACE_INFO) == 60, "HX_DD_SURFACE_INFO must be 60 bytes");

typedef struct hx_dd_blt_params {
    const HX_DD_SURFACE_INFO *dst;            /* +0  */
    const HX_DD_SURFACE_INFO *src;            /* +4  */
    const HX_DD_RECT         *dstRect;        /* +8  */
    const HX_DD_RECT         *srcRect;        /* +12 */
    uint32_t                  dwFlags;        /* +16 */
    uint32_t                  dwFillColor;    /* +20 */
    uint32_t                  dwOvrSrcCkLow;  /* +24 */
    uint32_t                  dwOvrSrcCkHigh; /* +28 */
    uint32_t                  dwOvrDstCkLow;  /* +32 */
    uint32_t                  dwOvrDstCkHigh; /* +36 */
    const HX_DD_RECT         *clipRects;      /* +40 */
    uint32_t                  clipCount;      /* +44 */
} HX_DD_BLT_PARAMS;

_Static_assert(sizeof(HX_DD_BLT_PARAMS) == 48, "HX_DD_BLT_PARAMS must be 48 bytes");

void     HX_STDCALL hx_ddraw_blt_init(void);
uint32_t HX_STDCALL hx_ddraw_sse1_enabled(void);
uint32_t HX_STDCALL hx_ddraw_blt_exec(const HX_DD_BLT_PARAMS *params);
uint32_t HX_STDCALL hx_ddraw_get_device_id(void *lpDDID, uint32_t dwFlags);

#endif /* HXDOSX_DDRAW_BLT_H */
