#ifndef HXDOSX_D3D7_ABI_H
#define HXDOSX_D3D7_ABI_H

/*
 * HX-DOS-X Milestone 4: Freestanding Direct3D 7 & DirectDraw 7 ABI Header
 *
 * Strictly zero CRT / zero Windows SDK dependency (uses only hxdosx/types.h
 * and hxdosx/ddraw_blt.h). All COM vtables and struct layouts match Win32
 * DirectX 7 (d3d.h / d3dtypes.h / d3dcaps.h / ddraw.h) bit-for-bit on x86.
 */

#include "types.h"
#include "ddraw_blt.h"

/* ============================================================================
 * Standard COM / DirectDraw7 / Direct3D7 HRESULT Codes
 * ============================================================================ */
#define HX_S_OK                          0x00000000u
#define HX_D3D_OK                        0x00000000u
#define HX_DD_OK                         0x00000000u
#define HX_S_FALSE                       0x00000001u
#define HX_E_FAIL                        0x80004005u
#define HX_E_NOINTERFACE                 0x80004002u
#define HX_E_INVALIDARG                  0x80070057u
#define HX_E_OUTOFMEMORY                 0x8007000Eu
#define HX_E_NOTIMPL                     0x80004001u

#define HX_MAKE_DDHRESULT(code)          (0x88760000u | (uint32_t)(code))
#define HX_D3DERR_INVALID_DEVICE         HX_MAKE_DDHRESULT(705u)
#define HX_D3DERR_INITFAILED             HX_MAKE_DDHRESULT(706u)
#define HX_D3DERR_INVALIDPRIMITIVETYPE   HX_MAKE_DDHRESULT(736u)
#define HX_D3DERR_INVALIDVERTEXTYPE      HX_MAKE_DDHRESULT(737u)
#define HX_D3DERR_SCENE_IN_SCENE         HX_MAKE_DDHRESULT(760u)
#define HX_D3DERR_SCENE_NOT_IN_SCENE     HX_MAKE_DDHRESULT(761u)
#define HX_D3DERR_INVALIDVERTEXFORMAT    HX_MAKE_DDHRESULT(2048u)
#define HX_D3DERR_VBUF_CREATE_FAILED     HX_MAKE_DDHRESULT(2061u)
#define HX_D3DERR_VERTEXBUFFERLOCKED     HX_MAKE_DDHRESULT(2062u)
#ifndef HX_DDERR_GENERIC
#define HX_DDERR_GENERIC                 HX_E_FAIL
#endif
#ifndef HX_DDERR_INVALIDPARAMS
#define HX_DDERR_INVALIDPARAMS           HX_E_INVALIDARG
#endif
#ifndef HX_DDERR_UNSUPPORTED
#define HX_DDERR_UNSUPPORTED             0x80004001u
#endif
#define HX_DDERR_NOTFOUND                HX_MAKE_DDHRESULT(255u)

#define HX_D3DENUMRET_CANCEL             0u
#define HX_D3DENUMRET_OK                 1u

/* ============================================================================
 * DX7 GUIDs (verified against ddraw.h & d3d.h; hx_guid_t comes from types.h)
 * ============================================================================ */
static const hx_guid_t HX_IID_IUnknown = {
    0x00000000u, 0x0000u, 0x0000u, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}
};
static const hx_guid_t HX_IID_IDirectDraw7 = {
    0x15E65EC0u, 0x3B9Cu, 0x11D2u, {0xB9,0x2F,0x00,0x60,0x97,0x97,0xEA,0x5B}
};
static const hx_guid_t HX_IID_IDirect3D7 = {
    0xF5049E77u, 0x4861u, 0x11D2u, {0xA4,0x07,0x00,0xA0,0xC9,0x06,0x29,0xA8}
};
static const hx_guid_t HX_IID_IDirect3DDevice7 = {
    0xF5049E79u, 0x4861u, 0x11D2u, {0xA4,0x07,0x00,0xA0,0xC9,0x06,0x29,0xA8}
};
static const hx_guid_t HX_IID_IDirect3DVertexBuffer7 = {
    0xF5049E7Du, 0x4861u, 0x11D2u, {0xA4,0x07,0x00,0xA0,0xC9,0x06,0x29,0xA8}
};
static const hx_guid_t HX_IID_IDirect3DRGBDevice = {
    0xA4665C60u, 0x2673u, 0x11CFu, {0xA3,0x1A,0x00,0xAA,0x00,0xB9,0x33,0x56}
};
static const hx_guid_t HX_IID_IDirect3DHALDevice = {
    0x84E63DE0u, 0x46AAu, 0x11CFu, {0x81,0x6F,0x00,0x00,0xC0,0x20,0x15,0x6E}
};
static const hx_guid_t HX_IID_IDirect3DTnLHalDevice = {
    0xF5049E78u, 0x4861u, 0x11D2u, {0xA4,0x07,0x00,0xA0,0xC9,0x06,0x29,0xA8}
};
static const hx_guid_t HX_IID_IDirect3DRefDevice = {
    0x50936643u, 0x13E9u, 0x11D1u, {0x89,0xAA,0x00,0xA0,0xC9,0x05,0x41,0x29}
};

/* ============================================================================
 * DirectDraw7 Surface Flags & Structs (exact 124-byte DDSURFACEDESC2)
 * ============================================================================ */
#define HX_DDSD_CAPS               0x00000001u
#define HX_DDSD_HEIGHT             0x00000002u
#define HX_DDSD_WIDTH              0x00000004u
#define HX_DDSD_PITCH              0x00000008u
#define HX_DDSD_BACKBUFFERCOUNT    0x00000020u
#define HX_DDSD_ZBUFFERBITDEPTH    0x00000040u
#define HX_DDSD_PIXELFORMAT        0x00001000u
#define HX_DDSD_MIPMAPCOUNT        0x00020000u
#define HX_DDSD_LINEARSIZE         0x00080000u
#define HX_DDSD_TEXTURESTAGE       0x00100000u

#define HX_DDSCAPS_ALPHA           0x00000002u
#define HX_DDSCAPS_BACKBUFFER      0x00000004u
#define HX_DDSCAPS_COMPLEX         0x00000008u
#define HX_DDSCAPS_FLIP            0x00000010u
#define HX_DDSCAPS_FRONTBUFFER     0x00000020u
#define HX_DDSCAPS_OFFSCREENPLAIN  0x00000040u
#define HX_DDSCAPS_OVERLAY         0x00000080u
#define HX_DDSCAPS_PRIMARYSURFACE  0x00000200u
#define HX_DDSCAPS_SYSTEMMEMORY    0x00000800u
#define HX_DDSCAPS_TEXTURE         0x00001000u
#define HX_DDSCAPS_3DDEVICE        0x00002000u
#define HX_DDSCAPS_VIDEOMEMORY     0x00004000u
#define HX_DDSCAPS_ZBUFFER         0x00020000u
#define HX_DDSCAPS_MIPMAP          0x00400000u
#define HX_DDSCAPS_LOCALVIDMEM     0x10000000u

#define HX_DDPF_ALPHAPIXELS        0x00000001u
#define HX_DDPF_FOURCC             0x00000004u
#define HX_FOURCC_DXT1             0x31545844u
#define HX_FOURCC_DXT3             0x33545844u
#define HX_FOURCC_DXT5             0x35545844u
#define HX_DDPF_PALETTEINDEXED8    0x00000020u
#define HX_DDPF_RGB                0x00000040u
#define HX_DDPF_ZBUFFER            0x00000400u
#define HX_DDPF_STENCILBUFFER      0x00004000u

#define HX_DDBD_8                  0x00000800u
#define HX_DDBD_16                 0x00000400u
#define HX_DDBD_24                 0x00000200u
#define HX_DDBD_32                 0x00000100u

#define HX_DDSCL_FULLSCREEN        0x00000001u
#define HX_DDSCL_NORMAL            0x00000008u
#define HX_DDSCL_EXCLUSIVE         0x00000010u
#define HX_DDFLIP_WAIT             0x00000001u
#define HX_DDFLIP_NOVSYNC          0x00000008u
#define HX_DDLOCK_WAIT             0x00000001u

typedef struct hx_ddcolorkey {
    uint32_t dwColorSpaceLowValue;
    uint32_t dwColorSpaceHighValue;
} HX_DDCOLORKEY;

