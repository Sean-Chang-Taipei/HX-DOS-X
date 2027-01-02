/*
 * HX-DOS-X Milestone 4 Phase 4A: Direct3D 7 COM Core (D3DIM700.DLL)
 *
 * Implements:
 *   - IDirect3D7 (8 slots)
 *   - IDirect3DDevice7 (49 slots)
 *   - IDirect3DVertexBuffer7 (9 slots)
 *   - HxD3D7Create entry point (loaded lazily by DDDRAW.DLL)
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2, zero CRT / libgcc.
 */

#include "hx_d3d7_internal.h"

/* ============================================================================
 * Device Caps Builder
 * ============================================================================ */
static void fill_sw_devdesc7(HX_D3DDEVICEDESC7 *d) {
    hx_d3d_memset(d, 0u, sizeof(*d));
    d->dwDevCaps = HX_D3DDEVCAPS_FLOATTLVERTEX |
                   HX_D3DDEVCAPS_EXECUTESYSTEMMEMORY |
                   HX_D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                   HX_D3DDEVCAPS_TEXTURESYSTEMMEMORY |
                   HX_D3DDEVCAPS_DRAWPRIMTLVERTEX |
                   HX_D3DDEVCAPS_CANRENDERAFTERFLIP |
                   HX_D3DDEVCAPS_DRAWPRIMITIVES2 |
                   HX_D3DDEVCAPS_DRAWPRIMITIVES2EX;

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
    d->dwMaxTextureRepeat       = 256u;
    d->dwMaxTextureAspectRatio  = 256u;
    d->dwMaxAnisotropy          = 1u;
    d->dwStencilCaps            = HX_D3DSTENCILCAPS_ALL;
    d->dwFVFCaps                = 2u; /* 2 texture coordinate sets */
    d->dwTextureOpCaps          = HX_D3DTEXOPCAPS_SELECTARG1 | HX_D3DTEXOPCAPS_SELECTARG2 |
                                  HX_D3DTEXOPCAPS_MODULATE | HX_D3DTEXOPCAPS_MODULATE2X |
                                  HX_D3DTEXOPCAPS_ADD | HX_D3DTEXOPCAPS_ADDSIGNED |
                                  HX_D3DTEXOPCAPS_BLENDDIFFUSEALPHA |
                                  HX_D3DTEXOPCAPS_BLENDTEXTUREALPHA |
                                  HX_D3DTEXOPCAPS_BLENDCURRENTALPHA;
    d->wMaxTextureBlendStages   = 2u;
    d->wMaxSimultaneousTextures = 2u;
    d->dwMaxActiveLights        = HX_D3D7_MAX_LIGHTS;
    d->dvMaxVertexW             = 10000.0f;
    d->deviceGUID               = HX_IID_IDirect3DRGBDevice;
    d->dwVertexProcessingCaps   = HX_D3DVTXPCAPS_MATERIALSOURCE7 |
                                  HX_D3DVTXPCAPS_DIRECTIONALLIGHTS |
                                  HX_D3DVTXPCAPS_POSITIONALLIGHTS |
                                  HX_D3DVTXPCAPS_LOCALVIEWER;
}

/* ============================================================================
 * Surface Lock / Unlock Helpers
 * ============================================================================ */
static void unlock_rt(HX_D3D7_DEVICE *dev) {
    if (dev->rt.rt_locked && dev->rt.rt_surf) {
        dev->rt.rt_surf->lpVtbl->Unlock(dev->rt.rt_surf, HX_NULL);
        dev->rt.rt_locked = 0u;
        dev->rt.rt_bits = HX_NULL;
    }
    if (dev->rt.zb_locked && dev->rt.zb_surf) {
        dev->rt.zb_surf->lpVtbl->Unlock(dev->rt.zb_surf, HX_NULL);
        dev->rt.zb_locked = 0u;
        dev->rt.zb_bits = HX_NULL;
    }
}

