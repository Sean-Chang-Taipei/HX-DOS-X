#ifndef HXDOSX_NV11_2D_H
#define HXDOSX_NV11_2D_H

#include "types.h"
#include "ddraw_blt.h"

/* Magic dwFlags value for IDirectDraw4/7::GetDeviceIdentifier() to read stats */
#define HX_DDID_NV11_STATS_FLAG 0x48583342u /* 'HX3B' */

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

#endif /* HXDOSX_NV11_2D_H */