typedef struct hx_ddpixelformat {
    uint32_t dwSize;
    uint32_t dwFlags;
    uint32_t dwFourCC;
    uint32_t dwRGBBitCount;     /* alias: dwZBufferBitDepth */
    uint32_t dwRBitMask;        /* alias: dwStencilBitDepth */
    uint32_t dwGBitMask;        /* alias: dwZBitMask */
    uint32_t dwBBitMask;        /* alias: dwStencilZMask */
    uint32_t dwRGBAlphaBitMask; /* alias: dwRGBZBitMask */
} HX_DDPIXELFORMAT;
_Static_assert(sizeof(HX_DDPIXELFORMAT) == 32, "HX_DDPIXELFORMAT must be 32 bytes");

typedef struct hx_ddscaps2 {
    uint32_t dwCaps;
    uint32_t dwCaps2;
    uint32_t dwCaps3;
    uint32_t dwCaps4;
} HX_DDSCAPS2;
_Static_assert(sizeof(HX_DDSCAPS2) == 16, "HX_DDSCAPS2 must be 16 bytes");

typedef struct hx_ddsurfacedesc2 {
    uint32_t         dwSize;            /* +0x00 */
    uint32_t         dwFlags;           /* +0x04 */
    uint32_t         dwHeight;          /* +0x08 */
    uint32_t         dwWidth;           /* +0x0C */
    int32_t          lPitch;            /* +0x10 */
    uint32_t         dwBackBufferCount; /* +0x14 */
    uint32_t         dwMipMapCount;     /* +0x18 (alias: dwRefreshRate) */
    uint32_t         dwAlphaBitDepth;   /* +0x1C */
    uint32_t         dwReserved;        /* +0x20 */
    void            *lpSurface;         /* +0x24 */
    HX_DDCOLORKEY    ddckCKDestOverlay; /* +0x28 */
    HX_DDCOLORKEY    ddckCKDestBlt;     /* +0x30 */
    HX_DDCOLORKEY    ddckCKSrcOverlay;  /* +0x38 */
    HX_DDCOLORKEY    ddckCKSrcBlt;      /* +0x40 */
    HX_DDPIXELFORMAT ddpfPixelFormat;   /* +0x48 */
    HX_DDSCAPS2      ddsCaps;           /* +0x68 */
    uint32_t         dwTextureStage;    /* +0x78 */
} HX_DDSURFACEDESC2;
_Static_assert(sizeof(HX_DDSURFACEDESC2) == 124, "HX_DDSURFACEDESC2 must be 124 bytes");

/* ============================================================================
 * Direct3D 7 Constants & Enumerations
 * ============================================================================ */
#define HX_D3DCLEAR_TARGET   0x00000001u
#define HX_D3DCLEAR_ZBUFFER  0x00000002u
#define HX_D3DCLEAR_STENCIL  0x00000004u

/* Primitive types */
#define HX_D3DPT_POINTLIST     1u
#define HX_D3DPT_LINELIST      2u
#define HX_D3DPT_LINESTRIP     3u
#define HX_D3DPT_TRIANGLELIST  4u
#define HX_D3DPT_TRIANGLESTRIP 5u
#define HX_D3DPT_TRIANGLEFAN   6u

/* Transform states */
#define HX_D3DTS_WORLD         1u
#define HX_D3DTS_VIEW          2u
#define HX_D3DTS_PROJECTION    3u
#define HX_D3DTS_TEXTURE0      16u
#define HX_D3DTS_TEXTURE1      17u

/* Light types */
#define HX_D3DLIGHT_POINT       1u
#define HX_D3DLIGHT_SPOT        2u
#define HX_D3DLIGHT_DIRECTIONAL 3u

/* Render states */
#define HX_D3DRS_TEXTUREHANDLE        1u
#define HX_D3DRS_ANTIALIAS            2u
#define HX_D3DRS_TEXTUREADDRESS       3u
#define HX_D3DRS_TEXTUREPERSPECTIVE   4u
#define HX_D3DRS_ZENABLE              7u
#define HX_D3DRS_FILLMODE             8u
#define HX_D3DRS_SHADEMODE            9u
#define HX_D3DRS_ZWRITEENABLE         14u
#define HX_D3DRS_ALPHATESTENABLE      15u
#define HX_D3DRS_LASTPIXEL            16u
#define HX_D3DRS_SRCBLEND             19u
#define HX_D3DRS_DESTBLEND            20u
#define HX_D3DRS_CULLMODE             22u
#define HX_D3DRS_ZFUNC                23u
#define HX_D3DRS_ALPHAREF             24u
#define HX_D3DRS_ALPHAFUNC            25u
#define HX_D3DRS_DITHERENABLE         26u
#define HX_D3DRS_ALPHABLENDENABLE     27u
#define HX_D3DRS_FOGENABLE            28u
#define HX_D3DRS_SPECULARENABLE       29u
#define HX_D3DRS_FOGCOLOR             34u
#define HX_D3DRS_FOGTABLEMODE         35u
#define HX_D3DRS_FOGSTART             36u
#define HX_D3DRS_FOGEND               37u
#define HX_D3DRS_FOGDENSITY           38u
#define HX_D3DRS_COLORKEYENABLE       41u
#define HX_D3DRS_TEXTUREADDRESSU      44u
#define HX_D3DRS_TEXTUREADDRESSV      45u
#define HX_D3DRS_ZBIAS                47u
#define HX_D3DRS_RANGEFOGENABLE       48u
#define HX_D3DRS_STENCILENABLE        52u
#define HX_D3DRS_STENCILFAIL          53u
#define HX_D3DRS_STENCILZFAIL         54u
#define HX_D3DRS_STENCILPASS          55u
#define HX_D3DRS_STENCILFUNC          56u
#define HX_D3DRS_STENCILREF           57u
#define HX_D3DRS_STENCILMASK          58u
#define HX_D3DRS_STENCILWRITEMASK     59u
#define HX_D3DRS_TEXTUREFACTOR        60u
#define HX_D3DRS_CLIPPING             136u
#define HX_D3DRS_LIGHTING             137u
#define HX_D3DRS_AMBIENT              139u
#define HX_D3DRS_FOGVERTEXMODE        140u
#define HX_D3DRS_COLORVERTEX          141u
#define HX_D3DRS_LOCALVIEWER          142u
#define HX_D3DRS_NORMALIZENORMALS     143u
#define HX_D3DRS_COLORKEYBLENDENABLE  144u
#define HX_D3DRS_DIFFUSEMATERIALSOURCE   145u
#define HX_D3DRS_SPECULARMATERIALSOURCE  146u
#define HX_D3DRS_AMBIENTMATERIALSOURCE   147u
#define HX_D3DRS_EMISSIVEMATERIALSOURCE  148u
#define HX_D3DRS_CLIPPLANEENABLE      152u
#define HX_D3DRS_MAX                  160u

/* Shade / fill / cull / Z / blend / compare / fog / address */
#define HX_D3DSHADE_FLAT          1u
#define HX_D3DSHADE_GOURAUD       2u
#define HX_D3DFILL_POINT          1u
#define HX_D3DFILL_WIREFRAME      2u
#define HX_D3DFILL_SOLID          3u
#define HX_D3DCULL_NONE           1u
#define HX_D3DCULL_CW             2u
#define HX_D3DCULL_CCW            3u
#define HX_D3DZB_FALSE            0u
#define HX_D3DZB_TRUE             1u
#define HX_D3DZB_USEW             2u

#define HX_D3DCMP_NEVER           1u
#define HX_D3DCMP_LESS            2u
#define HX_D3DCMP_EQUAL           3u
#define HX_D3DCMP_LESSEQUAL       4u
#define HX_D3DCMP_GREATER         5u
#define HX_D3DCMP_NOTEQUAL        6u
#define HX_D3DCMP_GREATEREQUAL    7u
#define HX_D3DCMP_ALWAYS          8u

#define HX_D3DSTENCILOP_KEEP      1u
#define HX_D3DSTENCILOP_ZERO      2u
#define HX_D3DSTENCILOP_REPLACE   3u
#define HX_D3DSTENCILOP_INCRSAT   4u
#define HX_D3DSTENCILOP_DECRSAT   5u
#define HX_D3DSTENCILOP_INVERT    6u
#define HX_D3DSTENCILOP_INCR      7u
#define HX_D3DSTENCILOP_DECR      8u

