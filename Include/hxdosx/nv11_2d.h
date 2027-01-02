#ifndef HXDOSX_NV11_2D_H
#define HXDOSX_NV11_2D_H

#include "types.h"
#include "ddraw_blt.h"

/* Magic dwFlags value for IDirectDraw4/7::GetDeviceIdentifier() to read stats */
#define HX_DDID_NV11_STATS_FLAG     0x48583342u /* 'HX3B' */
#define HX_DDID_NV11_OVL_STATS_FLAG 0x48583344u /* 'HX3D' */

typedef struct hx_nv11_stats {
    uint32_t active;             /* +0:  1 if NV11 HW 2D engine active */
    uint32_t hw_present;         /* +4:  1 if NV10/NV11/NV15 PCI GPU found */
    uint32_t vendor_id;          /* +8:  0x10DE when present */
    uint32_t device_id;          /* +12: 0x0110 etc. when present */
    uint32_t revision;           /* +16: PCI revision ID (e.g. 0xB2) */
    uint32_t vram_bytes;         /* +20: detected VRAM size (e.g. 64 MB) */
    uint32_t vram_usable_bytes;  /* +24: usable VRAM below 128 KB top reserve */
    uint32_t hw_fill_ops;        /* +28: HW solid fill commands submitted */
    uint32_t hw_blit_ops;        /* +32: HW 1:1 ImageBlit commands submitted */
    uint32_t hw_stretch_ops;     /* +36: HW ScaledImage (0x77) commands submitted */
    uint32_t hw_flip_ops;        /* +40: HW PCRTC[0x800] flip commands */
    uint32_t fifo_dwords;        /* +44: cumulative pushbuffer DWORDs kicked off */
    uint32_t last_read_get;      /* +48: last observed FIFO READ_GET (DWORD idx) */
    uint32_t last_dma_put;       /* +52: last written FIFO dmaPut (DWORD idx) */
    uint32_t faulted;            /* +56: 1 if polling timeout tripped safety stop */
    uint32_t hw_ck_blit_ops;     /* +60: HW SrcColorKey ImageBlit commands */
} HX_NV11_STATS;

_Static_assert(sizeof(HX_NV11_STATS) == 64, "HX_NV11_STATS must be 64 bytes");

typedef struct hx_nv11_ovl_stats {
    uint32_t ovl_supported;      /* +0:  1 if FourCC/Overlay API active */
    uint32_t ovl_hw_active;      /* +4:  1 if NV11 PVIDEO HW overlay path used */
    uint32_t ovl_visible;        /* +8:  1 if overlay currently shown */
    uint32_t ovl_ops;            /* +12: UpdateOverlay(SHOW) / SetOverlayPosition count */
    uint32_t ovl_flips;          /* +16: overlay Flip / buffer-swap count */
    uint32_t ovl_yuv_blits;      /* +20: FourCC YUV->RGB Blt count */
    uint32_t pvideo_stop_reg;    /* +24: last value written to PMC[0x8704/4] */
    uint32_t pvideo_buf_reg;     /* +28: last value written to PMC[0x8700/4] */
    uint32_t pvideo_ck_reg;      /* +32: last value written to PMC[0x8B00/4] */
    uint32_t last_fourcc;        /* +36: last FourCC presented */
    uint32_t last_dst_x;         /* +40: last overlay destination X */
    uint32_t last_dst_y;         /* +44: last overlay destination Y */
    uint32_t last_dst_w;         /* +48: last overlay destination width */
    uint32_t last_dst_h;         /* +52: last overlay destination height */
    uint32_t sse1_pack_active;   /* +56: 1 if Katmai MMX/SSE1 4:2:0->YUY2 packer active */
    uint32_t faulted;            /* +60: 1 if any overlay/VRAM error occurred */
} HX_NV11_OVL_STATS;

_Static_assert(sizeof(HX_NV11_OVL_STATS) == 64, "HX_NV11_OVL_STATS must be 64 bytes");

#define NV_OBJ_HANDLE_CELSIUS_3D  0x80000019u
#define NV_OBJ_HANDLE_DMA_VRAM    0x8000001Au
#define NV_SUBCH7_SET_OBJECT      0x0000E000u
#define NV_SUBCH7_TAG(mthd)       (0x0000E000u | ((mthd) & 0x1FFCu))

void     HX_STDCALL hx_nv11_init(uint32_t allow_hw);
void     HX_STDCALL hx_nv11_shutdown(void);
void     HX_STDCALL hx_nv11_on_mode_set(void *fb_linear,
                                        uint32_t vram_total,
                                        uint32_t width,
                                        uint32_t height,
                                        uint32_t bpp,
                                        uint32_t pitch);
void     HX_STDCALL hx_nv11_on_mode_restore(void);
uint32_t HX_STDCALL hx_nv11_is_active(void);
void     HX_STDCALL hx_nv11_sync(void);
uint32_t HX_STDCALL hx_nv11_flip(uint32_t byte_offset);
void *   HX_STDCALL hx_nv11_vram_alloc(uint32_t bytes);
void     HX_STDCALL hx_nv11_vram_free(void *ptr);
uint32_t HX_STDCALL hx_nv11_vram_free_bytes(void);
uint32_t HX_STDCALL hx_nv11_try_blt(const HX_DD_BLT_PARAMS *p);
void     HX_STDCALL hx_nv11_get_stats(HX_NV11_STATS *out);

uint32_t HX_STDCALL hx_nv11_3d_init_pipe(void);
uint32_t HX_STDCALL hx_nv11_3d_bind(void);
uint32_t HX_STDCALL hx_nv11_dma_start_pub(uint32_t tag, uint32_t count);
void     HX_STDCALL hx_nv11_dma_next_pub(uint32_t data);
void     HX_STDCALL hx_nv11_kickoff_pub(void);
uint32_t HX_STDCALL hx_nv11_2d_fill_rect(uint32_t dst_off, uint32_t pitch, uint32_t bpp,
                                         uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                         uint32_t fill_val);
void     HX_STDCALL hx_nv11_get_pgraph_debug(void *out64);

volatile uint32_t *hx_nv11_get_pmc(void);
uint32_t HX_STDCALL hx_nv11_ptr_to_offset(const void *ptr, uint32_t *out_off);
uint32_t           hx_nv11_get_display_bpp(void);

#endif /* HXDOSX_NV11_2D_H */
