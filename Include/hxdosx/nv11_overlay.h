#ifndef HXDOSX_NV11_OVERLAY_H
#define HXDOSX_NV11_OVERLAY_H

#include "types.h"
#include "ddraw_blt.h"
#include "nv11_2d.h"

/* Exact layout match with HX_DD_OVERLAY_PARAMS in SrcEmu/DDDRAW/SURFACE.ASM */
typedef struct hx_dd_overlay_params {
    const HX_DD_SURFACE_INFO *dst;        /* +0  */
    const HX_DD_SURFACE_INFO *src;        /* +4  */
    const HX_DD_RECT         *dstRect;    /* +8  */
    const HX_DD_RECT         *srcRect;    /* +12 */
    uint32_t                  dwFlags;    /* +16 */
    uint32_t                  dwDestCk;   /* +20 */
    uint32_t                  useDestCk;  /* +24 */
    uint32_t                  isFlip;     /* +28 */
} HX_DD_OVERLAY_PARAMS;

_Static_assert(sizeof(HX_DD_OVERLAY_PARAMS) == 32, "HX_DD_OVERLAY_PARAMS must be 32 bytes");

uint32_t HX_STDCALL hx_ddraw_get_fourcc_codes(uint32_t *lpNumCodes, uint32_t *lpCodes);
uint32_t HX_STDCALL hx_ddraw_is_supported_fourcc(uint32_t fourcc);
uint32_t HX_STDCALL hx_nv11_overlay_update(const HX_DD_OVERLAY_PARAMS *p);
uint32_t HX_STDCALL hx_nv11_overlay_set_pos(const HX_DD_OVERLAY_PARAMS *p);
void     HX_STDCALL hx_nv11_overlay_hide(void);
void     HX_STDCALL hx_nv11_overlay_on_mode_restore(void);
uint32_t HX_STDCALL hx_ddraw_yuv_blt(const HX_DD_BLT_PARAMS *p);
void     HX_STDCALL hx_nv11_note_ovl_yuv_blit(void);
void     HX_STDCALL hx_nv11_get_ovl_stats(HX_NV11_OVL_STATS *out);
void     HX_STDCALL hx_yuv_pack_420_to_yuy2(uint8_t *dst_yuy2,
                                            uint32_t dst_pitch,
                                            const uint8_t *src_y,
                                            const uint8_t *src_u,
                                            const uint8_t *src_v,
                                            uint32_t y_pitch,
                                            uint32_t uv_pitch,
                                            uint32_t width,
                                            uint32_t height,
                                            uint32_t force_386);

#endif /* HXDOSX_NV11_OVERLAY_H */