#define HX_D3DSTENCILCAPS_KEEP    0x00000001u
#define HX_D3DSTENCILCAPS_ZERO    0x00000002u
#define HX_D3DSTENCILCAPS_REPLACE 0x00000004u
#define HX_D3DSTENCILCAPS_INCRSAT 0x00000008u
#define HX_D3DSTENCILCAPS_DECRSAT 0x00000010u
#define HX_D3DSTENCILCAPS_INVERT  0x00000020u
#define HX_D3DSTENCILCAPS_INCR    0x00000040u
#define HX_D3DSTENCILCAPS_DECR    0x00000080u
#define HX_D3DSTENCILCAPS_ALL     0x000000FFu

#define HX_D3DSBT_ALL             1u
#define HX_D3DSBT_PIXELSTATE      2u
#define HX_D3DSBT_VERTEXSTATE     3u

#define HX_D3DBLEND_ZERO          1u
#define HX_D3DBLEND_ONE           2u
#define HX_D3DBLEND_SRCCOLOR      3u
#define HX_D3DBLEND_INVSRCCOLOR   4u
#define HX_D3DBLEND_SRCALPHA      5u
#define HX_D3DBLEND_INVSRCALPHA   6u
#define HX_D3DBLEND_DESTALPHA     7u
#define HX_D3DBLEND_INVDESTALPHA  8u
#define HX_D3DBLEND_DESTCOLOR     9u
#define HX_D3DBLEND_INVDESTCOLOR  10u
#define HX_D3DBLEND_SRCALPHASAT   11u

#define HX_D3DTADDRESS_WRAP       1u
#define HX_D3DTADDRESS_MIRROR     2u
#define HX_D3DTADDRESS_CLAMP      3u
#define HX_D3DTADDRESS_BORDER     4u

#define HX_D3DTFG_POINT           1u
#define HX_D3DTFG_LINEAR          2u
#define HX_D3DTFN_POINT           1u
#define HX_D3DTFN_LINEAR          2u
#define HX_D3DTFP_NONE            1u
#define HX_D3DTFP_POINT           2u
#define HX_D3DTFP_LINEAR          3u

#define HX_D3DFOG_NONE            0u
#define HX_D3DFOG_EXP             1u
#define HX_D3DFOG_EXP2            2u
#define HX_D3DFOG_LINEAR          3u

/* Material color sources */
#define HX_D3DMCS_MATERIAL        0u
#define HX_D3DMCS_COLOR1          1u
#define HX_D3DMCS_COLOR2          2u

/* Texture stage states & ops */
#define HX_D3DTSS_COLOROP         1u
#define HX_D3DTSS_COLORARG1       2u
#define HX_D3DTSS_COLORARG2       3u
#define HX_D3DTSS_ALPHAOP         4u
#define HX_D3DTSS_ALPHAARG1       5u
#define HX_D3DTSS_ALPHAARG2       6u
#define HX_D3DTSS_TEXCOORDINDEX   11u
#define HX_D3DTSS_ADDRESS         12u
#define HX_D3DTSS_ADDRESSU        13u
#define HX_D3DTSS_ADDRESSV        14u
#define HX_D3DTSS_BORDERCOLOR     15u
#define HX_D3DTSS_MAGFILTER       16u
#define HX_D3DTSS_MINFILTER       17u
#define HX_D3DTSS_MIPFILTER       18u
#define HX_D3DTSS_MIPMAPLODBIAS   19u
#define HX_D3DTSS_MAXMIPLEVEL     20u
#define HX_D3DTSS_MAXANISOTROPY   21u
#define HX_D3DTSS_TEXTURETRANSFORMFLAGS 24u
#define HX_D3DTSS_MAX             28u

#define HX_D3DTOP_DISABLE                 1u
#define HX_D3DTOP_SELECTARG1              2u
#define HX_D3DTOP_SELECTARG2              3u
#define HX_D3DTOP_MODULATE                4u
#define HX_D3DTOP_MODULATE2X              5u
#define HX_D3DTOP_MODULATE4X              6u
#define HX_D3DTOP_ADD                     7u
#define HX_D3DTOP_ADDSIGNED               8u
#define HX_D3DTOP_SUBTRACT                10u
#define HX_D3DTOP_BLENDDIFFUSEALPHA       12u
#define HX_D3DTOP_BLENDTEXTUREALPHA       13u
#define HX_D3DTOP_BLENDFACTORALPHA        14u
#define HX_D3DTOP_BLENDCURRENTALPHA       16u

#define HX_D3DTA_SELECTMASK       0x0Fu
#define HX_D3DTA_DIFFUSE          0x00u
#define HX_D3DTA_CURRENT          0x01u
#define HX_D3DTA_TEXTURE          0x02u
#define HX_D3DTA_TFACTOR          0x03u
#define HX_D3DTA_SPECULAR         0x04u
#define HX_D3DTA_COMPLEMENT       0x10u
#define HX_D3DTA_ALPHAREPLICATE   0x20u

/* Flexible Vertex Formats (FVF) */
#define HX_D3DFVF_POSITION_MASK   0x00Eu
#define HX_D3DFVF_XYZ             0x002u
#define HX_D3DFVF_XYZRHW          0x004u
#define HX_D3DFVF_NORMAL          0x010u
#define HX_D3DFVF_RESERVED1       0x020u
#define HX_D3DFVF_DIFFUSE         0x040u
#define HX_D3DFVF_SPECULAR        0x080u
#define HX_D3DFVF_TEXCOUNT_MASK   0xF00u
#define HX_D3DFVF_TEXCOUNT_SHIFT  8u
#define HX_D3DFVF_TEX0            0x000u
#define HX_D3DFVF_TEX1            0x100u
#define HX_D3DFVF_TEX2            0x200u
#define HX_D3DFVF_VERTEX          (HX_D3DFVF_XYZ | HX_D3DFVF_NORMAL | HX_D3DFVF_TEX1)
#define HX_D3DFVF_LVERTEX         (HX_D3DFVF_XYZ | HX_D3DFVF_RESERVED1 | HX_D3DFVF_DIFFUSE | HX_D3DFVF_SPECULAR | HX_D3DFVF_TEX1)
#define HX_D3DFVF_TLVERTEX        (HX_D3DFVF_XYZRHW | HX_D3DFVF_DIFFUSE | HX_D3DFVF_SPECULAR | HX_D3DFVF_TEX1)

/* Vertex buffer / ProcessVertices flags */
#define HX_D3DVBCAPS_SYSTEMMEMORY 0x00000800u
#define HX_D3DVBCAPS_WRITEONLY    0x00010000u
#define HX_D3DVBCAPS_DONOTCLIP    0x00000001u
#define HX_D3DVOP_TRANSFORM       (1u << 0)
#define HX_D3DVOP_CLIP            (1u << 2)
#define HX_D3DVOP_EXTENTS         (1u << 3)
#define HX_D3DVOP_LIGHT           (1u << 10)
#define HX_D3DPV_DONOTCOPYDATA    (1u << 0)

/* Device caps flags */
#define HX_D3DDEVCAPS_FLOATTLVERTEX           0x00000001u
#define HX_D3DDEVCAPS_EXECUTESYSTEMMEMORY     0x00000010u
#define HX_D3DDEVCAPS_EXECUTEVIDEOMEMORY      0x00000020u
#define HX_D3DDEVCAPS_TLVERTEXSYSTEMMEMORY    0x00000040u
#define HX_D3DDEVCAPS_TLVERTEXVIDEOMEMORY     0x00000080u
#define HX_D3DDEVCAPS_TEXTURESYSTEMMEMORY     0x00000100u
#define HX_D3DDEVCAPS_TEXTUREVIDEOMEMORY      0x00000200u
#define HX_D3DDEVCAPS_DRAWPRIMTLVERTEX        0x00000400u
#define HX_D3DDEVCAPS_CANRENDERAFTERFLIP      0x00000800u
#define HX_D3DDEVCAPS_DRAWPRIMITIVES2         0x00002000u
#define HX_D3DDEVCAPS_DRAWPRIMITIVES2EX       0x00008000u
#define HX_D3DDEVCAPS_HWTRANSFORMANDLIGHT     0x00010000u
#define HX_D3DDEVCAPS_HWRASTERIZATION         0x00080000u