static uint32_t lock_rt(HX_D3D7_DEVICE *dev) {
    if (!dev->rt.rt_surf) return HX_E_FAIL;
    if (!dev->rt.rt_locked) {
        HX_DDSURFACEDESC2 sd;
        hx_d3d_memset(&sd, 0u, sizeof(sd));
        sd.dwSize = sizeof(sd);
        if (dev->rt.rt_surf->lpVtbl->Lock(dev->rt.rt_surf, HX_NULL, &sd, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK) {
            return HX_E_FAIL;
        }
        dev->rt.rt_bits   = (uint8_t *)sd.lpSurface;
        dev->rt.rt_pitch  = sd.lPitch;
        dev->rt.width     = sd.dwWidth;
        dev->rt.height    = sd.dwHeight;
        dev->rt.rt_bpp    = sd.ddpfPixelFormat.dwRGBBitCount;
        dev->rt.rt_rmask  = sd.ddpfPixelFormat.dwRBitMask;
        dev->rt.rt_gmask  = sd.ddpfPixelFormat.dwGBitMask;
        dev->rt.rt_bmask  = sd.ddpfPixelFormat.dwBBitMask;
        dev->rt.rt_locked = 1u;
    }
    if (dev->rt.zb_surf && !dev->rt.zb_locked) {
        HX_DDSURFACEDESC2 zd;
        hx_d3d_memset(&zd, 0u, sizeof(zd));
        zd.dwSize = sizeof(zd);
        if (dev->rt.zb_surf->lpVtbl->Lock(dev->rt.zb_surf, HX_NULL, &zd, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK) {
            dev->rt.zb_bits   = (uint8_t *)zd.lpSurface;
            dev->rt.zb_pitch  = zd.lPitch;
            dev->rt.zb_bpp    = zd.ddpfPixelFormat.dwRGBBitCount;
            dev->rt.zb_locked = 1u;
        }
    }
    return HX_D3D_OK;
}

static uint32_t hx_d3d_nv11_swdxt_enabled(void) {
    char buf[8];
    uint32_t n = GetEnvironmentVariableA("HX_NV11_SWDXT", buf, sizeof(buf));
    return (n > 0u && buf[0] == '1') ? 1u : 0u;
}

static void unlock_textures(HX_D3D7_DEVICE *dev) {
    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        HX_D3D7_TEX_VIEW *tv = &dev->tex_view[s];
        if (tv->locked) {
            uint32_t cnt = tv->mip_count;
            if (cnt == 0u && tv->surf) {
                tv->surf->lpVtbl->Unlock(tv->surf, HX_NULL);
                tv->surf->lpVtbl->Release(tv->surf);
            } else {
                for (uint32_t m = 0u; m < cnt && m < HX_D3D7_MAX_MIPS; m++) {
                    if (tv->mips[m].surf) {
                        tv->mips[m].surf->lpVtbl->Unlock(tv->mips[m].surf, HX_NULL);
                        tv->mips[m].surf->lpVtbl->Release(tv->mips[m].surf);
                    }
                }
            }
        }
        hx_d3d_memset(tv, 0u, sizeof(*tv));
    }
}

static void sync_textures(HX_D3D7_DEVICE *dev) {
    if (!dev->tex_dirty) return;
    unlock_textures(dev);
    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        HX_DDS7 *ts = dev->textures[s];
        if (!ts) continue;
        HX_DDSURFACEDESC2 td;
        hx_d3d_memset(&td, 0u, sizeof(td));
        td.dwSize = sizeof(td);
        if (ts->lpVtbl->Lock(ts, HX_NULL, &td, HX_DDLOCK_WAIT, HX_NULL) == HX_DD_OK) {
            HX_D3D7_TEX_VIEW *tv = &dev->tex_view[s];
            ts->lpVtbl->AddRef(ts);
            tv->surf      = ts;
            tv->bits      = (uint8_t *)td.lpSurface;
            tv->pitch     = td.lPitch;
            tv->width     = td.dwWidth;
            tv->height    = td.dwHeight;
            tv->bpp       = td.ddpfPixelFormat.dwRGBBitCount;
            tv->rmask     = td.ddpfPixelFormat.dwRBitMask;
            tv->gmask     = td.ddpfPixelFormat.dwGBitMask;
            tv->bmask     = td.ddpfPixelFormat.dwBBitMask;
            tv->amask     = td.ddpfPixelFormat.dwRGBAlphaBitMask;
            tv->pf_flags  = td.ddpfPixelFormat.dwFlags;
            tv->fourcc    = (tv->pf_flags & HX_DDPF_FOURCC) ? td.ddpfPixelFormat.dwFourCC : 0u;
            tv->locked    = 1u;
            tv->mip_count = 1u;
            tv->mips[0].surf      = ts;
            tv->mips[0].bits      = tv->bits;
            tv->mips[0].pitch     = tv->pitch;
            tv->mips[0].width     = tv->width;
            tv->mips[0].height    = tv->height;
            tv->mips[0].s3tc_argb = HX_NULL;

            HX_DDCOLORKEY ck;
            hx_d3d_memset(&ck, 0u, sizeof(ck));
            if (ts->lpVtbl->GetColorKey(ts, 8u /* DDCKEY_SRCBLT */, &ck) == HX_DD_OK) {
                tv->ck_low  = ck.dwColorSpaceLowValue;
                tv->ck_high = ck.dwColorSpaceHighValue;
                tv->ck_enable = (tv->ck_low != 0u || tv->ck_high != 0u) ? 1u : 0u;
            }

            /* Walk attached mipmap chain down to 1x1 */
            if (td.ddsCaps.dwCaps & HX_DDSCAPS_MIPMAP) {
                HX_DDS7 *cur = ts;
                while (tv->mip_count < HX_D3D7_MAX_MIPS) {
                    if (cur->lpVtbl->GetAttachedSurface == HX_NULL) break;
                    HX_DDSCAPS2 mc;
                    hx_d3d_memset(&mc, 0u, sizeof(mc));
                    mc.dwCaps = HX_DDSCAPS_TEXTURE | HX_DDSCAPS_MIPMAP;
                    HX_DDS7 *next = HX_NULL;
                    if (cur->lpVtbl->GetAttachedSurface(cur, &mc, (void **)&next) != HX_DD_OK ||
                        !next || next == cur) {
                        if (next && next != cur) next->lpVtbl->Release(next);
                        else if (next == cur) next->lpVtbl->Release(next);
                        break;
                    }
                    HX_DDSURFACEDESC2 md;
                    hx_d3d_memset(&md, 0u, sizeof(md));
                    md.dwSize = sizeof(md);
                    if (next->lpVtbl->Lock(next, HX_NULL, &md, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK) {
                        next->lpVtbl->Release(next);
                        break;
                    }
                    /* GetAttachedSurface already AddRef'd next */
                    HX_D3D7_MIP_LEVEL *ml = &tv->mips[tv->mip_count++];
                    ml->surf      = next;
                    ml->bits      = (uint8_t *)md.lpSurface;
                    ml->pitch     = md.lPitch;
                    ml->width     = md.dwWidth;
                    ml->height    = md.dwHeight;
                    ml->s3tc_argb = HX_NULL;
                    cur = next;
                    if (md.dwWidth <= 1u && md.dwHeight <= 1u) break;
                }
            }

            /* Software-decode S3TC/DXT for SW, Voodoo2, or HX_NV11_SWDXT=1 */
            if (hx_d3d7_is_s3tc_fourcc(tv->fourcc)) {
                uint32_t need_sw_decode = 1u;
                if (dev->backend && dev->backend->backend_id == HX_D3D7_BACKEND_NV11 &&
                    !hx_d3d_nv11_swdxt_enabled()) {
                    need_sw_decode = 0u;
                }
                if (need_sw_decode) {
                    uint32_t total_px = 0u;
                    for (uint32_t m = 0u; m < tv->mip_count; m++) {
                        total_px += tv->mips[m].width * tv->mips[m].height;
                    }
                    uint32_t need_bytes = total_px * 4u;
                    if (need_bytes > 0u && need_bytes > dev->s3tc_cap[s]) {
                        if (dev->s3tc_buf[s]) {
                            VirtualFree(dev->s3tc_buf[s], 0u, HX_MEM_RELEASE);
                            dev->s3tc_buf[s] = HX_NULL;
                            dev->s3tc_cap[s] = 0u;
                        }
                        dev->s3tc_buf[s] = (uint32_t *)VirtualAlloc(
                            HX_NULL, need_bytes, HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
                        if (dev->s3tc_buf[s]) {
                            dev->s3tc_cap[s] = need_bytes;
                        }
                    }
                    if (dev->s3tc_buf[s]) {
                        uint32_t off_px = 0u;
                        for (uint32_t m = 0u; m < tv->mip_count; m++) {
                            HX_D3D7_MIP_LEVEL *ml = &tv->mips[m];
                            uint32_t *dst = dev->s3tc_buf[s] + off_px;
                            hx_d3d7_decode_s3tc_argb8888(tv->fourcc, ml->width, ml->height, ml->bits, dst);
                            ml->s3tc_argb = dst;
                            off_px += ml->width * ml->height;
                        }
                    }
                }
            }
        }
    }
    dev->tex_dirty = 0u;
}

static void attach_render_target(HX_D3D7_DEVICE *dev, HX_DDS7 *rt) {
    unlock_rt(dev);
    if (dev->rt.zb_surf) {
        dev->rt.zb_surf->lpVtbl->Release(dev->rt.zb_surf);
        dev->rt.zb_surf = HX_NULL;
    }
    if (dev->rt.rt_surf) {
        dev->rt.rt_surf->lpVtbl->Release(dev->rt.rt_surf);
        dev->rt.rt_surf = HX_NULL;
    }
    if (!rt) return;

    rt->lpVtbl->AddRef(rt);
    dev->rt.rt_surf = rt;

    HX_DDSURFACEDESC2 sd;
    hx_d3d_memset(&sd, 0u, sizeof(sd));
    sd.dwSize = sizeof(sd);
    if (rt->lpVtbl->GetSurfaceDesc(rt, &sd) == HX_DD_OK) {
        dev->rt.width   = sd.dwWidth;
        dev->rt.height  = sd.dwHeight;
        dev->rt.rt_bpp  = sd.ddpfPixelFormat.dwRGBBitCount;
        dev->vp.dwX     = 0u;
        dev->vp.dwY     = 0u;
        dev->vp.dwWidth = sd.dwWidth;
        dev->vp.dwHeight= sd.dwHeight;
        dev->vp.dvMinZ  = 0.0f;
        dev->vp.dvMaxZ  = 1.0f;
    }

    HX_DDSCAPS2 zcaps;
    hx_d3d_memset(&zcaps, 0u, sizeof(zcaps));
    zcaps.dwCaps = HX_DDSCAPS_ZBUFFER;
    HX_DDS7 *zb = HX_NULL;
    if (rt->lpVtbl->GetAttachedSurface(rt, &zcaps, (void **)&zb) == HX_DD_OK && zb) {
        dev->rt.zb_surf = zb; /* GetAttachedSurface already AddRef'd */
    }
}

static void init_default_state(HX_D3D7_DEVICE *dev) {
    hx_d3d7_mat4_identity(&dev->mat_world);
    hx_d3d7_mat4_identity(&dev->mat_view);
    hx_d3d7_mat4_identity(&dev->mat_proj);
    hx_d3d7_mat4_identity(&dev->mat_wv);
    hx_d3d7_mat4_identity(&dev->mat_wvp);
    dev->mat_dirty = 0u;

    hx_d3d_memset(&dev->material, 0u, sizeof(dev->material));
    dev->material.diffuse.r = 1.0f; dev->material.diffuse.g = 1.0f;
    dev->material.diffuse.b = 1.0f; dev->material.diffuse.a = 1.0f;
    dev->material.ambient.r = 1.0f; dev->material.ambient.g = 1.0f;
    dev->material.ambient.b = 1.0f; dev->material.ambient.a = 1.0f;

    hx_d3d_memset(dev->rs, 0u, sizeof(dev->rs));
    dev->rs[HX_D3DRS_ZENABLE]          = dev->rt.zb_surf ? HX_D3DZB_TRUE : HX_D3DZB_FALSE;
    dev->rs[HX_D3DRS_FILLMODE]         = HX_D3DFILL_SOLID;
    dev->rs[HX_D3DRS_SHADEMODE]        = HX_D3DSHADE_GOURAUD;
    dev->rs[HX_D3DRS_ZWRITEENABLE]     = 1u;
    dev->rs[HX_D3DRS_ALPHATESTENABLE]  = 0u;
    dev->rs[HX_D3DRS_SRCBLEND]         = HX_D3DBLEND_ONE;
    dev->rs[HX_D3DRS_DESTBLEND]        = HX_D3DBLEND_ZERO;
    dev->rs[HX_D3DRS_CULLMODE]         = HX_D3DCULL_CCW;
    dev->rs[HX_D3DRS_ZFUNC]            = HX_D3DCMP_LESSEQUAL;
    dev->rs[HX_D3DRS_ALPHAREF]         = 0u;
    dev->rs[HX_D3DRS_ALPHAFUNC]        = HX_D3DCMP_ALWAYS;
    dev->rs[HX_D3DRS_ALPHABLENDENABLE] = 0u;
    dev->rs[HX_D3DRS_FOGENABLE]        = 0u;
    dev->rs[HX_D3DRS_SPECULARENABLE]   = 0u;
    dev->rs[HX_D3DRS_STENCILENABLE]    = 0u;
    dev->rs[HX_D3DRS_STENCILFAIL]      = HX_D3DSTENCILOP_KEEP;
    dev->rs[HX_D3DRS_STENCILZFAIL]     = HX_D3DSTENCILOP_KEEP;
    dev->rs[HX_D3DRS_STENCILPASS]      = HX_D3DSTENCILOP_KEEP;
    dev->rs[HX_D3DRS_STENCILFUNC]      = HX_D3DCMP_ALWAYS;
    dev->rs[HX_D3DRS_STENCILREF]       = 0u;
    dev->rs[HX_D3DRS_STENCILMASK]      = 0xFFFFFFFFu;
    dev->rs[HX_D3DRS_STENCILWRITEMASK] = 0xFFFFFFFFu;
    dev->rs[HX_D3DRS_TEXTUREFACTOR]    = 0xFFFFFFFFu;
    dev->rs[HX_D3DRS_CLIPPING]         = 1u;
    dev->rs[HX_D3DRS_LIGHTING]         = 1u;
    dev->rs[HX_D3DRS_AMBIENT]          = 0u;
    dev->rs[HX_D3DRS_COLORVERTEX]      = 1u;
    dev->rs[HX_D3DRS_NORMALIZENORMALS] = 1u;
    dev->rs[HX_D3DRS_DIFFUSEMATERIALSOURCE]  = HX_D3DMCS_COLOR1;
    dev->rs[HX_D3DRS_SPECULARMATERIALSOURCE] = HX_D3DMCS_COLOR2;
    dev->rs[HX_D3DRS_AMBIENTMATERIALSOURCE]  = HX_D3DMCS_MATERIAL;
    dev->rs[HX_D3DRS_EMISSIVEMATERIALSOURCE] = HX_D3DMCS_MATERIAL;

    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        hx_d3d_memset(dev->tss[s], 0u, sizeof(dev->tss[s]));
        dev->tss[s][HX_D3DTSS_COLOROP]       = (s == 0u) ? HX_D3DTOP_MODULATE : HX_D3DTOP_DISABLE;
        dev->tss[s][HX_D3DTSS_COLORARG1]     = HX_D3DTA_TEXTURE;
        dev->tss[s][HX_D3DTSS_COLORARG2]     = HX_D3DTA_CURRENT;
        dev->tss[s][HX_D3DTSS_ALPHAOP]       = (s == 0u) ? HX_D3DTOP_SELECTARG1 : HX_D3DTOP_DISABLE;
        dev->tss[s][HX_D3DTSS_ALPHAARG1]     = HX_D3DTA_TEXTURE;
        dev->tss[s][HX_D3DTSS_ALPHAARG2]     = HX_D3DTA_CURRENT;
        dev->tss[s][HX_D3DTSS_TEXCOORDINDEX] = s;
        dev->tss[s][HX_D3DTSS_ADDRESSU]      = HX_D3DTADDRESS_WRAP;
        dev->tss[s][HX_D3DTSS_ADDRESSV]      = HX_D3DTADDRESS_WRAP;
        dev->tss[s][HX_D3DTSS_MAGFILTER]     = HX_D3DTFG_POINT;
        dev->tss[s][HX_D3DTSS_MINFILTER]     = HX_D3DTFN_POINT;
        dev->tss[s][HX_D3DTSS_MIPFILTER]     = HX_D3DTFP_NONE;
    }
}

/* ============================================================================
 * IDirect3DVertexBuffer7 Implementation
 * ============================================================================ */
static uint32_t HX_STDCALL vb7_qi(HX_ID3DVB7 *pThis, const hx_guid_t *riid, void **ppv) {
    if (!ppv || !riid) return HX_E_INVALIDARG;
    if (hx_d3d_guid_eq(riid, &HX_IID_IUnknown) ||
        hx_d3d_guid_eq(riid, &HX_IID_IDirect3DVertexBuffer7)) {
        *ppv = pThis;
        pThis->lpVtbl->AddRef(pThis);
        return HX_S_OK;
    }
    *ppv = HX_NULL;
    return HX_E_NOINTERFACE;
}

static uint32_t HX_STDCALL vb7_addref(HX_ID3DVB7 *pThis) {
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pThis;
    return ++vb->ref_count;
}

static uint32_t HX_STDCALL vb7_release(HX_ID3DVB7 *pThis) {
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pThis;
    uint32_t rc = --vb->ref_count;
    if (rc == 0u) {
        if (vb->data) VirtualFree(vb->data, 0u, HX_MEM_RELEASE);
        VirtualFree(vb, 0u, HX_MEM_RELEASE);
    }
    return rc;
}

static uint32_t HX_STDCALL vb7_lock(HX_ID3DVB7 *pThis, uint32_t flags, void **ppData, uint32_t *pSize) {
    (void)flags;
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pThis;
    if (!ppData) return HX_E_INVALIDARG;
    *ppData = vb->data;
    if (pSize) *pSize = vb->byte_size;
    vb->locked = 1u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL vb7_unlock(HX_ID3DVB7 *pThis) {
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pThis;
    vb->locked = 0u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL vb7_process_vertices(HX_ID3DVB7 *pThis, uint32_t vop,
                                                uint32_t dstIdx, uint32_t count,
                                                HX_ID3DVB7 *pSrcVB, uint32_t srcIdx,
                                                HX_ID3DDEVICE7 *pDev, uint32_t flags) {
    (void)vop; (void)flags;
    HX_D3D7_VB *dst = (HX_D3D7_VB *)pThis;
    HX_D3D7_VB *src = (HX_D3D7_VB *)pSrcVB;
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pDev;
    if (!dst || !src || !dev || !dst->data || !src->data) return HX_E_INVALIDARG;
    if (srcIdx + count > src->desc.dwNumVertices || dstIdx + count > dst->desc.dwNumVertices) {
        return HX_E_INVALIDARG;
    }

    uint32_t done = 0u;
    while (done < count) {
        uint32_t chunk = count - done;
        if (chunk > dev->cvert_cap) chunk = dev->cvert_cap;
        hx_d3d7_tnl_batch(dev, src->desc.dwFVF, src->data, src->stride, HX_NULL,
                          srcIdx + done, chunk, dev->cvert_buf);
        for (uint32_t i = 0u; i < chunk; i++) {
            hx_d3d7_cvert_to_tlvert(dev, &dev->cvert_buf[i], dst->desc.dwFVF,
                                    dst->data + (dstIdx + done + i) * dst->stride);
        }
        done += chunk;
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL vb7_get_desc(HX_ID3DVB7 *pThis, HX_D3DVERTEXBUFFERDESC *pDesc) {
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pThis;
    if (!pDesc) return HX_E_INVALIDARG;
    *pDesc = vb->desc;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL vb7_optimize(HX_ID3DVB7 *pThis, HX_ID3DDEVICE7 *pDev, uint32_t flags) {
    (void)pThis; (void)pDev; (void)flags;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL vb7_process_strided(HX_ID3DVB7 *pThis, uint32_t vop,
                                               uint32_t dstIdx, uint32_t count,
                                               HX_D3DDRAWPRIMITIVESTRIDEDDATA *pData,
                                               uint32_t fvf, HX_ID3DDEVICE7 *pDev, uint32_t flags) {
    (void)vop; (void)flags;
    HX_D3D7_VB *dst = (HX_D3D7_VB *)pThis;
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pDev;
    if (!dst || !pData || !dev || !dst->data) return HX_E_INVALIDARG;
    if (dstIdx + count > dst->desc.dwNumVertices) return HX_E_INVALIDARG;

    uint32_t done = 0u;
    while (done < count) {
        uint32_t chunk = count - done;
        if (chunk > dev->cvert_cap) chunk = dev->cvert_cap;
        hx_d3d7_tnl_batch(dev, fvf, HX_NULL, 0u, pData, done, chunk, dev->cvert_buf);
        for (uint32_t i = 0u; i < chunk; i++) {
            hx_d3d7_cvert_to_tlvert(dev, &dev->cvert_buf[i], dst->desc.dwFVF,
                                    dst->data + (dstIdx + done + i) * dst->stride);
        }
        done += chunk;
    }
    return HX_D3D_OK;
}

static const HX_ID3DVB7_VTBL g_vb7_vtbl = {
    vb7_qi, vb7_addref, vb7_release,
    vb7_lock, vb7_unlock, vb7_process_vertices,
    vb7_get_desc, vb7_optimize, vb7_process_strided
};

/* ============================================================================
 * IDirect3DDevice7 Implementation (49 slots)
 * ============================================================================ */
static uint32_t HX_STDCALL dev7_qi(HX_ID3DDEVICE7 *pThis, const hx_guid_t *riid, void **ppv) {
    if (!ppv || !riid) return HX_E_INVALIDARG;
    if (hx_d3d_guid_eq(riid, &HX_IID_IUnknown) ||
        hx_d3d_guid_eq(riid, &HX_IID_IDirect3DDevice7)) {
        *ppv = pThis;
        pThis->lpVtbl->AddRef(pThis);
        return HX_S_OK;
    }
    *ppv = HX_NULL;
    return HX_E_NOINTERFACE;
}

static uint32_t HX_STDCALL dev7_addref(HX_ID3DDEVICE7 *pThis) {
    return ++((HX_D3D7_DEVICE *)pThis)->ref_count;
}

static void sb_clear_slot(HX_D3D7_STATEBLOCK *sb) {
    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        if ((sb->tex_mask & (1u << s)) && sb->textures[s]) {
            sb->textures[s]->lpVtbl->Release(sb->textures[s]);
            sb->textures[s] = HX_NULL;
        }
    }
    hx_d3d_memset(sb, 0u, sizeof(*sb));
}

static uint32_t sb_ensure_pool(HX_D3D7_DEVICE *dev) {
    if (dev->stateblocks) return 1u;
    dev->stateblocks = (HX_D3D7_STATEBLOCK *)VirtualAlloc(
        HX_NULL, HX_D3D7_MAX_STATEBLOCKS * sizeof(HX_D3D7_STATEBLOCK),
        HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!dev->stateblocks) return 0u;
    hx_d3d_memset(dev->stateblocks, 0u, HX_D3D7_MAX_STATEBLOCKS * sizeof(HX_D3D7_STATEBLOCK));
    return 1u;
}

static uint32_t sb_alloc_slot(HX_D3D7_DEVICE *dev) {
    if (!sb_ensure_pool(dev)) return 0u;
    for (uint32_t i = 0u; i < HX_D3D7_MAX_STATEBLOCKS; i++) {
        if (!dev->stateblocks[i].used) {
            hx_d3d_memset(&dev->stateblocks[i], 0u, sizeof(HX_D3D7_STATEBLOCK));
            dev->stateblocks[i].used = 1u;
            return i + 1u;
        }
    }
    return 0u;
}

static HX_D3D7_STATEBLOCK *sb_get_active(HX_D3D7_DEVICE *dev) {
    if (!dev->stateblocks || dev->recording_sb == 0u || dev->recording_sb > HX_D3D7_MAX_STATEBLOCKS) {
        return HX_NULL;
    }
    HX_D3D7_STATEBLOCK *sb = &dev->stateblocks[dev->recording_sb - 1u];
    return sb->used ? sb : HX_NULL;
}

static uint32_t sb_is_pixel_rs(uint32_t type) {
    switch (type) {
        case HX_D3DRS_ZENABLE:
        case HX_D3DRS_FILLMODE:
        case HX_D3DRS_SHADEMODE:
        case HX_D3DRS_ZWRITEENABLE:
        case HX_D3DRS_ALPHATESTENABLE:
        case HX_D3DRS_LASTPIXEL:
        case HX_D3DRS_SRCBLEND:
        case HX_D3DRS_DESTBLEND:
        case HX_D3DRS_ZFUNC:
        case HX_D3DRS_ALPHAREF:
        case HX_D3DRS_ALPHAFUNC:
        case HX_D3DRS_DITHERENABLE:
        case HX_D3DRS_ALPHABLENDENABLE:
        case HX_D3DRS_FOGENABLE:
        case HX_D3DRS_SPECULARENABLE:
        case HX_D3DRS_FOGCOLOR:
        case HX_D3DRS_FOGTABLEMODE:
        case HX_D3DRS_FOGSTART:
        case HX_D3DRS_FOGEND:
        case HX_D3DRS_FOGDENSITY:
        case HX_D3DRS_COLORKEYENABLE:
        case HX_D3DRS_ZBIAS:
        case HX_D3DRS_STENCILENABLE:
        case HX_D3DRS_STENCILFAIL:
        case HX_D3DRS_STENCILZFAIL:
        case HX_D3DRS_STENCILPASS:
        case HX_D3DRS_STENCILFUNC:
        case HX_D3DRS_STENCILREF:
        case HX_D3DRS_STENCILMASK:
        case HX_D3DRS_STENCILWRITEMASK:
        case HX_D3DRS_TEXTUREFACTOR:
        case HX_D3DRS_COLORKEYBLENDENABLE:
            return 1u;
        default:
            return 0u;
    }
}

static uint32_t sb_is_vertex_rs(uint32_t type) {
    switch (type) {
        case HX_D3DRS_SHADEMODE:
        case HX_D3DRS_CULLMODE:
        case HX_D3DRS_FOGENABLE:
        case HX_D3DRS_SPECULARENABLE:
        case HX_D3DRS_FOGVERTEXMODE:
        case HX_D3DRS_FOGSTART:
        case HX_D3DRS_FOGEND:
        case HX_D3DRS_FOGDENSITY:
        case HX_D3DRS_RANGEFOGENABLE:
        case HX_D3DRS_CLIPPING:
        case HX_D3DRS_LIGHTING:
        case HX_D3DRS_AMBIENT:
        case HX_D3DRS_COLORVERTEX:
        case HX_D3DRS_LOCALVIEWER:
        case HX_D3DRS_NORMALIZENORMALS:
        case HX_D3DRS_DIFFUSEMATERIALSOURCE:
        case HX_D3DRS_SPECULARMATERIALSOURCE:
        case HX_D3DRS_AMBIENTMATERIALSOURCE:
        case HX_D3DRS_EMISSIVEMATERIALSOURCE:
        case HX_D3DRS_CLIPPLANEENABLE:
            return 1u;
        default:
            return 0u;
    }
}

static uint32_t HX_STDCALL dev7_release(HX_ID3DDEVICE7 *pThis) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    uint32_t rc = --dev->ref_count;
    if (rc == 0u) {
        if (dev->in_scene) {
            unlock_textures(dev);
            unlock_rt(dev);
            dev->in_scene = 0u;
        }
        if (dev->stateblocks) {
            for (uint32_t i = 0u; i < HX_D3D7_MAX_STATEBLOCKS; i++) {
                if (dev->stateblocks[i].used) sb_clear_slot(&dev->stateblocks[i]);
            }
            VirtualFree(dev->stateblocks, 0u, HX_MEM_RELEASE);
            dev->stateblocks = HX_NULL;
        }
        for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
            if (dev->textures[s]) {
                dev->textures[s]->lpVtbl->Release(dev->textures[s]);
                dev->textures[s] = HX_NULL;
            }
            if (dev->s3tc_buf[s]) {
                VirtualFree(dev->s3tc_buf[s], 0u, HX_MEM_RELEASE);
                dev->s3tc_buf[s] = HX_NULL;
                dev->s3tc_cap[s] = 0u;
            }
        }
        if (dev->rt.zb_surf) dev->rt.zb_surf->lpVtbl->Release(dev->rt.zb_surf);
        if (dev->rt.rt_surf) dev->rt.rt_surf->lpVtbl->Release(dev->rt.rt_surf);
        if (dev->backend && dev->backend->destroy) dev->backend->destroy(dev);
        if (dev->cvert_buf) VirtualFree(dev->cvert_buf, 0u, HX_MEM_RELEASE);
        VirtualFree(dev, 0u, HX_MEM_RELEASE);
    }
    return rc;
}

static uint32_t hx_d3d_env_mode(void) {
    /* 0=auto, 1=sw, 2=v2, 3=nv11 */
    char buf[16];
    uint32_t n = GetEnvironmentVariableA("HX_D3D", buf, sizeof(buf));
    if (n == 2u) {
        char c0 = (buf[0] >= 'A' && buf[0] <= 'Z') ? (char)(buf[0] + 32) : buf[0];
        char c1 = (buf[1] >= 'A' && buf[1] <= 'Z') ? (char)(buf[1] + 32) : buf[1];
        if (c0 == 's' && c1 == 'w') return 1u;
        if (c0 == 'v' && c1 == '2') return 2u;
    } else if (n == 4u) {
        char c0 = (buf[0] >= 'A' && buf[0] <= 'Z') ? (char)(buf[0] + 32) : buf[0];
        char c1 = (buf[1] >= 'A' && buf[1] <= 'Z') ? (char)(buf[1] + 32) : buf[1];
        if (c0 == 'n' && c1 == 'v' && buf[2] == '1' && buf[3] == '1') return 3u;
    }
    return 0u;
}

static uint32_t HX_STDCALL dev7_get_caps(HX_ID3DDEVICE7 *pThis, HX_D3DDEVICEDESC7 *pDesc) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!pDesc) return HX_E_INVALIDARG;
    if (dev->backend && dev->backend->backend_id == HX_D3D7_BACKEND_VOODOO2) {
        hx_d3d7_v2_fill_devdesc7(pDesc);
    } else if (dev->backend && dev->backend->backend_id == HX_D3D7_BACKEND_NV11) {
        uint32_t as_tnl = hx_d3d_guid_eq(&dev->dev_guid, &HX_IID_IDirect3DTnLHalDevice);
        hx_d3d7_nv11_fill_devdesc7(pDesc, as_tnl);
    } else {
        fill_sw_devdesc7(pDesc);
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_enum_tex_fmts(HX_ID3DDEVICE7 *pThis, HX_D3DENUMPIXELFORMATSCALLBACK cb, void *ctx) {
    (void)pThis;
    if (!cb) return HX_E_INVALIDARG;
    static const HX_DDPIXELFORMAT fmts[8] = {
        { 32u, HX_DDPF_RGB, 0u, 16u, 0xF800u, 0x07E0u, 0x001Fu, 0x0000u }, /* RGB565 */
        { 32u, HX_DDPF_RGB | HX_DDPF_ALPHAPIXELS, 0u, 16u, 0x7C00u, 0x03E0u, 0x001Fu, 0x8000u }, /* ARGB1555 */
        { 32u, HX_DDPF_RGB | HX_DDPF_ALPHAPIXELS, 0u, 16u, 0x0F00u, 0x00F0u, 0x000Fu, 0xF000u }, /* ARGB4444 */
        { 32u, HX_DDPF_RGB, 0u, 32u, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0x00000000u }, /* XRGB8888 */
        { 32u, HX_DDPF_RGB | HX_DDPF_ALPHAPIXELS, 0u, 32u, 0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0xFF000000u }, /* ARGB8888 */
        { 32u, HX_DDPF_FOURCC, HX_FOURCC_DXT1, 0u, 0u, 0u, 0u, 0u }, /* DXT1 */
        { 32u, HX_DDPF_FOURCC, HX_FOURCC_DXT3, 0u, 0u, 0u, 0u, 0u }, /* DXT3 */
        { 32u, HX_DDPF_FOURCC, HX_FOURCC_DXT5, 0u, 0u, 0u, 0u, 0u }  /* DXT5 */
    };
    for (uint32_t i = 0u; i < 8u; i++) {
        HX_DDPIXELFORMAT pf = fmts[i];
        if (cb(&pf, ctx) == HX_D3DENUMRET_CANCEL) break;
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_begin_scene(HX_ID3DDEVICE7 *pThis) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (dev->in_scene) return HX_D3DERR_SCENE_IN_SCENE;
    if (dev->backend->backend_id == HX_D3D7_BACKEND_SW_RGB) {
        if (lock_rt(dev) != HX_D3D_OK) return HX_E_FAIL;
    }
    dev->in_scene = 1u;
    dev->tex_dirty = 1u;
    return dev->backend->begin_scene(dev);
}

static uint32_t HX_STDCALL dev7_end_scene(HX_ID3DDEVICE7 *pThis) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!dev->in_scene) return HX_D3DERR_SCENE_NOT_IN_SCENE;
    uint32_t hr = dev->backend->end_scene(dev);
    unlock_textures(dev);
    if (dev->backend->backend_id == HX_D3D7_BACKEND_SW_RGB) {
        unlock_rt(dev);
    }
    dev->in_scene = 0u;
    dev->stats.frame_count++;
    return hr;
}

static uint32_t HX_STDCALL dev7_get_d3d(HX_ID3DDEVICE7 *pThis, HX_ID3D7 **ppD3D) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!ppD3D) return HX_E_INVALIDARG;
    *ppD3D = (HX_ID3D7 *)dev->d3d7;
    dev->d3d7->lpVtbl->AddRef((HX_ID3D7 *)dev->d3d7);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_rt(HX_ID3DDEVICE7 *pThis, HX_DDS7 *pSurf, uint32_t dwFlags) {
    (void)dwFlags;
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!pSurf) return HX_E_INVALIDARG;
    attach_render_target(dev, pSurf);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_rt(HX_ID3DDEVICE7 *pThis, HX_DDS7 **ppSurf) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!ppSurf) return HX_E_INVALIDARG;
    *ppSurf = dev->rt.rt_surf;
    if (dev->rt.rt_surf) dev->rt.rt_surf->lpVtbl->AddRef(dev->rt.rt_surf);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_clear(HX_ID3DDEVICE7 *pThis, uint32_t count, HX_D3DRECT *rects,
                                      uint32_t flags, HX_D3DCOLOR color, float z, uint32_t stencil) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    uint32_t temp_lock = 0u;
    if (dev->backend->backend_id == HX_D3D7_BACKEND_SW_RGB && !dev->rt.rt_locked) {
        if (lock_rt(dev) != HX_D3D_OK) return HX_E_FAIL;
        temp_lock = 1u;
    }
    uint32_t hr = dev->backend->clear(dev, count, rects, flags, color, z, stencil);
    if (temp_lock) unlock_rt(dev);
    dev->stats.clear_calls++;
    return hr;
}