#define HX_D3DPMISCCAPS_MASKZ                 0x00000002u
#define HX_D3DPMISCCAPS_CULLNONE              0x00000010u
#define HX_D3DPMISCCAPS_CULLCW                0x00000020u
#define HX_D3DPMISCCAPS_CULLCCW               0x00000040u

#define HX_D3DPRASTERCAPS_DITHER              0x00000001u
#define HX_D3DPRASTERCAPS_ZTEST               0x00000010u
#define HX_D3DPRASTERCAPS_SUBPIXEL            0x00000020u
#define HX_D3DPRASTERCAPS_FOGVERTEX           0x00000080u
#define HX_D3DPRASTERCAPS_MIPMAPLODBIAS       0x00002000u
#define HX_D3DPRASTERCAPS_WBUFFER             0x00040000u

#define HX_D3DPCMPCAPS_ALL                    0x000000FFu
#define HX_D3DPBLENDCAPS_ALL                  0x000007FFu
#define HX_D3DPSHADECAPS_COLORGOURAUDRGB      0x00000008u
#define HX_D3DPSHADECAPS_ALPHAFLATBLEND       0x00001000u
#define HX_D3DPSHADECAPS_ALPHAGOURAUDBLEND    0x00004000u
#define HX_D3DPSHADECAPS_FOGGOURAUD           0x00080000u
#define HX_D3DPTEXTURECAPS_PERSPECTIVE        0x00000001u
#define HX_D3DPTEXTURECAPS_POW2               0x00000002u
#define HX_D3DPTEXTURECAPS_ALPHA              0x00000004u
#define HX_D3DPTEXTURECAPS_TRANSPARENCY       0x00000008u
#define HX_D3DPTEXTURECAPS_ALPHAPALETTE       0x00000080u
#define HX_D3DPTEXTURECAPS_MIPMAP             0x00004000u
#define HX_D3DPTFILTERCAPS_NEAREST            0x00000001u
#define HX_D3DPTFILTERCAPS_LINEAR             0x00000002u
#define HX_D3DPTFILTERCAPS_MINFPOINT          0x00000100u
#define HX_D3DPTFILTERCAPS_MINFLINEAR         0x00000200u
#define HX_D3DPTFILTERCAPS_MIPFPOINT          0x00010000u
#define HX_D3DPTFILTERCAPS_MIPFLINEAR         0x00020000u
#define HX_D3DPTFILTERCAPS_MAGFPOINT          0x01000000u
#define HX_D3DPTFILTERCAPS_MAGFLINEAR         0x02000000u
#define HX_D3DPTBLENDCAPS_DECAL               0x00000001u
#define HX_D3DPTBLENDCAPS_MODULATE            0x00000002u
#define HX_D3DPTBLENDCAPS_MODULATEALPHA       0x00000008u
#define HX_D3DPTBLENDCAPS_COPY                0x00000040u
#define HX_D3DPTBLENDCAPS_ADD                 0x00000080u
#define HX_D3DPTADDRESSCAPS_WRAP              0x00000001u
#define HX_D3DPTADDRESSCAPS_MIRROR            0x00000002u
#define HX_D3DPTADDRESSCAPS_CLAMP             0x00000004u
#define HX_D3DPTADDRESSCAPS_INDEPENDENTUV     0x00000010u
#define HX_D3DTEXOPCAPS_SELECTARG1            0x00000002u
#define HX_D3DTEXOPCAPS_SELECTARG2            0x00000004u
#define HX_D3DTEXOPCAPS_MODULATE              0x00000008u
#define HX_D3DTEXOPCAPS_MODULATE2X            0x00000010u
#define HX_D3DTEXOPCAPS_ADD                   0x00000040u
#define HX_D3DTEXOPCAPS_ADDSIGNED             0x00000080u
#define HX_D3DTEXOPCAPS_BLENDDIFFUSEALPHA     0x00000800u
#define HX_D3DTEXOPCAPS_BLENDTEXTUREALPHA     0x00001000u
#define HX_D3DTEXOPCAPS_BLENDFACTORALPHA      0x00002000u
#define HX_D3DTEXOPCAPS_BLENDCURRENTALPHA     0x00008000u
#define HX_D3DVTXPCAPS_TEXGEN                 0x00000001u
#define HX_D3DVTXPCAPS_MATERIALSOURCE7        0x00000002u
#define HX_D3DVTXPCAPS_DIRECTIONALLIGHTS      0x00000008u
#define HX_D3DVTXPCAPS_POSITIONALLIGHTS       0x00000010u
#define HX_D3DVTXPCAPS_LOCALVIEWER            0x00000020u

/* ============================================================================
 * Direct3D 7 Structures (verified against d3dtypes.h / d3dcaps.h)
 * ============================================================================ */
typedef uint32_t HX_D3DCOLOR;
typedef float    HX_D3DVALUE;

typedef struct hx_d3dvector {
    float x, y, z;
} HX_D3DVECTOR;
_Static_assert(sizeof(HX_D3DVECTOR) == 12, "HX_D3DVECTOR must be 12 bytes");

typedef struct hx_d3dcolorvalue {
    float r, g, b, a;
} HX_D3DCOLORVALUE;
_Static_assert(sizeof(HX_D3DCOLORVALUE) == 16, "HX_D3DCOLORVALUE must be 16 bytes");

typedef struct hx_d3dmatrix {
    float _11, _12, _13, _14;
    float _21, _22, _23, _24;
    float _31, _32, _33, _34;
    float _41, _42, _43, _44;
} HX_D3DMATRIX;
_Static_assert(sizeof(HX_D3DMATRIX) == 64, "HX_D3DMATRIX must be 64 bytes");

typedef struct hx_d3drect {
    int32_t x1, y1, x2, y2;
} HX_D3DRECT;
_Static_assert(sizeof(HX_D3DRECT) == 16, "HX_D3DRECT must be 16 bytes");

typedef struct hx_d3dviewport7 {
    uint32_t dwX;
    uint32_t dwY;
    uint32_t dwWidth;
    uint32_t dwHeight;
    float    dvMinZ;
    float    dvMaxZ;
} HX_D3DVIEWPORT7;
_Static_assert(sizeof(HX_D3DVIEWPORT7) == 24, "HX_D3DVIEWPORT7 must be 24 bytes");

typedef struct hx_d3dmaterial7 {
    HX_D3DCOLORVALUE diffuse;
    HX_D3DCOLORVALUE ambient;
    HX_D3DCOLORVALUE specular;
    HX_D3DCOLORVALUE emissive;
    float            power;
} HX_D3DMATERIAL7;
_Static_assert(sizeof(HX_D3DMATERIAL7) == 68, "HX_D3DMATERIAL7 must be 68 bytes");

typedef struct hx_d3dlight7 {
    uint32_t         dltType;
    HX_D3DCOLORVALUE dcvDiffuse;
    HX_D3DCOLORVALUE dcvSpecular;
    HX_D3DCOLORVALUE dcvAmbient;
    HX_D3DVECTOR     dvPosition;
    HX_D3DVECTOR     dvDirection;
    float            dvRange;
    float            dvFalloff;
    float            dvAttenuation0;
    float            dvAttenuation1;
    float            dvAttenuation2;
    float            dvTheta;
    float            dvPhi;
} HX_D3DLIGHT7;
_Static_assert(sizeof(HX_D3DLIGHT7) == 104, "HX_D3DLIGHT7 must be 104 bytes");

typedef struct hx_d3dprimcaps {
    uint32_t dwSize;
    uint32_t dwMiscCaps;
    uint32_t dwRasterCaps;
    uint32_t dwZCmpCaps;
    uint32_t dwSrcBlendCaps;
    uint32_t dwDestBlendCaps;
    uint32_t dwAlphaCmpCaps;
    uint32_t dwShadeCaps;
    uint32_t dwTextureCaps;
    uint32_t dwTextureFilterCaps;
    uint32_t dwTextureBlendCaps;
    uint32_t dwTextureAddressCaps;
    uint32_t dwStippleWidth;
    uint32_t dwStippleHeight;
} HX_D3DPRIMCAPS;
_Static_assert(sizeof(HX_D3DPRIMCAPS) == 56, "HX_D3DPRIMCAPS must be 56 bytes");

typedef struct hx_d3ddevicedesc7 {
    uint32_t       dwDevCaps;
    HX_D3DPRIMCAPS dpcLineCaps;
    HX_D3DPRIMCAPS dpcTriCaps;
    uint32_t       dwDeviceRenderBitDepth;
    uint32_t       dwDeviceZBufferBitDepth;
    uint32_t       dwMinTextureWidth, dwMinTextureHeight;
    uint32_t       dwMaxTextureWidth, dwMaxTextureHeight;
    uint32_t       dwMaxTextureRepeat;
    uint32_t       dwMaxTextureAspectRatio;
    uint32_t       dwMaxAnisotropy;
    float          dvGuardBandLeft;
    float          dvGuardBandTop;
    float          dvGuardBandRight;
    float          dvGuardBandBottom;
    float          dvExtentsAdjust;
    uint32_t       dwStencilCaps;
    uint32_t       dwFVFCaps;
    uint32_t       dwTextureOpCaps;
    uint16_t       wMaxTextureBlendStages;
    uint16_t       wMaxSimultaneousTextures;
    uint32_t       dwMaxActiveLights;
    float          dvMaxVertexW;
    hx_guid_t      deviceGUID;
    uint16_t       wMaxUserClipPlanes;
    uint16_t       wMaxVertexBlendMatrices;
    uint32_t       dwVertexProcessingCaps;
    uint32_t       dwReserved1;
    uint32_t       dwReserved2;
    uint32_t       dwReserved3;
    uint32_t       dwReserved4;
} HX_D3DDEVICEDESC7;
_Static_assert(sizeof(HX_D3DDEVICEDESC7) == 236, "HX_D3DDEVICEDESC7 must be 236 bytes");

typedef struct hx_d3dvertexbufferdesc {
    uint32_t dwSize;
    uint32_t dwCaps;
    uint32_t dwFVF;
    uint32_t dwNumVertices;
} HX_D3DVERTEXBUFFERDESC;
_Static_assert(sizeof(HX_D3DVERTEXBUFFERDESC) == 16, "HX_D3DVERTEXBUFFERDESC must be 16 bytes");

typedef struct hx_d3dclipstatus {
    uint32_t dwFlags;
    uint32_t dwStatus;
    float    minx, maxx, miny, maxy, minz, maxz;
} HX_D3DCLIPSTATUS;
_Static_assert(sizeof(HX_D3DCLIPSTATUS) == 32, "HX_D3DCLIPSTATUS must be 32 bytes");

typedef struct hx_d3ddp_ptrstride {
    void    *lpvData;
    uint32_t dwStride;
} HX_D3DDP_PTRSTRIDE;

typedef struct hx_d3ddrawprimitivestrideddata {
    HX_D3DDP_PTRSTRIDE position;
    HX_D3DDP_PTRSTRIDE normal;
    HX_D3DDP_PTRSTRIDE diffuse;
    HX_D3DDP_PTRSTRIDE specular;
    HX_D3DDP_PTRSTRIDE textureCoords[8];
} HX_D3DDRAWPRIMITIVESTRIDEDDATA;
_Static_assert(sizeof(HX_D3DDRAWPRIMITIVESTRIDEDDATA) == 96, "HX_D3DDRAWPRIMITIVESTRIDEDDATA must be 96 bytes");

typedef struct hx_d3dtlvertex {
    float       sx, sy, sz, rhw;
    HX_D3DCOLOR color;
    HX_D3DCOLOR specular;
    float       tu, tv;
} HX_D3DTLVERTEX;
_Static_assert(sizeof(HX_D3DTLVERTEX) == 32, "HX_D3DTLVERTEX must be 32 bytes");

typedef struct hx_d3dvertex {
    float x, y, z;
    float nx, ny, nz;
    float tu, tv;
} HX_D3DVERTEX;
_Static_assert(sizeof(HX_D3DVERTEX) == 32, "HX_D3DVERTEX must be 32 bytes");

typedef struct hx_d3dpoint { int32_t x, y; } HX_D3DPOINT;
typedef struct hx_d3dw32rect { int32_t left, top, right, bottom; } HX_D3DW32RECT;

/* Enum callbacks */
typedef uint32_t (HX_STDCALL *HX_D3DENUMDEVICESCALLBACK7)(
    char *lpDeviceDescription, char *lpDeviceName, HX_D3DDEVICEDESC7 *lpDesc, void *lpContext);
typedef uint32_t (HX_STDCALL *HX_D3DENUMPIXELFORMATSCALLBACK)(
    HX_DDPIXELFORMAT *lpDDPixFmt, void *lpContext);

/* ============================================================================
 * HX-DOS-X Private DDRAW <-> D3DIM700 Bridge & Diagnostics
 * ============================================================================ */
typedef uint32_t (HX_STDCALL *HX_D3D_FLIP_HOOK_FN)(void *pPrimarySurf, uint32_t dwFlags);

typedef struct hx_nv11_pgraph_debug {
    uint32_t intr;              /* +0:  PGRAPH[0x0100/4] */
    uint32_t nstatus;           /* +4:  PGRAPH[0x0104/4] */
    uint32_t nsource;           /* +8:  PGRAPH[0x0108/4] */
    uint32_t status;            /* +12: PGRAPH[0x0700/4] */
    uint32_t trapped_addr;      /* +16: PGRAPH[0x0704/4] */
    uint32_t trapped_data;      /* +20: PGRAPH[0x0708/4] */
    uint32_t read_get;          /* +24: live FIFO READ_GET (DWORD idx) */
    uint32_t dma_put;           /* +28: last written FIFO dmaPut (DWORD idx) */
    uint32_t surface;           /* +32: PGRAPH[0x0710/4] */
    uint32_t state;             /* +36: PGRAPH[0x0714/4] */
    uint32_t bpixel;            /* +40: PGRAPH[0x0724/4] */
    uint32_t boffset2;          /* +44: PGRAPH[0x0648/4] 3D color offset */
    uint32_t blimit2;           /* +48: PGRAPH[0x068C/4] 3D color limit */
    uint32_t ctx_user;          /* +52: PGRAPH[0x0148/4] active chid */
    uint32_t ctx_switch1;       /* +56: PGRAPH[0x014C/4] active object class/mode */
    uint32_t winclip_h0;        /* +60: PGRAPH[0x0F00/4] viewport clip H0 */
} HX_NV11_PGRAPH_DEBUG;
_Static_assert(sizeof(HX_NV11_PGRAPH_DEBUG) == 64, "HX_NV11_PGRAPH_DEBUG must be 64 bytes");

typedef struct hx_dd7_d3d_bridge {
    uint32_t size;                                                                                  /* +0  */
    void     (HX_STDCALL *set_flip_hook)(HX_D3D_FLIP_HOOK_FN cb);                                   /* +4  */
    uint32_t (HX_STDCALL *nv11_is_active)(void);                                                    /* +8  */
    void     (HX_STDCALL *nv11_get_stats)(void *out64);                                             /* +12 */
    void *   (HX_STDCALL *nv11_vram_alloc)(uint32_t bytes);                                         /* +16 */
    void     (HX_STDCALL *nv11_vram_free)(void *ptr);                                               /* +20 */
    uint32_t (HX_STDCALL *nv11_ptr_to_offset)(const void *ptr, uint32_t *out_off);                  /* +24 */
    uint32_t (HX_STDCALL *nv11_3d_init_pipe)(void);                                                 /* +28 */
    uint32_t (HX_STDCALL *nv11_3d_bind)(void);                                                      /* +32 */
    uint32_t (HX_STDCALL *nv11_dma_start)(uint32_t tag, uint32_t count);                            /* +36 */
    void     (HX_STDCALL *nv11_dma_next)(uint32_t data);                                            /* +40 */
    void     (HX_STDCALL *nv11_kickoff)(void);                                                      /* +44 */
    void     (HX_STDCALL *nv11_sync)(void);                                                         /* +48 */
    uint32_t (HX_STDCALL *nv11_2d_fill_rect)(uint32_t dst_off, uint32_t pitch, uint32_t bpp,        /* +52 */
                                             uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                             uint32_t fill_val);
    void     (HX_STDCALL *nv11_get_pgraph_debug)(HX_NV11_PGRAPH_DEBUG *out);                        /* +56 */
} HX_DD7_D3D_BRIDGE;
_Static_assert(sizeof(HX_DD7_D3D_BRIDGE) == 60, "HX_DD7_D3D_BRIDGE must be 60 bytes");