static uint32_t HX_STDCALL dev7_set_transform(HX_ID3DDEVICE7 *pThis, uint32_t state, HX_D3DMATRIX *m) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!m) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
    if (sb) {
        if (state == HX_D3DTS_WORLD)           { sb->mat_world = *m; sb->xform_mask |= 1u; }
        else if (state == HX_D3DTS_VIEW)       { sb->mat_view  = *m; sb->xform_mask |= 2u; }
        else if (state == HX_D3DTS_PROJECTION) { sb->mat_proj  = *m; sb->xform_mask |= 4u; }
        return HX_D3D_OK;
    }
    if (state == HX_D3DTS_WORLD)           dev->mat_world = *m;
    else if (state == HX_D3DTS_VIEW)       dev->mat_view  = *m;
    else if (state == HX_D3DTS_PROJECTION) dev->mat_proj  = *m;
    else return HX_D3D_OK;
    dev->mat_dirty = 1u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_transform(HX_ID3DDEVICE7 *pThis, uint32_t state, HX_D3DMATRIX *m) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!m) return HX_E_INVALIDARG;
    if (state == HX_D3DTS_WORLD)           *m = dev->mat_world;
    else if (state == HX_D3DTS_VIEW)       *m = dev->mat_view;
    else if (state == HX_D3DTS_PROJECTION) *m = dev->mat_proj;
    else hx_d3d7_mat4_identity(m);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_viewport(HX_ID3DDEVICE7 *pThis, HX_D3DVIEWPORT7 *data) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!data) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
    if (sb) { sb->vp = *data; sb->has_vp = 1u; return HX_D3D_OK; }
    dev->vp = *data;
    if (dev->backend->on_state_dirty) dev->backend->on_state_dirty(dev);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_mul_transform(HX_ID3DDEVICE7 *pThis, uint32_t state, HX_D3DMATRIX *m) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!m) return HX_E_INVALIDARG;
    HX_D3DMATRIX *dst = HX_NULL;
    if (state == HX_D3DTS_WORLD)           dst = &dev->mat_world;
    else if (state == HX_D3DTS_VIEW)       dst = &dev->mat_view;
    else if (state == HX_D3DTS_PROJECTION) dst = &dev->mat_proj;
    else return HX_D3D_OK;
    if (dev->use_sse1) hx_d3d7_mat4_mul_sse1(dst, m, dst);
    else               hx_d3d7_mat4_mul_scalar(dst, m, dst);
    dev->mat_dirty = 1u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_viewport(HX_ID3DDEVICE7 *pThis, HX_D3DVIEWPORT7 *data) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!data) return HX_E_INVALIDARG;
    *data = dev->vp;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_material(HX_ID3DDEVICE7 *pThis, HX_D3DMATERIAL7 *data) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!data) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
    if (sb) { sb->material = *data; sb->has_mat = 1u; return HX_D3D_OK; }
    dev->material = *data;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_material(HX_ID3DDEVICE7 *pThis, HX_D3DMATERIAL7 *data) {
    if (!data) return HX_E_INVALIDARG;
    *data = ((HX_D3D7_DEVICE *)pThis)->material;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_light(HX_ID3DDEVICE7 *pThis, uint32_t idx, HX_D3DLIGHT7 *data) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!data || idx >= HX_D3D7_MAX_LIGHTS) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
    if (sb) { sb->lights[idx] = *data; sb->light_mask |= (1u << idx); return HX_D3D_OK; }
    dev->lights[idx] = *data;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_light(HX_ID3DDEVICE7 *pThis, uint32_t idx, HX_D3DLIGHT7 *data) {
    if (!data || idx >= HX_D3D7_MAX_LIGHTS) return HX_E_INVALIDARG;
    *data = ((HX_D3D7_DEVICE *)pThis)->lights[idx];
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_rs(HX_ID3DDEVICE7 *pThis, uint32_t type, uint32_t val) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (type < HX_D3DRS_MAX) {
        HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
        if (sb) {
            sb->rs[type] = val;
            sb->rs_mask[type >> 5] |= (1u << (type & 31u));
            if (type == HX_D3DRS_TEXTUREADDRESS) {
                sb->tss[0][HX_D3DTSS_ADDRESSU] = val;
                sb->tss[0][HX_D3DTSS_ADDRESSV] = val;
                sb->tss_mask[0] |= (1u << HX_D3DTSS_ADDRESSU) | (1u << HX_D3DTSS_ADDRESSV);
            }
            return HX_D3D_OK;
        }
        dev->rs[type] = val;
        if (type == HX_D3DRS_TEXTUREADDRESS) {
            dev->tss[0][HX_D3DTSS_ADDRESSU] = val;
            dev->tss[0][HX_D3DTSS_ADDRESSV] = val;
        }
        if (dev->backend->on_state_dirty) dev->backend->on_state_dirty(dev);
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_rs(HX_ID3DDEVICE7 *pThis, uint32_t type, uint32_t *pVal) {
    if (!pVal) return HX_E_INVALIDARG;
    *pVal = (type < HX_D3DRS_MAX) ? ((HX_D3D7_DEVICE *)pThis)->rs[type] : 0u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_begin_sb(HX_ID3DDEVICE7 *pThis) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (dev->recording_sb != 0u) return HX_E_FAIL;
    uint32_t slot = sb_alloc_slot(dev);
    if (slot == 0u) return HX_E_OUTOFMEMORY;
    dev->recording_sb = slot;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_end_sb(HX_ID3DDEVICE7 *pThis, uint32_t *pHandle) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!pHandle) return HX_E_INVALIDARG;
    if (dev->recording_sb == 0u) return HX_E_FAIL;
    *pHandle = dev->recording_sb;
    dev->recording_sb = 0u;
    return HX_D3D_OK;
}
static uint32_t HX_STDCALL dev7_preload(HX_ID3DDEVICE7 *pThis, HX_DDS7 *s) { (void)pThis; (void)s; return HX_D3D_OK; }

static uint32_t draw_common(HX_D3D7_DEVICE *dev, uint32_t primType, uint32_t fvf,
                            const uint8_t *verts, uint32_t vertCount,
                            const HX_D3DDRAWPRIMITIVESTRIDEDDATA *strided,
                            const uint16_t *indices, uint32_t idxCount) {
    if (!dev->in_scene) return HX_D3DERR_SCENE_NOT_IN_SCENE;
    if (vertCount == 0u || (!verts && !strided)) return HX_E_INVALIDARG;
    if (vertCount > dev->cvert_cap) vertCount = dev->cvert_cap;

    sync_textures(dev);

    uint32_t stride = strided ? 0u : hx_d3d_fvf_stride(fvf);
    uint32_t is_pre = ((fvf & HX_D3DFVF_POSITION_MASK) == HX_D3DFVF_XYZRHW) ? 1u : 0u;

    hx_d3d7_tnl_batch(dev, fvf, verts, stride, strided, 0u, vertCount, dev->cvert_buf);
    hx_d3d7_draw_primitives(dev, primType, dev->cvert_buf, vertCount, indices, idxCount, is_pre);
    dev->stats.draw_calls++;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_draw_prim(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf,
                                          void *verts, uint32_t vertCount, uint32_t flags) {
    (void)flags;
    return draw_common((HX_D3D7_DEVICE *)pThis, primType, fvf, (const uint8_t *)verts,
                       vertCount, HX_NULL, HX_NULL, 0u);
}

static uint32_t HX_STDCALL dev7_draw_indexed_prim(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf,
                                                  void *verts, uint32_t vertCount,
                                                  uint16_t *indices, uint32_t idxCount, uint32_t flags) {
    (void)flags;
    if (!indices || idxCount == 0u) return HX_E_INVALIDARG;
    return draw_common((HX_D3D7_DEVICE *)pThis, primType, fvf, (const uint8_t *)verts,
                       vertCount, HX_NULL, indices, idxCount);
}

static uint32_t HX_STDCALL dev7_set_clip_status(HX_ID3DDEVICE7 *pThis, HX_D3DCLIPSTATUS *p) {
    if (!p) return HX_E_INVALIDARG;
    ((HX_D3D7_DEVICE *)pThis)->clip_status = *p;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_clip_status(HX_ID3DDEVICE7 *pThis, HX_D3DCLIPSTATUS *p) {
    if (!p) return HX_E_INVALIDARG;
    *p = ((HX_D3D7_DEVICE *)pThis)->clip_status;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_draw_prim_strided(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf,
                                                  HX_D3DDRAWPRIMITIVESTRIDEDDATA *pStrided,
                                                  uint32_t vertCount, uint32_t flags) {
    (void)flags;
    return draw_common((HX_D3D7_DEVICE *)pThis, primType, fvf, HX_NULL,
                       vertCount, pStrided, HX_NULL, 0u);
}

static uint32_t HX_STDCALL dev7_draw_indexed_strided(HX_ID3DDEVICE7 *pThis, uint32_t primType, uint32_t fvf,
                                                     HX_D3DDRAWPRIMITIVESTRIDEDDATA *pStrided,
                                                     uint32_t vertCount, uint16_t *indices, uint32_t idxCount,
                                                     uint32_t flags) {
    (void)flags;
    if (!indices || idxCount == 0u) return HX_E_INVALIDARG;
    return draw_common((HX_D3D7_DEVICE *)pThis, primType, fvf, HX_NULL,
                       vertCount, pStrided, indices, idxCount);
}

static uint32_t HX_STDCALL dev7_draw_prim_vb(HX_ID3DDEVICE7 *pThis, uint32_t primType,
                                             HX_ID3DVB7 *pVB, uint32_t startVert, uint32_t vertCount,
                                             uint32_t flags) {
    (void)flags;
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pVB;
    if (!vb || !vb->data || startVert + vertCount > vb->desc.dwNumVertices) return HX_E_INVALIDARG;
    return draw_common((HX_D3D7_DEVICE *)pThis, primType, vb->desc.dwFVF,
                       vb->data + startVert * vb->stride, vertCount, HX_NULL, HX_NULL, 0u);
}

static uint32_t HX_STDCALL dev7_draw_indexed_vb(HX_ID3DDEVICE7 *pThis, uint32_t primType,
                                                HX_ID3DVB7 *pVB, uint32_t startVert, uint32_t vertCount,
                                                uint16_t *indices, uint32_t idxCount, uint32_t flags) {
    (void)flags;
    HX_D3D7_VB *vb = (HX_D3D7_VB *)pVB;
    if (!vb || !vb->data || !indices || idxCount == 0u) return HX_E_INVALIDARG;
    if (startVert + vertCount > vb->desc.dwNumVertices) return HX_E_INVALIDARG;
    return draw_common((HX_D3D7_DEVICE *)pThis, primType, vb->desc.dwFVF,
                       vb->data + startVert * vb->stride, vertCount, HX_NULL, indices, idxCount);
}

static uint32_t HX_STDCALL dev7_compute_sphere_vis(HX_ID3DDEVICE7 *pThis, HX_D3DVECTOR *centers,
                                                   float *radii, uint32_t count, uint32_t flags, uint32_t *ret) {
    (void)pThis; (void)centers; (void)radii; (void)flags;
    if (!ret) return HX_E_INVALIDARG;
    for (uint32_t i = 0u; i < count; i++) ret[i] = 0u; /* inside frustum */
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_texture(HX_ID3DDEVICE7 *pThis, uint32_t stage, HX_DDS7 **ppSurf) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!ppSurf || stage >= HX_D3D7_MAX_STAGES) return HX_E_INVALIDARG;
    *ppSurf = dev->textures[stage];
    if (dev->textures[stage]) dev->textures[stage]->lpVtbl->AddRef(dev->textures[stage]);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_texture(HX_ID3DDEVICE7 *pThis, uint32_t stage, HX_DDS7 *pSurf) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (stage >= HX_D3D7_MAX_STAGES) return HX_D3D_OK;
    HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
    if (sb) {
        if (sb->textures[stage] != pSurf) {
            if (sb->textures[stage]) sb->textures[stage]->lpVtbl->Release(sb->textures[stage]);
            sb->textures[stage] = pSurf;
            if (pSurf) pSurf->lpVtbl->AddRef(pSurf);
        }
        sb->tex_mask |= (1u << stage);
        return HX_D3D_OK;
    }
    if (dev->textures[stage] != pSurf) {
        if (dev->textures[stage]) dev->textures[stage]->lpVtbl->Release(dev->textures[stage]);
        dev->textures[stage] = pSurf;
        if (pSurf) pSurf->lpVtbl->AddRef(pSurf);
        dev->tex_dirty = 1u;
        dev->stats.tex_binds++;
        if (dev->backend->on_state_dirty) dev->backend->on_state_dirty(dev);
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_tss(HX_ID3DDEVICE7 *pThis, uint32_t stage, uint32_t type, uint32_t *pVal) {
    if (!pVal || stage >= HX_D3D7_MAX_STAGES || type >= HX_D3DTSS_MAX) return HX_E_INVALIDARG;
    *pVal = ((HX_D3D7_DEVICE *)pThis)->tss[stage][type];
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_tss(HX_ID3DDEVICE7 *pThis, uint32_t stage, uint32_t type, uint32_t val) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (stage < HX_D3D7_MAX_STAGES && type < HX_D3DTSS_MAX) {
        HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
        if (sb) {
            if (type == HX_D3DTSS_ADDRESS) {
                sb->tss[stage][HX_D3DTSS_ADDRESSU] = val;
                sb->tss[stage][HX_D3DTSS_ADDRESSV] = val;
                sb->tss_mask[stage] |= (1u << HX_D3DTSS_ADDRESSU) | (1u << HX_D3DTSS_ADDRESSV);
            } else {
                sb->tss[stage][type] = val;
                sb->tss_mask[stage] |= (1u << type);
            }
            return HX_D3D_OK;
        }
        if (type == HX_D3DTSS_ADDRESS) {
            dev->tss[stage][HX_D3DTSS_ADDRESSU] = val;
            dev->tss[stage][HX_D3DTSS_ADDRESSV] = val;
        } else {
            dev->tss[stage][type] = val;
        }
        if (dev->backend->on_state_dirty) dev->backend->on_state_dirty(dev);
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_validate(HX_ID3DDEVICE7 *pThis, uint32_t *pPasses) {
    (void)pThis;
    if (pPasses) *pPasses = 1u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_apply_sb(HX_ID3DDEVICE7 *pThis, uint32_t h) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!dev->stateblocks || h == 0u || h > HX_D3D7_MAX_STATEBLOCKS) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = &dev->stateblocks[h - 1u];
    if (!sb->used) return HX_E_INVALIDARG;

    uint32_t dirty = 0u;
    for (uint32_t i = 0u; i < HX_D3DRS_MAX; i++) {
        if (sb->rs_mask[i >> 5] & (1u << (i & 31u))) {
            dev->rs[i] = sb->rs[i];
            dirty = 1u;
        }
    }
    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        for (uint32_t t = 0u; t < HX_D3DTSS_MAX; t++) {
            if (sb->tss_mask[s] & (1u << t)) {
                dev->tss[s][t] = sb->tss[s][t];
                dirty = 1u;
            }
        }
        if (sb->tex_mask & (1u << s)) {
            HX_DDS7 *ns = sb->textures[s];
            if (dev->textures[s] != ns) {
                if (dev->textures[s]) dev->textures[s]->lpVtbl->Release(dev->textures[s]);
                dev->textures[s] = ns;
                if (ns) ns->lpVtbl->AddRef(ns);
                dev->tex_dirty = 1u;
                dirty = 1u;
            }
        }
    }
    if (sb->xform_mask & 1u) { dev->mat_world = sb->mat_world; dev->mat_dirty = 1u; }
    if (sb->xform_mask & 2u) { dev->mat_view  = sb->mat_view;  dev->mat_dirty = 1u; }
    if (sb->xform_mask & 4u) { dev->mat_proj  = sb->mat_proj;  dev->mat_dirty = 1u; }
    if (sb->has_vp)  { dev->vp = sb->vp; dirty = 1u; }
    if (sb->has_mat) { dev->material = sb->material; }
    for (uint32_t l = 0u; l < HX_D3D7_MAX_LIGHTS; l++) {
        if (sb->light_mask & (1u << l))    dev->lights[l] = sb->lights[l];
        if (sb->light_en_mask & (1u << l)) dev->light_enabled[l] = sb->light_enabled[l];
    }
    if (dirty && dev->backend->on_state_dirty) dev->backend->on_state_dirty(dev);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_capture_sb(HX_ID3DDEVICE7 *pThis, uint32_t h) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!dev->stateblocks || h == 0u || h > HX_D3D7_MAX_STATEBLOCKS) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = &dev->stateblocks[h - 1u];
    if (!sb->used) return HX_E_INVALIDARG;

    for (uint32_t i = 0u; i < HX_D3DRS_MAX; i++) {
        if (sb->rs_mask[i >> 5] & (1u << (i & 31u))) sb->rs[i] = dev->rs[i];
    }
    for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
        for (uint32_t t = 0u; t < HX_D3DTSS_MAX; t++) {
            if (sb->tss_mask[s] & (1u << t)) sb->tss[s][t] = dev->tss[s][t];
        }
        if (sb->tex_mask & (1u << s)) {
            HX_DDS7 *ns = dev->textures[s];
            if (sb->textures[s] != ns) {
                if (sb->textures[s]) sb->textures[s]->lpVtbl->Release(sb->textures[s]);
                sb->textures[s] = ns;
                if (ns) ns->lpVtbl->AddRef(ns);
            }
        }
    }
    if (sb->xform_mask & 1u) sb->mat_world = dev->mat_world;
    if (sb->xform_mask & 2u) sb->mat_view  = dev->mat_view;
    if (sb->xform_mask & 4u) sb->mat_proj  = dev->mat_proj;
    if (sb->has_vp)  sb->vp = dev->vp;
    if (sb->has_mat) sb->material = dev->material;
    for (uint32_t l = 0u; l < HX_D3D7_MAX_LIGHTS; l++) {
        if (sb->light_mask & (1u << l))    sb->lights[l] = dev->lights[l];
        if (sb->light_en_mask & (1u << l)) sb->light_enabled[l] = dev->light_enabled[l];
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_delete_sb(HX_ID3DDEVICE7 *pThis, uint32_t h) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!dev->stateblocks || h == 0u || h > HX_D3D7_MAX_STATEBLOCKS) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = &dev->stateblocks[h - 1u];
    if (!sb->used) return HX_E_INVALIDARG;
    if (dev->recording_sb == h) dev->recording_sb = 0u;
    sb_clear_slot(sb);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_create_sb(HX_ID3DDEVICE7 *pThis, uint32_t t, uint32_t *pHandle) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (!pHandle) return HX_E_INVALIDARG;
    if (t != HX_D3DSBT_ALL && t != HX_D3DSBT_PIXELSTATE && t != HX_D3DSBT_VERTEXSTATE) {
        return HX_E_INVALIDARG;
    }
    uint32_t slot = sb_alloc_slot(dev);
    if (slot == 0u) return HX_E_OUTOFMEMORY;
    HX_D3D7_STATEBLOCK *sb = &dev->stateblocks[slot - 1u];

    for (uint32_t i = 0u; i < HX_D3DRS_MAX; i++) {
        uint32_t inc = (t == HX_D3DSBT_ALL) ? 1u :
                       (t == HX_D3DSBT_PIXELSTATE) ? sb_is_pixel_rs(i) : sb_is_vertex_rs(i);
        if (inc) {
            sb->rs_mask[i >> 5] |= (1u << (i & 31u));
            sb->rs[i] = dev->rs[i];
        }
    }
    if (t == HX_D3DSBT_ALL || t == HX_D3DSBT_PIXELSTATE) {
        for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
            for (uint32_t k = 1u; k < HX_D3DTSS_MAX; k++) {
                sb->tss_mask[s] |= (1u << k);
                sb->tss[s][k] = dev->tss[s][k];
            }
        }
    }
    if (t == HX_D3DSBT_ALL) {
        for (uint32_t s = 0u; s < HX_D3D7_MAX_STAGES; s++) {
            sb->tex_mask |= (1u << s);
            sb->textures[s] = dev->textures[s];
            if (sb->textures[s]) sb->textures[s]->lpVtbl->AddRef(sb->textures[s]);
        }
    }
    if (t == HX_D3DSBT_ALL || t == HX_D3DSBT_VERTEXSTATE) {
        sb->xform_mask = 7u;
        sb->mat_world  = dev->mat_world;
        sb->mat_view   = dev->mat_view;
        sb->mat_proj   = dev->mat_proj;
        sb->has_vp     = 1u;
        sb->vp         = dev->vp;
        sb->has_mat    = 1u;
        sb->material   = dev->material;
        for (uint32_t l = 0u; l < HX_D3D7_MAX_LIGHTS; l++) {
            sb->light_mask |= (1u << l);
            sb->lights[l] = dev->lights[l];
            sb->light_en_mask |= (1u << l);
            sb->light_enabled[l] = dev->light_enabled[l];
        }
    }
    *pHandle = slot;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_load(HX_ID3DDEVICE7 *pThis, HX_DDS7 *pDst, HX_D3DPOINT *pDstPt,
                                     HX_DDS7 *pSrc, HX_D3DW32RECT *pSrcRect, uint32_t flags) {
    (void)pThis; (void)flags;
    if (!pDst || !pSrc) return HX_E_INVALIDARG;
    HX_DDSURFACEDESC2 sd, dd;
    hx_d3d_memset(&sd, 0u, sizeof(sd)); sd.dwSize = sizeof(sd);
    hx_d3d_memset(&dd, 0u, sizeof(dd)); dd.dwSize = sizeof(dd);
    if (pSrc->lpVtbl->Lock(pSrc, pSrcRect, &sd, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK) return HX_E_FAIL;
    if (pDst->lpVtbl->Lock(pDst, HX_NULL, &dd, HX_DDLOCK_WAIT, HX_NULL) != HX_DD_OK) {
        pSrc->lpVtbl->Unlock(pSrc, HX_NULL);
        return HX_E_FAIL;
    }
    uint32_t dx = pDstPt ? (uint32_t)pDstPt->x : 0u;
    uint32_t dy = pDstPt ? (uint32_t)pDstPt->y : 0u;
    uint32_t w  = (sd.dwWidth < dd.dwWidth - dx) ? sd.dwWidth : (dd.dwWidth - dx);
    uint32_t h  = (sd.dwHeight < dd.dwHeight - dy) ? sd.dwHeight : (dd.dwHeight - dy);
    uint32_t bpp = sd.ddpfPixelFormat.dwRGBBitCount >> 3;
    if (bpp > 0u && sd.ddpfPixelFormat.dwRGBBitCount == dd.ddpfPixelFormat.dwRGBBitCount) {
        for (uint32_t y = 0u; y < h; y++) {
            hx_d3d_memcpy((uint8_t *)dd.lpSurface + (dy + y) * dd.lPitch + dx * bpp,
                          (const uint8_t *)sd.lpSurface + y * sd.lPitch,
                          w * bpp);
        }
    }
    pDst->lpVtbl->Unlock(pDst, HX_NULL);
    pSrc->lpVtbl->Unlock(pSrc, HX_NULL);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_light_enable(HX_ID3DDEVICE7 *pThis, uint32_t idx, int32_t enable) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (idx >= HX_D3D7_MAX_LIGHTS) return HX_E_INVALIDARG;
    HX_D3D7_STATEBLOCK *sb = sb_get_active(dev);
    if (sb) { sb->light_enabled[idx] = enable ? 1u : 0u; sb->light_en_mask |= (1u << idx); return HX_D3D_OK; }
    dev->light_enabled[idx] = enable ? 1u : 0u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_get_light_enable(HX_ID3DDEVICE7 *pThis, uint32_t idx, int32_t *pEnable) {
    if (!pEnable || idx >= HX_D3D7_MAX_LIGHTS) return HX_E_INVALIDARG;
    *pEnable = (int32_t)((HX_D3D7_DEVICE *)pThis)->light_enabled[idx];
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL dev7_set_clip_plane(HX_ID3DDEVICE7 *pThis, uint32_t i, float *p) { (void)pThis; (void)i; (void)p; return HX_D3D_OK; }
static uint32_t HX_STDCALL dev7_get_clip_plane(HX_ID3DDEVICE7 *pThis, uint32_t i, float *p) { (void)pThis; (void)i; (void)p; return HX_D3D_OK; }

static uint32_t HX_STDCALL dev7_get_info(HX_ID3DDEVICE7 *pThis, uint32_t infoId, void *pInfo, uint32_t infoSize) {
    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)pThis;
    if (dev->backend && dev->backend->get_info) {
        uint32_t hr = dev->backend->get_info(dev, infoId, pInfo, infoSize);
        if (hr != HX_S_FALSE) return hr;
    }
    if (infoId == HX_D3D7_DEVINFOID_STATS && pInfo && infoSize == sizeof(HX_D3D7_STATS)) {
        dev->stats.backend_id      = dev->backend->backend_id;
        dev->stats.sse1_tnl_active = dev->use_sse1;
        dev->stats.vb_count        = dev->d3d7 ? dev->d3d7->vb_created : 0u;
        hx_d3d_memcpy(pInfo, &dev->stats, sizeof(HX_D3D7_STATS));
        return HX_D3D_OK;
    }
    return HX_S_FALSE;
}

static const HX_ID3DDEVICE7_VTBL g_dev7_vtbl = {
    dev7_qi, dev7_addref, dev7_release,
    dev7_get_caps, dev7_enum_tex_fmts,
    dev7_begin_scene, dev7_end_scene, dev7_get_d3d,
    dev7_set_rt, dev7_get_rt, dev7_clear,
    dev7_set_transform, dev7_get_transform,
    dev7_set_viewport, dev7_mul_transform, dev7_get_viewport,
    dev7_set_material, dev7_get_material,
    dev7_set_light, dev7_get_light,
    dev7_set_rs, dev7_get_rs,
    dev7_begin_sb, dev7_end_sb, dev7_preload,
    dev7_draw_prim, dev7_draw_indexed_prim,
    dev7_set_clip_status, dev7_get_clip_status,
    dev7_draw_prim_strided, dev7_draw_indexed_strided,
    dev7_draw_prim_vb, dev7_draw_indexed_vb,
    dev7_compute_sphere_vis,
    dev7_get_texture, dev7_set_texture,
    dev7_get_tss, dev7_set_tss,
    dev7_validate,
    dev7_apply_sb, dev7_capture_sb, dev7_delete_sb, dev7_create_sb,
    dev7_load,
    dev7_light_enable, dev7_get_light_enable,
    dev7_set_clip_plane, dev7_get_clip_plane,
    dev7_get_info
};

/* ============================================================================
 * IDirect3D7 Implementation (8 slots)
 * ============================================================================ */
static uint32_t HX_STDCALL d3d7_qi(HX_ID3D7 *pThis, const hx_guid_t *riid, void **ppv) {
    if (!ppv || !riid) return HX_E_INVALIDARG;
    if (hx_d3d_guid_eq(riid, &HX_IID_IUnknown) ||
        hx_d3d_guid_eq(riid, &HX_IID_IDirect3D7)) {
        *ppv = pThis;
        pThis->lpVtbl->AddRef(pThis);
        return HX_S_OK;
    }
    *ppv = HX_NULL;
    return HX_E_NOINTERFACE;
}

static uint32_t HX_STDCALL d3d7_addref(HX_ID3D7 *pThis) {
    return ++((HX_D3D7_OBJ *)pThis)->ref_count;
}

static uint32_t HX_STDCALL d3d7_release(HX_ID3D7 *pThis) {
    HX_D3D7_OBJ *obj = (HX_D3D7_OBJ *)pThis;
    uint32_t rc = --obj->ref_count;
    if (rc == 0u) {
        VirtualFree(obj, 0u, HX_MEM_RELEASE);
    }
    return rc;
}

static uint32_t HX_STDCALL d3d7_enum_devices(HX_ID3D7 *pThis, HX_D3DENUMDEVICESCALLBACK7 cb, void *ctx) {
    (void)pThis;
    if (!cb) return HX_E_INVALIDARG;
    HX_D3DDEVICEDESC7 desc;
    uint32_t env_mode    = hx_d3d_env_mode();
    uint32_t sw_forced   = (env_mode == 1u) ? 1u : 0u;
    uint32_t v2_forced   = (env_mode == 2u) ? 1u : 0u;
    uint32_t nv11_forced = (env_mode == 3u) ? 1u : 0u;
    uint32_t has_nv11    = hx_d3d7_nv11_is_present();
    uint32_t has_v2      = hx_d3d7_v2_is_present();

    if (!sw_forced && !v2_forced && has_nv11) {
        hx_d3d7_nv11_fill_devdesc7(&desc, 1u);
        if (cb("NVIDIA GeForce2 MX (NV11 Celsius T&L HAL)", "Direct3D T&L HAL", &desc, ctx) == HX_D3DENUMRET_CANCEL) {
            return HX_D3D_OK;
        }
        if (!has_v2 || nv11_forced) {
            hx_d3d7_nv11_fill_devdesc7(&desc, 0u);
            if (cb("NVIDIA GeForce2 MX (NV11 Celsius HAL)", "Direct3D HAL", &desc, ctx) == HX_D3DENUMRET_CANCEL) {
                return HX_D3D_OK;
            }
        }
    }
    if (!sw_forced && !nv11_forced && has_v2) {
        hx_d3d7_v2_fill_devdesc7(&desc);
        if (cb("3dfx Voodoo2 12MB (SST-2 HAL)", "Direct3D HAL", &desc, ctx) == HX_D3DENUMRET_CANCEL) {
            return HX_D3D_OK;
        }
    }
    fill_sw_devdesc7(&desc);
    (void)cb("HX-DOS-X Direct3D7 RGB (Katmai SSE1)", "RGB Emulation", &desc, ctx);
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL d3d7_create_device(HX_ID3D7 *pThis, const hx_guid_t *rclsid,
                                              HX_DDS7 *pSurf, HX_ID3DDEVICE7 **ppDev) {
    HX_D3D7_OBJ *obj = (HX_D3D7_OBJ *)pThis;
    if (!rclsid || !pSurf || !ppDev) return HX_E_INVALIDARG;
    *ppDev = HX_NULL;

    uint32_t env_mode    = hx_d3d_env_mode();
    uint32_t sw_forced   = (env_mode == 1u) ? 1u : 0u;
    uint32_t v2_forced   = (env_mode == 2u) ? 1u : 0u;
    uint32_t nv11_forced = (env_mode == 3u) ? 1u : 0u;

    const HX_D3D7_BACKEND_OPS *ops = HX_NULL;
    if (hx_d3d_guid_eq(rclsid, &HX_IID_IDirect3DTnLHalDevice)) {
        if (sw_forced || v2_forced || !hx_d3d7_nv11_is_active()) {
            return HX_D3DERR_INVALID_DEVICE;
        }
        HX_DDSURFACEDESC2 sd;
        hx_d3d_memset(&sd, 0u, sizeof(sd));
        sd.dwSize = sizeof(sd);
        if (pSurf->lpVtbl->GetSurfaceDesc(pSurf, &sd) != HX_DD_OK) {
            return HX_D3DERR_INVALID_DEVICE;
        }
        uint32_t bpp = sd.ddpfPixelFormat.dwRGBBitCount;
        if (bpp != 16u && bpp != 32u) return HX_D3DERR_INVALID_DEVICE;
        ops = &g_hx_d3d7_nv11_backend;
    } else if (hx_d3d_guid_eq(rclsid, &HX_IID_IDirect3DHALDevice)) {
        if (sw_forced) return HX_D3DERR_INVALID_DEVICE;
        HX_DDSURFACEDESC2 sd;
        hx_d3d_memset(&sd, 0u, sizeof(sd));
        sd.dwSize = sizeof(sd);
        if (pSurf->lpVtbl->GetSurfaceDesc(pSurf, &sd) != HX_DD_OK) {
            return HX_D3DERR_INVALID_DEVICE;
        }
        uint32_t bpp = sd.ddpfPixelFormat.dwRGBBitCount;
        uint32_t v2_res_ok = ((sd.dwWidth == 640u && sd.dwHeight == 480u) ||
                              (sd.dwWidth == 800u && sd.dwHeight == 600u)) &&
                             (bpp == 16u);
        uint32_t nv11_bpp_ok = (bpp == 16u || bpp == 32u);

        if (nv11_forced) {
            if (!hx_d3d7_nv11_is_active() || !nv11_bpp_ok) return HX_D3DERR_INVALID_DEVICE;
            ops = &g_hx_d3d7_nv11_backend;
        } else if (v2_forced) {
            if (!hx_d3d7_v2_is_present() || !v2_res_ok) return HX_D3DERR_INVALID_DEVICE;
            ops = &g_hx_d3d7_v2_backend;
        } else {
            /* Dual-card auto-routing: Voodoo2 for 640x480/800x600@16, else NV11 */
            if (hx_d3d7_v2_is_present() && v2_res_ok) {
                ops = &g_hx_d3d7_v2_backend;
            } else if (hx_d3d7_nv11_is_active() && nv11_bpp_ok) {
                ops = &g_hx_d3d7_nv11_backend;
            } else {
                return HX_D3DERR_INVALID_DEVICE;
            }
        }
    } else if (hx_d3d_guid_eq(rclsid, &HX_IID_IDirect3DRGBDevice) ||
               hx_d3d_guid_eq(rclsid, &HX_IID_IDirect3DRefDevice)) {
        ops = &g_hx_d3d7_sw_backend;
    } else {
        return HX_D3DERR_INVALID_DEVICE;
    }

    HX_D3D7_DEVICE *dev = (HX_D3D7_DEVICE *)VirtualAlloc(
        HX_NULL, sizeof(HX_D3D7_DEVICE), HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!dev) return HX_E_OUTOFMEMORY;

    hx_d3d_memset(dev, 0u, sizeof(*dev));
    dev->cvert_cap = HX_D3D7_BATCH_VERTS;
    dev->cvert_buf = (HX_D3D7_CVERT *)VirtualAlloc(
        HX_NULL, dev->cvert_cap * sizeof(HX_D3D7_CVERT), HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!dev->cvert_buf) {
        VirtualFree(dev, 0u, HX_MEM_RELEASE);
        return HX_E_OUTOFMEMORY;
    }

    dev->lpVtbl    = &g_dev7_vtbl;
    dev->ref_count = 1u;
    dev->d3d7      = obj;
    dev->dev_guid  = *rclsid;
    dev->backend   = ops;
    dev->use_sse1  = hx_d3d7_detect_sse1();

    attach_render_target(dev, pSurf);
    init_default_state(dev);

    if (ops->init) {
        uint32_t hr = ops->init(dev);
        if (hr != HX_D3D_OK) {
            if (dev->rt.zb_surf) dev->rt.zb_surf->lpVtbl->Release(dev->rt.zb_surf);
            if (dev->rt.rt_surf) dev->rt.rt_surf->lpVtbl->Release(dev->rt.rt_surf);
            VirtualFree(dev->cvert_buf, 0u, HX_MEM_RELEASE);
            VirtualFree(dev, 0u, HX_MEM_RELEASE);
            return hr;
        }
    }

    *ppDev = (HX_ID3DDEVICE7 *)dev;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL d3d7_create_vb(HX_ID3D7 *pThis, HX_D3DVERTEXBUFFERDESC *pDesc,
                                          HX_ID3DVB7 **ppVB, uint32_t dwFlags) {
    (void)dwFlags;
    HX_D3D7_OBJ *obj = (HX_D3D7_OBJ *)pThis;
    if (!pDesc || !ppVB || pDesc->dwNumVertices == 0u) return HX_E_INVALIDARG;
    *ppVB = HX_NULL;

    uint32_t stride = hx_d3d_fvf_stride(pDesc->dwFVF);
    if (stride == 0u) return HX_D3DERR_INVALIDVERTEXFORMAT;
    uint32_t byte_size = stride * pDesc->dwNumVertices;

    HX_D3D7_VB *vb = (HX_D3D7_VB *)VirtualAlloc(
        HX_NULL, sizeof(HX_D3D7_VB), HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!vb) return HX_E_OUTOFMEMORY;
    hx_d3d_memset(vb, 0u, sizeof(*vb));

    vb->data = (uint8_t *)VirtualAlloc(
        HX_NULL, byte_size, HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!vb->data) {
        VirtualFree(vb, 0u, HX_MEM_RELEASE);
        return HX_E_OUTOFMEMORY;
    }

    vb->lpVtbl    = &g_vb7_vtbl;
    vb->ref_count = 1u;
    vb->d3d7      = obj;
    vb->desc      = *pDesc;
    vb->stride    = stride;
    vb->byte_size = byte_size;
    obj->vb_created++;

    *ppVB = (HX_ID3DVB7 *)vb;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL d3d7_enum_zbuf_fmts(HX_ID3D7 *pThis, const hx_guid_t *dev_iid,
                                               HX_D3DENUMPIXELFORMATSCALLBACK cb, void *ctx) {
    (void)pThis; (void)dev_iid;
    if (!cb) return HX_E_INVALIDARG;
    static const HX_DDPIXELFORMAT zfmts[2] = {
        { 32u, HX_DDPF_ZBUFFER, 0u, 16u, 0u, 0x0000FFFFu, 0u, 0u },                 /* Z16 */
        { 32u, HX_DDPF_ZBUFFER | HX_DDPF_STENCILBUFFER, 0u, 32u, 8u, 0x00FFFFFFu, 0xFF000000u, 0u } /* Z24S8 */
    };
    for (uint32_t i = 0u; i < 2u; i++) {
        HX_DDPIXELFORMAT zf = zfmts[i];
        if (cb(&zf, ctx) == HX_D3DENUMRET_CANCEL) break;
    }
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL d3d7_evict_managed(HX_ID3D7 *pThis) {
    (void)pThis;
    return HX_D3D_OK;
}

static const HX_ID3D7_VTBL g_d3d7_vtbl = {
    d3d7_qi, d3d7_addref, d3d7_release,
    d3d7_enum_devices, d3d7_create_device, d3d7_create_vb,
    d3d7_enum_zbuf_fmts, d3d7_evict_managed
};

/* ============================================================================
 * DLL Export & Entry Point
 * ============================================================================ */
HX_DD7_D3D_BRIDGE g_hx_d3d7_bridge;

uint32_t HX_STDCALL HxD3D7Create(void *pDD7, const HX_DD7_D3D_BRIDGE *pBridge, void **ppD3D7) {
    if (!ppD3D7) return HX_E_INVALIDARG;
    *ppD3D7 = HX_NULL;
    hx_d3d_memset(&g_hx_d3d7_bridge, 0u, sizeof(g_hx_d3d7_bridge));
    if (pBridge && pBridge->size > 0u) {
        uint32_t copy_sz = pBridge->size;
        if (copy_sz > (uint32_t)sizeof(HX_DD7_D3D_BRIDGE)) {
            copy_sz = (uint32_t)sizeof(HX_DD7_D3D_BRIDGE);
        }
        hx_d3d_memcpy(&g_hx_d3d7_bridge, pBridge, copy_sz);
    }

    HX_D3D7_OBJ *obj = (HX_D3D7_OBJ *)VirtualAlloc(
        HX_NULL, sizeof(HX_D3D7_OBJ), HX_MEM_COMMIT | HX_MEM_RESERVE, HX_PAGE_READWRITE);
    if (!obj) return HX_E_OUTOFMEMORY;

    hx_d3d_memset(obj, 0u, sizeof(*obj));
    obj->lpVtbl    = &g_d3d7_vtbl;
    obj->ref_count = 1u;
    obj->dd7       = pDD7;
    obj->use_sse1  = hx_d3d7_detect_sse1();

    *ppD3D7 = obj;
    return HX_D3D_OK;
}

int32_t HX_STDCALL DllMain(void *hInst, uint32_t reason, void *reserved) {
    (void)hInst; (void)reserved;
    if (reason == 0u) { /* DLL_PROCESS_DETACH */
        hx_d3d7_v2_emergency_shutdown();
    }
    return 1;
}