#define HX_D3D7_DEVINFOID_STATS       0x48583441u /* 'HX4A' */
#define HX_D3D7_DEVINFOID_V2_HW       0x48583442u /* 'HX4B' */
#define HX_D3D7_DEVINFOID_V2_READBACK 0x48583443u /* 'HX4C' */
#define HX_D3D7_DEVINFOID_NV11_HW     0x48583444u /* 'HX4D' */
#define HX_D3D7_BACKEND_SW_RGB        1u
#define HX_D3D7_BACKEND_VOODOO2       2u
#define HX_D3D7_BACKEND_NV11          3u

typedef struct hx_d3d7_nv11_hwinfo {
    uint32_t vendor_id;         /* +0:  0x10DE */
    uint32_t device_id;         /* +4:  e.g. 0x0110 (NV11) */
    uint32_t revision;          /* +8:  e.g. 0xB2 */
    uint32_t vram_bytes;        /* +12: e.g. 64 MB */
    uint32_t width;             /* +16: Active width (640/800/1024) */
    uint32_t height;            /* +20: Active height (480/600/768) */
    uint32_t bpp;               /* +24: Color bpp (16/32) */
    uint32_t z_bpp;             /* +28: Z-buffer bpp (16/32) */
    uint32_t rt_off;            /* +32: Current render target VRAM offset */
    uint32_t z_off;             /* +36: Current Z-buffer VRAM offset */
    uint32_t fifo_dwords;       /* +40: Cumulative pushbuffer DWORDs kicked off */
    uint32_t tris_out;          /* +44: Triangles submitted to Celsius 3D */
    uint32_t tex_uploads;       /* +48: Morton-swizzled textures uploaded */
    uint32_t pgraph_intr;       /* +52: PGRAPH[0x0100/4] error bits */
    uint32_t trapped_addr;      /* +56: PGRAPH[0x0704/4] trapped addr */
    uint32_t trapped_data;      /* +60: PGRAPH[0x0708/4] trapped data */
} HX_D3D7_NV11_HWINFO;
_Static_assert(sizeof(HX_D3D7_NV11_HWINFO) == 64, "HX_D3D7_NV11_HWINFO must be 64 bytes");

#define HX_D3D7_V2_DAC_UNKNOWN        0u
#define HX_D3D7_V2_DAC_ICS5342        1u
#define HX_D3D7_V2_DAC_ATT            2u
#define HX_D3D7_V2_DAC_TI             3u

typedef struct hx_d3d7_v2_hwinfo {
    uint32_t pci_bdf;           /* +0:  (bus<<16)|(dev<<8)|fn */
    uint32_t bar0_phys;         /* +4:  BAR0 base physical address */
    uint32_t grx_clk_mhz;       /* +8:  Latched/programmed GrxClk (MHz) */
    uint32_t dac_type;          /* +12: 1=ICS5342, 2=ATT, 3=TI */
    uint32_t width;             /* +16: Active width (640/800) */
    uint32_t height;            /* +20: Active height (480/600) */
    uint32_t cmdfifo_size;      /* +24: CMDFIFO ring bytes */
    uint32_t cmdfifo_depth;     /* +28: Live cmdFifoDepth */
    uint32_t cmdfifo_holes;     /* +32: Live cmdFifoHoles */
    uint32_t fbi_tris_out;      /* +36: HW fbiTrianglesOut */
    uint32_t fbi_pixels_in;     /* +40: HW fbiPixelsIn */
    uint32_t fbi_zfail;         /* +44: HW fbiZfuncFail */
    uint32_t fbi_afail;         /* +48: HW fbiAfuncFail */
    uint32_t fbi_pixels_out;    /* +52: HW fbiPixelsOut */
    uint32_t vga_pass;          /* +56: Live fbiInit0[0] (0=VGA, 1=V2) */
    uint32_t swaps;             /* +60: Total swapbufferCMDs issued */
} HX_D3D7_V2_HWINFO;
_Static_assert(sizeof(HX_D3D7_V2_HWINFO) == 64, "HX_D3D7_V2_HWINFO must be 64 bytes");

typedef struct hx_d3d7_v2_readback {
    uint16_t *dst_rgb565;       /* +0:  caller RGB565 buffer (width*height*2 B) */
    uint32_t  width;            /* +4 */
    uint32_t  height;           /* +8 */
    uint32_t  src_buf;          /* +12: 0=front, 1=back */
} HX_D3D7_V2_READBACK;
_Static_assert(sizeof(HX_D3D7_V2_READBACK) == 16, "HX_D3D7_V2_READBACK must be 16 bytes");

typedef struct hx_d3d7_stats {
    uint32_t backend_id;        /* +0:  1=SW-RGB, 2=Voodoo2, 3=NV11 */
    uint32_t sse1_tnl_active;   /* +4:  1 if Katmai SSE1 T&L active */
    uint32_t tris_submitted;    /* +8 */
    uint32_t tris_clipped;      /* +12 */
    uint32_t tris_culled;       /* +16 */
    uint32_t tris_drawn;        /* +20 */
    uint32_t pixels_drawn;      /* +24 */
    uint32_t pixels_zfail;      /* +28 */
    uint32_t pixels_afail;      /* +32 */
    uint32_t draw_calls;        /* +36 */
    uint32_t clear_calls;       /* +40 */
    uint32_t vb_count;          /* +44 */
    uint32_t tex_binds;         /* +48 */
    uint32_t frame_count;       /* +52 */
    uint32_t faulted;           /* +56 */
    uint32_t reserved;          /* +60 */
} HX_D3D7_STATS;
_Static_assert(sizeof(HX_D3D7_STATS) == 64, "HX_D3D7_STATS must be 64 bytes");

/* ============================================================================
 * Minimal DirectDrawSurface7 COM VTable (for D3DIM700 & tests)
 * Matches SrcEmu/DDDRAW/SURFACE.ASM ddsvf slot-for-slot.
 * ============================================================================ */
typedef struct hx_dds7_vtbl {
    uint32_t (HX_STDCALL *QueryInterface)(void *pThis, const hx_guid_t *riid, void **ppv);
    uint32_t (HX_STDCALL *AddRef)(void *pThis);
    uint32_t (HX_STDCALL *Release)(void *pThis);
    uint32_t (HX_STDCALL *AddAttachedSurface)(void *pThis, void *pSurf);
    uint32_t (HX_STDCALL *AddOverlayDirtyRect)(void *pThis, void *pRect);
    uint32_t (HX_STDCALL *Blt)(void *pThis, void *pDstRect, void *pSrc, void *pSrcRect, uint32_t dwFlags, void *pFx);
    uint32_t (HX_STDCALL *BltBatch)(void *pThis, void *pBatch, uint32_t dwCount, uint32_t dwFlags);
    uint32_t (HX_STDCALL *BltFast)(void *pThis, uint32_t x, uint32_t y, void *pSrc, void *pSrcRect, uint32_t dwTrans);
    uint32_t (HX_STDCALL *DeleteAttachedSurface)(void *pThis, uint32_t dwFlags, void *pSurf);
    uint32_t (HX_STDCALL *EnumAttachedSurfaces)(void *pThis, void *pCtx, void *pCb);
    uint32_t (HX_STDCALL *EnumOverlayZOrders)(void *pThis, uint32_t dwFlags, void *pCtx, void *pCb);
    uint32_t (HX_STDCALL *Flip)(void *pThis, void *pTarget, uint32_t dwFlags);
    uint32_t (HX_STDCALL *GetAttachedSurface)(void *pThis, HX_DDSCAPS2 *pCaps, void **ppSurf);
    uint32_t (HX_STDCALL *GetBltStatus)(void *pThis, uint32_t dwFlags);
    uint32_t (HX_STDCALL *GetCaps)(void *pThis, HX_DDSCAPS2 *pCaps);
    uint32_t (HX_STDCALL *GetClipper)(void *pThis, void **ppClip);
    uint32_t (HX_STDCALL *GetColorKey)(void *pThis, uint32_t dwFlags, HX_DDCOLORKEY *pCk);
    uint32_t (HX_STDCALL *GetDC)(void *pThis, void **pHdc);
    uint32_t (HX_STDCALL *GetFlipStatus)(void *pThis, uint32_t dwFlags);
    uint32_t (HX_STDCALL *GetOverlayPosition)(void *pThis, int32_t *plX, int32_t *plY);
    uint32_t (HX_STDCALL *GetPalette)(void *pThis, void **ppPal);
    uint32_t (HX_STDCALL *GetPixelFormat)(void *pThis, HX_DDPIXELFORMAT *pPF);
    uint32_t (HX_STDCALL *GetSurfaceDesc)(void *pThis, HX_DDSURFACEDESC2 *pDesc);
    uint32_t (HX_STDCALL *Initialize)(void *pThis, void *pDD, HX_DDSURFACEDESC2 *pDesc);
    uint32_t (HX_STDCALL *IsLost)(void *pThis);
    uint32_t (HX_STDCALL *Lock)(void *pThis, HX_D3DW32RECT *pRect, HX_DDSURFACEDESC2 *pDesc, uint32_t dwFlags, void *hEvent);
    uint32_t (HX_STDCALL *ReleaseDC)(void *pThis, void *hdc);
    uint32_t (HX_STDCALL *Restore)(void *pThis);
    uint32_t (HX_STDCALL *SetClipper)(void *pThis, void *pClip);
    uint32_t (HX_STDCALL *SetColorKey)(void *pThis, uint32_t dwFlags, HX_DDCOLORKEY *pCk);
    uint32_t (HX_STDCALL *SetOverlayPosition)(void *pThis, int32_t x, int32_t y);
    uint32_t (HX_STDCALL *SetPalette)(void *pThis, void *pPal);
    uint32_t (HX_STDCALL *Unlock)(void *pThis, HX_D3DW32RECT *pRect);
    uint32_t (HX_STDCALL *UpdateOverlay)(void *pThis, void *pSrcRect, void *pDst, void *pDstRect, uint32_t dwFlags, void *pFx);
    uint32_t (HX_STDCALL *UpdateOverlayDisplay)(void *pThis, uint32_t dwFlags);
    uint32_t (HX_STDCALL *UpdateOverlayZOrder)(void *pThis, uint32_t dwFlags, void *pRef);
    uint32_t (HX_STDCALL *GetDDInterface)(void *pThis, void **ppDD);
    uint32_t (HX_STDCALL *PageLock)(void *pThis, uint32_t dwFlags);
    uint32_t (HX_STDCALL *PageUnlock)(void *pThis, uint32_t dwFlags);
    uint32_t (HX_STDCALL *SetSurfaceDesc)(void *pThis, HX_DDSURFACEDESC2 *pDesc, uint32_t dwFlags);
    uint32_t (HX_STDCALL *SetPrivateData)(void *pThis, const hx_guid_t *guid, void *pData, uint32_t cb, uint32_t dwFlags);
    uint32_t (HX_STDCALL *GetPrivateData)(void *pThis, const hx_guid_t *guid, void *pData, uint32_t *pcb);
    uint32_t (HX_STDCALL *FreePrivateData)(void *pThis, const hx_guid_t *guid);
    uint32_t (HX_STDCALL *GetUniquenessValue)(void *pThis, uint32_t *pdw);
    uint32_t (HX_STDCALL *ChangeUniquenessValue)(void *pThis);
    uint32_t (HX_STDCALL *SetPriority)(void *pThis, uint32_t dwPriority);
    uint32_t (HX_STDCALL *GetPriority)(void *pThis, uint32_t *pdwPriority);
    uint32_t (HX_STDCALL *SetLOD)(void *pThis, uint32_t dwMaxLOD);
    uint32_t (HX_STDCALL *GetLOD)(void *pThis, uint32_t *pdwMaxLOD);
} HX_DDS7_VTBL;

typedef struct hx_dds7 {
    const HX_DDS7_VTBL *lpVtbl;
} HX_DDS7;

/* ============================================================================
 * Direct3D 7 COM VTables (verified slot-for-slot against Wine/MS d3d.h)
 * ============================================================================ */
typedef struct hx_id3d7 HX_ID3D7;
typedef struct hx_id3ddevice7 HX_ID3DDEVICE7;
typedef struct hx_id3dvb7 HX_ID3DVB7;

/* IDirect3D7: 8 slots */
typedef struct hx_id3d7_vtbl {
    uint32_t (HX_STDCALL *QueryInterface)(HX_ID3D7 *pThis, const hx_guid_t *riid, void **ppv);
    uint32_t (HX_STDCALL *AddRef)(HX_ID3D7 *pThis);
    uint32_t (HX_STDCALL *Release)(HX_ID3D7 *pThis);
    uint32_t (HX_STDCALL *EnumDevices)(HX_ID3D7 *pThis, HX_D3DENUMDEVICESCALLBACK7 cb, void *ctx);
    uint32_t (HX_STDCALL *CreateDevice)(HX_ID3D7 *pThis, const hx_guid_t *rclsid, HX_DDS7 *pSurf, HX_ID3DDEVICE7 **ppDev);
    uint32_t (HX_STDCALL *CreateVertexBuffer)(HX_ID3D7 *pThis, HX_D3DVERTEXBUFFERDESC *pDesc, HX_ID3DVB7 **ppVB, uint32_t dwFlags);
    uint32_t (HX_STDCALL *EnumZBufferFormats)(HX_ID3D7 *pThis, const hx_guid_t *dev_iid, HX_D3DENUMPIXELFORMATSCALLBACK cb, void *ctx);
    uint32_t (HX_STDCALL *EvictManagedTextures)(HX_ID3D7 *pThis);
} HX_ID3D7_VTBL;
_Static_assert(sizeof(HX_ID3D7_VTBL) == 8 * 4, "HX_ID3D7_VTBL must have 8 slots");

struct hx_id3d7 {
    const HX_ID3D7_VTBL *lpVtbl;
};

/* IDirect3DDevice7: 49 slots */
typedef struct hx_id3ddevice7_vtbl {
    uint32_t (HX_STDCALL *QueryInterface)(HX_ID3DDEVICE7 *pThis, const hx_guid_t *riid, void **ppv);
    uint32_t (HX_STDCALL *AddRef)(HX_ID3DDEVICE7 *pThis);
    uint32_t (HX_STDCALL *Release)(HX_ID3DDEVICE7 *pThis);
    uint32_t (HX_STDCALL *GetCaps)(HX_ID3DDEVICE7 *pThis, HX_D3DDEVICEDESC7 *pDesc);
    uint32_t (HX_STDCALL *EnumTextureFormats)(HX_ID3DDEVICE7 *pThis, HX_D3DENUMPIXELFORMATSCALLBACK cb, void *ctx);
    uint32_t (HX_STDCALL *BeginScene)(HX_ID3DDEVICE7 *pThis);
    uint32_t (HX_STDCALL *EndScene)(HX_ID3DDEVICE7 *pThis);
    uint32_t (HX_STDCALL *GetDirect3D)(HX_ID3DDEVICE7 *pThis, HX_ID3D7 **ppD3D);
    uint32_t (HX_STDCALL *SetRenderTarget)(HX_ID3DDEVICE7 *pThis, HX_DDS7 *pSurf, uint32_t dwFlags);
    uint32_t (HX_STDCALL *GetRenderTarget)(HX_ID3DDEVICE7 *pThis, HX_DDS7 **ppSurf);
    uint32_t (HX_STDCALL *Clear)(HX_ID3DDEVICE7 *pThis, uint32_t count, HX_D3DRECT *rects, uint32_t flags, HX_D3DCOLOR color, float z, uint32_t stencil);
    uint32_t (HX_STDCALL *SetTransform)(HX_ID3DDEVICE7 *pThis, uint32_t state, HX_D3DMATRIX *matrix);
    uint32_t (HX_STDCALL *GetTransform)(HX_ID3DDEVICE7 *pThis, uint32_t state, HX_D3DMATRIX *matrix);
    uint32_t (HX_STDCALL *SetViewport)(HX_ID3DDEVICE7 *pThis, HX_D3DVIEWPORT7 *data);
    uint32_t (HX_STDCALL *MultiplyTransform)(HX_ID3DDEVICE7 *pThis, uint32_t state, HX_D3DMATRIX *matrix);
    uint32_t (HX_STDCALL *GetViewport)(HX_ID3DDEVICE7 *pThis, HX_D3DVIEWPORT7 *data);
    uint32_t (HX_STDCALL *SetMaterial)(HX_ID3DDEVICE7 *pThis, HX_D3DMATERIAL7 *data);
    uint32_t (HX_STDCALL *GetMaterial)(HX_ID3DDEVICE7 *pThis, HX_D3DMATERIAL7 *data);
    uint32_t (HX_STDCALL *SetLight)(HX_ID3DDEVICE7 *pThis, uint32_t idx, HX_D3DLIGHT7 *data);
    uint32_t (HX_STDCALL *GetLight)(HX_ID3DDEVICE7 *pThis, uint32_t idx, HX_D3DLIGHT7 *data);
    uint32_t (HX_STDCALL *SetRenderState)(HX_ID3DDEVICE7 *pThis, uint32_t type, uint32_t val);
    uint32_t (HX_STDCALL *GetRenderState)(HX_ID3DDEVICE7 *pThis, uint32_t type, uint32_t *pVal);
    uint32_t (HX_STDCALL *BeginStateBlock)(HX_ID3DDEVICE7 *pThis);
    uint32_t (HX_STDCALL *EndStateBlock)(HX_ID3DDEVICE7 *pThis, uint32_t *pHandle);
    uint32_t (HX_STDCALL *PreLoad)(HX_ID3DDEVICE7 *pThis, HX_DDS7 *pSurf);
    uint32_t (HX_STDCALL *DrawPrimitive)(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf, void *verts, uint32_t vertCount, uint32_t flags);
    uint32_t (HX_STDCALL *DrawIndexedPrimitive)(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf, void *verts, uint32_t vertCount, uint16_t *indices, uint32_t idxCount, uint32_t flags);
    uint32_t (HX_STDCALL *SetClipStatus)(HX_ID3DDEVICE7 *pThis, HX_D3DCLIPSTATUS *pStatus);
    uint32_t (HX_STDCALL *GetClipStatus)(HX_ID3DDEVICE7 *pThis, HX_D3DCLIPSTATUS *pStatus);
    uint32_t (HX_STDCALL *DrawPrimitiveStrided)(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf, HX_D3DDRAWPRIMITIVESTRIDEDDATA *pStrided, uint32_t vertCount, uint32_t flags);
    uint32_t (HX_STDCALL *DrawIndexedPrimitiveStrided)(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf, HX_D3DDRAWPRIMITIVESTRIDEDDATA *pStrided, uint32_t vertCount, uint16_t *indices, uint32_t idxCount, uint32_t flags);
    uint32_t (HX_STDCALL *DrawPrimitiveVB)(HX_ID3DDEVICE7 *pThis, uint32_t primType, HX_ID3DVB7 *pVB, uint32_t startVert, uint32_t vertCount, uint32_t flags);
    uint32_t (HX_STDCALL *DrawIndexedPrimitiveVB)(HX_ID3DDEVICE7 *pThis, uint32_t primType, HX_ID3DVB7 *pVB, uint32_t startVert, uint32_t vertCount, uint16_t *indices, uint32_t idxCount, uint32_t flags);
    uint32_t (HX_STDCALL *ComputeSphereVisibility)(HX_ID3DDEVICE7 *pThis, HX_D3DVECTOR *centers, float *radii, uint32_t count, uint32_t flags, uint32_t *ret);
    uint32_t (HX_STDCALL *GetTexture)(HX_ID3DDEVICE7 *pThis, uint32_t stage, HX_DDS7 **ppSurf);
    uint32_t (HX_STDCALL *SetTexture)(HX_ID3DDEVICE7 *pThis, uint32_t stage, HX_DDS7 *pSurf);
    uint32_t (HX_STDCALL *GetTextureStageState)(HX_ID3DDEVICE7 *pThis, uint32_t stage, uint32_t type, uint32_t *pVal);
    uint32_t (HX_STDCALL *SetTextureStageState)(HX_ID3DDEVICE7 *pThis, uint32_t stage, uint32_t type, uint32_t val);
    uint32_t (HX_STDCALL *ValidateDevice)(HX_ID3DDEVICE7 *pThis, uint32_t *pPasses);
    uint32_t (HX_STDCALL *ApplyStateBlock)(HX_ID3DDEVICE7 *pThis, uint32_t handle);
    uint32_t (HX_STDCALL *CaptureStateBlock)(HX_ID3DDEVICE7 *pThis, uint32_t handle);
    uint32_t (HX_STDCALL *DeleteStateBlock)(HX_ID3DDEVICE7 *pThis, uint32_t handle);
    uint32_t (HX_STDCALL *CreateStateBlock)(HX_ID3DDEVICE7 *pThis, uint32_t type, uint32_t *pHandle);
    uint32_t (HX_STDCALL *Load)(HX_ID3DDEVICE7 *pThis, HX_DDS7 *pDst, HX_D3DPOINT *pDstPt, HX_DDS7 *pSrc, HX_D3DW32RECT *pSrcRect, uint32_t flags);
    uint32_t (HX_STDCALL *LightEnable)(HX_ID3DDEVICE7 *pThis, uint32_t idx, int32_t enable);
    uint32_t (HX_STDCALL *GetLightEnable)(HX_ID3DDEVICE7 *pThis, uint32_t idx, int32_t *pEnable);
    uint32_t (HX_STDCALL *SetClipPlane)(HX_ID3DDEVICE7 *pThis, uint32_t idx, float *pPlane);
    uint32_t (HX_STDCALL *GetClipPlane)(HX_ID3DDEVICE7 *pThis, uint32_t idx, float *pPlane);
    uint32_t (HX_STDCALL *GetInfo)(HX_ID3DDEVICE7 *pThis, uint32_t infoId, void *pInfo, uint32_t infoSize);
} HX_ID3DDEVICE7_VTBL;
_Static_assert(sizeof(HX_ID3DDEVICE7_VTBL) == 49 * 4, "HX_ID3DDEVICE7_VTBL must have 49 slots");

struct hx_id3ddevice7 {
    const HX_ID3DDEVICE7_VTBL *lpVtbl;
};

/* IDirect3DVertexBuffer7: 9 slots */
typedef struct hx_id3dvb7_vtbl {
    uint32_t (HX_STDCALL *QueryInterface)(HX_ID3DVB7 *pThis, const hx_guid_t *riid, void **ppv);
    uint32_t (HX_STDCALL *AddRef)(HX_ID3DVB7 *pThis);
    uint32_t (HX_STDCALL *Release)(HX_ID3DVB7 *pThis);
    uint32_t (HX_STDCALL *Lock)(HX_ID3DVB7 *pThis, uint32_t flags, void **ppData, uint32_t *pSize);
    uint32_t (HX_STDCALL *Unlock)(HX_ID3DVB7 *pThis);
    uint32_t (HX_STDCALL *ProcessVertices)(HX_ID3DVB7 *pThis, uint32_t vop, uint32_t dstIdx, uint32_t count, HX_ID3DVB7 *pSrcVB, uint32_t srcIdx, HX_ID3DDEVICE7 *pDev, uint32_t flags);
    uint32_t (HX_STDCALL *GetVertexBufferDesc)(HX_ID3DVB7 *pThis, HX_D3DVERTEXBUFFERDESC *pDesc);
    uint32_t (HX_STDCALL *Optimize)(HX_ID3DVB7 *pThis, HX_ID3DDEVICE7 *pDev, uint32_t flags);
    uint32_t (HX_STDCALL *ProcessVerticesStrided)(HX_ID3DVB7 *pThis, uint32_t vop, uint32_t dstIdx, uint32_t count, HX_D3DDRAWPRIMITIVESTRIDEDDATA *pData, uint32_t fvf, HX_ID3DDEVICE7 *pDev, uint32_t flags);
} HX_ID3DVB7_VTBL;
_Static_assert(sizeof(HX_ID3DVB7_VTBL) == 9 * 4, "HX_ID3DVB7_VTBL must have 9 slots");

struct hx_id3dvb7 {
    const HX_ID3DVB7_VTBL *lpVtbl;
};

#endif /* HXDOSX_D3D7_ABI_H */
