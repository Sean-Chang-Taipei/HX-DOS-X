/*
 * HX-DOS-X Milestone 3 Phase 3B: NVIDIA GeForce2 MX (NV11) 2D Hardware Engine
 *
 * Register offsets and NV_ARCH_10 initialization sequence verified against
 * MIT-licensed xf86-video-nv (nv_setup.c, nv_hw.c, nv_dma.h, nv_xaa.c,
 * nv_video.c, nv_driver.c, nv_local.h).
 *
 * Coexistence contract:
 *   - VBE BIOS exclusively owns mode setting, restoration, PLLs, and CRTC timings.
 *   - This module NEVER writes PRAMDAC PLL or VGA 0x3D4 timing registers.
 *   - All code is strictly freestanding, HX_NO_SSE (zero SSE2 / zero CRT / libgcc).
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/ddraw_blt.h"
#include "hxdosx/nv11_2d.h"
#include "hxdosx/nv11_overlay.h"

/* NV10 / NV11 / NV15 DMA method offsets (nv_dma.h) */
#define NV_SURFACE_FORMAT              0x00000300u
#define NV_SURFACE_FORMAT_DEPTH8       0x00000001u
#define NV_SURFACE_FORMAT_DEPTH16      0x00000004u
#define NV_SURFACE_FORMAT_DEPTH24      0x00000006u

#define NV_ROP_SET                     0x00002300u

#define NV_PATTERN_FORMAT              0x00004300u
#define NV_PATTERN_FORMAT_DEPTH8       0x00000003u
#define NV_PATTERN_FORMAT_DEPTH16      0x00000001u
#define NV_PATTERN_FORMAT_DEPTH24      0x00000003u
#define NV_PATTERN_COLOR_0             0x00004310u

#define NV_CLIP_POINT                  0x00006300u
#define NV_CHROMA_FORMAT               0x00008300u
#define NV_CHROMA_FORMAT_DEPTH8        0x00000003u
#define NV_CHROMA_FORMAT_DEPTH16       0x00000001u
#define NV_CHROMA_FORMAT_DEPTH24       0x00000003u
#define NV_CHROMA_COLOR                0x00008304u

#define NV_BLIT_SET_OBJECT             0x0000A000u
#define NV_BLIT_POINT_SRC              0x0000A300u
#define NV_OBJ_HANDLE_BLIT_OPAQUE      0x80000015u
#define NV_OBJ_HANDLE_BLIT_CHROMA      0x80000018u

extern uint32_t HX_STDCALL GetEnvironmentVariableA(const char *lpName,
                                                   char *lpBuffer,
                                                   uint32_t nSize);

#define NV_RECT_FORMAT                 0x0000C300u
#define NV_RECT_FORMAT_DEPTH8          0x00000003u
#define NV_RECT_FORMAT_DEPTH16         0x00000001u
#define NV_RECT_FORMAT_DEPTH24         0x00000003u
#define NV_RECT_SOLID_COLOR            0x0000C3FCu
#define NV_RECT_SOLID_RECTS_0          0x0000C400u

#define NV_STRETCH_BLIT_FORMAT         0x0000E300u
#define NV_STRETCH_BLIT_FORMAT_DEPTH16 0x00000007u
#define NV_STRETCH_BLIT_FORMAT_YUYV    0x00000005u
#define NV_STRETCH_BLIT_FORMAT_UYVY    0x00000006u
#define NV_STRETCH_BLIT_FORMAT_X8R8G8B8 0x00000004u
#define NV_STRETCH_BLIT_OPERATION_COPY 0x00000003u
#define NV_STRETCH_BLIT_CLIP_POINT     0x0000E308u
#define NV_STRETCH_BLIT_SRC_SIZE       0x0000E400u

#define NV_DMA_SKIPS                   8u
#define NV_DMA_MAX_DWORDS              8191u
#define NV_MMIO_SIZE                   0x01000000u /* 16 MB BAR0 */
#define NV_TOP_RESERVE_BYTES           (128u * 1024u)
#define NV_HEAP_GUARD_BYTES            (192u * 1024u)
#define NV_POLL_LIMIT                  50000000u
#define NV_MAX_ALLOCS                  64u

typedef struct nv_vram_slot {
    uint32_t offset;
    uint32_t size;
    uint32_t used;
} nv_vram_slot_t;

/* DPMI INT 31h AX=0800h/0801h scratch globals (avoids ESP-relative inline asm shifts) */
static volatile uint32_t g_nv11_dpmi_phys   = 0u;
static volatile uint32_t g_nv11_dpmi_size   = 0u;
static volatile uint32_t g_nv11_dpmi_linear = 0u;
static volatile uint32_t g_nv11_dpmi_ok     = 0u;

/* Persistent driver state */
static uint32_t g_probed      = 0u;
static uint32_t g_allow_hw    = 0u;
static uint32_t g_bar0_phys   = 0u;
static uint32_t g_bar1_phys   = 0u;
static uint32_t g_bar0_linear = 0u;

static volatile uint32_t *g_pmc    = HX_NULL;
static volatile uint32_t *g_pfifo  = HX_NULL;
static volatile uint32_t *g_ptimer = HX_NULL;
static volatile uint32_t *g_pfb    = HX_NULL;
static volatile uint32_t *g_pgraph = HX_NULL;
static volatile uint32_t *g_pcrtc0 = HX_NULL;
static volatile uint32_t *g_pramin = HX_NULL;
static volatile uint32_t *g_fifo   = HX_NULL;

static uint8_t           *g_fb_linear = HX_NULL;
static volatile uint32_t *g_dma_base  = HX_NULL;
static uint32_t g_dma_put     = 0u;
static uint32_t g_dma_current = 0u;
static uint32_t g_dma_free    = 0u;

/* Cached 2D surface state to avoid redundant pushbuffer writes */
static uint32_t g_allow_hw_ck       = 1u;
static uint32_t g_cached_bpp        = 0u;
static uint32_t g_cached_src_pitch  = 0u;
static uint32_t g_cached_dst_pitch  = 0u;
static uint32_t g_cached_src_off    = 0xFFFFFFFFu;
static uint32_t g_cached_dst_off    = 0xFFFFFFFFu;
static uint32_t g_cached_rop        = 0xFFFFFFFFu;
static uint32_t g_cached_blit_ck    = 0u;
static uint32_t g_cached_chroma_bpp = 0u;
static uint32_t g_cached_chroma_val = 0xFFFFFFFFu;
static uint32_t g_cached_subch7_obj = 0u;
static uint32_t g_display_bpp       = 0u;

/* Offscreen VRAM allocator (works on both NV11 and generic VESA LFB) */
static uint32_t       g_heap_start = 0u;
static uint32_t       g_heap_end   = 0u;
static nv_vram_slot_t g_allocs[NV_MAX_ALLOCS];

static HX_NV11_STATS g_stats;

/* --------------------------------------------------------------------------
 * PCI & DPMI Helpers
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t pci_read32(uint32_t bus, uint32_t dev, uint32_t func, uint32_t reg) {
    uint32_t addr = 0x80000000u | (bus << 16) | (dev << 11) | (func << 8) | (reg & 0xFCu);
    hx_outl(0x0CF8u, addr);
    return hx_inl(0x0CFCu);
}

static HX_NO_SSE uint32_t dpmi_map_phys(uint32_t phys, uint32_t size) {
    g_nv11_dpmi_phys   = phys;
    g_nv11_dpmi_size   = size;
    g_nv11_dpmi_linear = 0u;
    g_nv11_dpmi_ok     = 0u;
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "movl _g_nv11_dpmi_phys, %%ecx\n\t"
        "movl %%ecx, %%ebx\n\t"
        "shrl $16, %%ebx\n\t"
        "andl $0xFFFF, %%ecx\n\t"
        "movl _g_nv11_dpmi_size, %%edi\n\t"
        "movl %%edi, %%esi\n\t"
        "shrl $16, %%esi\n\t"
        "andl $0xFFFF, %%edi\n\t"
        "movl $0x0800, %%eax\n\t"
        "int $0x31\n\t"
        "jc 1f\n\t"
        "shll $16, %%ebx\n\t"
        "andl $0xFFFF, %%ecx\n\t"
        "orl %%ecx, %%ebx\n\t"
        "movl %%ebx, _g_nv11_dpmi_linear\n\t"
        "movl $1, _g_nv11_dpmi_ok\n\t"
        "1:\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx"
        :
        :
        : "eax", "ecx", "edx", "cc", "memory"
    );
    return g_nv11_dpmi_ok ? g_nv11_dpmi_linear : 0u;
}

static HX_NO_SSE void dpmi_unmap_phys(uint32_t linear) {
    if (linear == 0u) {
        return;
    }
    g_nv11_dpmi_linear = linear;
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "movl _g_nv11_dpmi_linear, %%ecx\n\t"
        "movl %%ecx, %%ebx\n\t"
        "shrl $16, %%ebx\n\t"
        "andl $0xFFFF, %%ecx\n\t"
        "movl $0x0801, %%eax\n\t"
        "int $0x31\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx"
        :
        :
        : "eax", "ecx", "edx", "cc", "memory"
    );
}

static HX_NO_SSE uint32_t is_supported_nv_dev(uint32_t did) {
    if (did >= 0x0100u && did <= 0x0113u) return 1u; /* NV10 / NV11 */
    if (did >= 0x0150u && did <= 0x0153u) return 1u; /* NV15 */
    return 0u;
}

static HX_NO_SSE void nv11_probe_pci_and_map(void) {
    uint32_t bus, dev, func;

    if (g_probed) {
        return;
    }
    g_probed = 1u;

    for (bus = 0u; bus < 8u; bus++) {
        for (dev = 0u; dev < 32u; dev++) {
            uint32_t id0 = pci_read32(bus, dev, 0u, 0x00u);
            uint32_t hdr, max_func;
            if ((id0 & 0xFFFFu) == 0xFFFFu) {
                continue;
            }
            hdr = pci_read32(bus, dev, 0u, 0x0Cu);
            max_func = ((hdr & 0x00800000u) != 0u) ? 8u : 1u;
            for (func = 0u; func < max_func; func++) {
                uint32_t id = (func == 0u) ? id0 : pci_read32(bus, dev, func, 0x00u);
                uint32_t vid = id & 0xFFFFu;
                uint32_t did = (id >> 16) & 0xFFFFu;
                uint32_t cls;
                if (vid != 0x10DEu || !is_supported_nv_dev(did)) {
                    continue;
                }
                cls = pci_read32(bus, dev, func, 0x08u);
                if (((cls >> 24) & 0xFFu) != 0x03u) {
                    continue;
                }
                g_bar0_phys = pci_read32(bus, dev, func, 0x10u) & ~0xFu;
                g_bar1_phys = pci_read32(bus, dev, func, 0x14u) & ~0xFu;
                if (g_bar0_phys == 0u) {
                    continue;
                }
                g_stats.hw_present = 1u;
                g_stats.vendor_id  = vid;
                g_stats.device_id  = did;
                g_stats.revision   = cls & 0xFFu;
                goto found_gpu;
            }
        }
    }
    return;

found_gpu:
    g_bar0_linear = dpmi_map_phys(g_bar0_phys, NV_MMIO_SIZE);
    if (g_bar0_linear == 0u) {
        g_stats.hw_present = 0u;
        return;
    }

    g_pmc    = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x000000u);
    g_pfifo  = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x002000u);
    g_ptimer = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x009000u);
    g_pfb    = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x100000u);
    g_pgraph = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x400000u);
    g_pcrtc0 = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x600000u);
    g_pramin = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x710000u);
    g_fifo   = (volatile uint32_t *)(uintptr_t)(g_bar0_linear + 0x800000u);

    {
        uint32_t ram_bytes = g_pfb[0x020Cu / 4u] & 0xFFF00000u;
        if (ram_bytes > (256u * 1024u * 1024u)) {
            ram_bytes = 256u * 1024u * 1024u;
        }
        if (ram_bytes < (4u * 1024u * 1024u)) {
            g_stats.hw_present = 0u;
            return;
        }
        g_stats.vram_bytes        = ram_bytes;
        g_stats.vram_usable_bytes = ram_bytes - NV_TOP_RESERVE_BYTES;
    }
}

/* --------------------------------------------------------------------------
 * DMA Pushbuffer Helpers (nv_xaa.c / nv_local.h)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t nv11_read_get(void) {
    return g_fifo[0x0011u] >> 2;
}

static HX_NO_SSE void nv11_write_put(uint32_t put) {
    volatile uint8_t scratch;
    hx_outb(0x03D0u, 0x00u);
    scratch = *((volatile uint8_t *)g_fb_linear);
    (void)scratch;
    g_fifo[0x0010u] = put << 2;
    HX_COMPILER_BARRIER();
    g_stats.last_dma_put = put;
}

static HX_NO_SSE void nv11_fault_disable(void) {
    g_stats.faulted = 1u;
    g_stats.active  = 0u;
    if (g_pfifo) {
        g_pfifo[0x0480u] = 0u;
        g_pfifo[0x0494u] = 0u;
        g_pfifo[0x0140u] = 0u;
    }
}

static HX_NO_SSE void nv11_kickoff(void) {
    if (!g_stats.active || g_stats.faulted) {
        return;
    }
    if (g_dma_current != g_dma_put) {
        uint32_t pushed = (g_dma_current >= g_dma_put)
            ? (g_dma_current - g_dma_put)
            : (NV_DMA_MAX_DWORDS - g_dma_put + g_dma_current);
        g_stats.fifo_dwords += pushed;
        g_dma_put = g_dma_current;
        nv11_write_put(g_dma_put);
    }
}

static HX_NO_SSE uint32_t nv11_dma_wait(uint32_t size) {
    uint32_t need = size + 1u;
    uint32_t spins = 0u;

    while (g_dma_free < need) {
        uint32_t dma_get = nv11_read_get();
        g_stats.last_read_get = dma_get;
        if (++spins > NV_POLL_LIMIT) {
            nv11_fault_disable();
            return 0u;
        }
        if (g_dma_put >= dma_get) {
            g_dma_free = NV_DMA_MAX_DWORDS - g_dma_current;
            if (g_dma_free < need) {
                g_dma_base[g_dma_current++] = 0x20000000u; /* jump to SKIPS */
                if (dma_get <= NV_DMA_SKIPS) {
                    uint32_t wrap_spins = 0u;
                    if (g_dma_put <= NV_DMA_SKIPS) {
                        nv11_write_put(NV_DMA_SKIPS + 1u);
                    }
                    do {
                        dma_get = nv11_read_get();
                        g_stats.last_read_get = dma_get;
                        if (++wrap_spins > NV_POLL_LIMIT) {
                            nv11_fault_disable();
                            return 0u;
                        }
                    } while (dma_get <= NV_DMA_SKIPS);
                }
                nv11_write_put(NV_DMA_SKIPS);
                g_dma_current = NV_DMA_SKIPS;
                g_dma_put     = NV_DMA_SKIPS;
                g_dma_free    = dma_get - (NV_DMA_SKIPS + 1u);
            }
        } else {
            g_dma_free = dma_get - g_dma_current - 1u;
        }
    }
    return 1u;
}

static HX_NO_SSE uint32_t nv11_dma_start(uint32_t tag, uint32_t count) {
    if (g_dma_free <= count) {
        if (!nv11_dma_wait(count)) {
            return 0u;
        }
    }
    g_dma_base[g_dma_current++] = (count << 18) | tag;
    g_dma_free -= (count + 1u);
    return 1u;
}

static HX_NO_SSE void nv11_dma_next(uint32_t data) {
    g_dma_base[g_dma_current++] = data;
}

HX_STDCALL HX_NO_SSE void hx_nv11_sync(void) {
    uint32_t spins = 0u;
    uint32_t get_val;

    if (!g_stats.active || g_stats.faulted) {
        return;
    }

    nv11_kickoff();

    do {
        get_val = nv11_read_get();
        g_stats.last_read_get = get_val;
        if (++spins > NV_POLL_LIMIT) {
            nv11_fault_disable();
            return;
        }
    } while (get_val != g_dma_put);

    spins = 0u;
    while (g_pgraph[0x0700u / 4u] != 0u) {
        if (++spins > NV_POLL_LIMIT) {
            nv11_fault_disable();
            return;
        }
    }
}

/* --------------------------------------------------------------------------
 * NV11 Engine Init & Teardown (nv_hw.c + nv_xaa.c)
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t nv11_bpp_to_surf_fmt(uint32_t bpp) {
    if (bpp == 8u)  return NV_SURFACE_FORMAT_DEPTH8;
    if (bpp == 16u) return NV_SURFACE_FORMAT_DEPTH16;
    return NV_SURFACE_FORMAT_DEPTH24;
}

static HX_NO_SSE uint32_t nv11_bpp_to_rect_fmt(uint32_t bpp) {
    if (bpp == 8u)  return NV_RECT_FORMAT_DEPTH8;
    if (bpp == 16u) return NV_RECT_FORMAT_DEPTH16;
    return NV_RECT_FORMAT_DEPTH24;
}

static HX_NO_SSE uint32_t nv11_bpp_to_pat_fmt(uint32_t bpp) {
    if (bpp == 8u)  return NV_PATTERN_FORMAT_DEPTH8;
    if (bpp == 16u) return NV_PATTERN_FORMAT_DEPTH16;
    return NV_PATTERN_FORMAT_DEPTH24;
}

static HX_NO_SSE void nv11_bind_surfaces(uint32_t bpp,
                                         uint32_t src_pitch,
                                         uint32_t dst_pitch,
                                         uint32_t src_off,
                                         uint32_t dst_off) {
    if (bpp == g_cached_bpp &&
        src_pitch == g_cached_src_pitch &&
        dst_pitch == g_cached_dst_pitch &&
        src_off == g_cached_src_off &&
        dst_off == g_cached_dst_off) {
        return;
    }

    if (!nv11_dma_start(NV_SURFACE_FORMAT, 4u)) return;
    nv11_dma_next(nv11_bpp_to_surf_fmt(bpp));
    nv11_dma_next((src_pitch & 0xFFFFu) | ((dst_pitch & 0xFFFFu) << 16));
    nv11_dma_next(src_off);
    nv11_dma_next(dst_off);

    if (bpp != g_cached_bpp) {
        if (!nv11_dma_start(NV_PATTERN_FORMAT, 1u)) return;
        nv11_dma_next(nv11_bpp_to_pat_fmt(bpp));
        if (!nv11_dma_start(NV_RECT_FORMAT, 1u)) return;
        nv11_dma_next(nv11_bpp_to_rect_fmt(bpp));
    }

    g_cached_bpp       = bpp;
    g_cached_src_pitch = src_pitch;
    g_cached_dst_pitch = dst_pitch;
    g_cached_src_off   = src_off;
    g_cached_dst_off   = dst_off;
}

static HX_NO_SSE uint32_t nv11_hw_start(uint32_t width, uint32_t height, uint32_t bpp, uint32_t pitch) {
    uint32_t fb_map    = g_stats.vram_bytes;
    uint32_t fb_usable = g_stats.vram_usable_bytes;
    uint32_t is_nv10   = (g_stats.device_id >= 0x0100u && g_stats.device_id <= 0x0103u) ? 1u : 0u;
    uint32_t is_nv11   = (g_stats.device_id >= 0x0110u && g_stats.device_id <= 0x0113u) ? 1u : 0u;
    uint32_t i;
    (void)width;
    (void)height;

    if (!g_stats.hw_present || !g_allow_hw || g_stats.faulted || !g_fb_linear || !g_pmc) {
        return 0u;
    }

    /* Master / timer / PFB tile init (never touch PRAMDAC or CRTC timings) */
    g_pmc[0x0140u / 4u] = 0x00000000u;
    g_pmc[0x0200u / 4u] = 0xFFFF00FFu;
    g_pmc[0x0200u / 4u] = 0xFFFFFFFFu;

    g_ptimer[0x0200u] = 0x00000008u;
    g_ptimer[0x0210u] = 0x00000003u;
    g_ptimer[0x0140u] = 0x00000000u;
    g_ptimer[0x0100u] = 0xFFFFFFFFu;

    for (i = 0u; i < 8u; i++) {
        g_pfb[(0x0240u + (i * 0x10u)) / 4u] = 0u;
        g_pfb[(0x0244u + (i * 0x10u)) / 4u] = fb_map - 1u;
    }

    /* PRAMIN hash table & 2D context objects (nv_hw.c NV_ARCH_10) */
    g_pramin[0x0000u] = 0x80000010u;
    g_pramin[0x0001u] = 0x80011201u;
    g_pramin[0x0002u] = 0x80000011u;
    g_pramin[0x0003u] = 0x80011202u;
    g_pramin[0x0004u] = 0x80000012u;
    g_pramin[0x0005u] = 0x80011203u;
    g_pramin[0x0006u] = 0x80000013u;
    g_pramin[0x0007u] = 0x80011204u;
    g_pramin[0x0008u] = 0x80000014u;
    g_pramin[0x0009u] = 0x80011205u;
    g_pramin[0x000Au] = 0x80000015u;
    g_pramin[0x000Bu] = 0x80011206u;
    g_pramin[0x000Cu] = 0x80000016u;
    g_pramin[0x000Du] = 0x80011207u;
    g_pramin[0x000Eu] = 0x80000017u;
    g_pramin[0x000Fu] = 0x80011208u;
    /* RAMHT slot 8: (0x80000018 ^ (0x80000018 >> 27)) & 0x1FF == 8 */
    g_pramin[0x0010u] = NV_OBJ_HANDLE_BLIT_CHROMA;
    g_pramin[0x0011u] = 0x8001120Au;
    /* RAMHT slot 9: (0x80000019 ^ (0x80000019 >> 27)) & 0x1FF == 9 */
    g_pramin[0x0012u] = NV_OBJ_HANDLE_CELSIUS_3D;
    g_pramin[0x0013u] = 0x8001120Bu;
    /* RAMHT slot 10: (0x8000001A ^ (0x8000001A >> 27)) & 0x1FF == 10 */
    g_pramin[0x0014u] = NV_OBJ_HANDLE_DMA_VRAM;
    g_pramin[0x0015u] = 0x8000120Cu;

    g_pramin[0x0800u] = 0x00003000u;
    g_pramin[0x0801u] = fb_map - 1u;
    g_pramin[0x0802u] = 0x00000002u;
    g_pramin[0x0803u] = 0x00000002u;

    g_pramin[0x0804u] = 0x01008062u; /* NV10_CONTEXT_SURFACES_2D */
    g_pramin[0x0805u] = 0x00000000u;
    g_pramin[0x0806u] = 0x12001200u;
    g_pramin[0x0807u] = 0x00000000u;

    g_pramin[0x0808u] = 0x01008043u; /* NV03_CONTEXT_ROP */
    g_pramin[0x0809u] = 0x00000000u;
    g_pramin[0x080Au] = 0x00000000u;
    g_pramin[0x080Bu] = 0x00000000u;

    g_pramin[0x080Cu] = 0x01008044u; /* NV04_CONTEXT_PATTERN */
    g_pramin[0x080Du] = 0x00000002u;
    g_pramin[0x080Eu] = 0x00000000u;
    g_pramin[0x080Fu] = 0x00000000u;

    g_pramin[0x0810u] = 0x01008019u; /* NV01_CONTEXT_CLIP_RECTANGLE */
    g_pramin[0x0811u] = 0x00000000u;
    g_pramin[0x0812u] = 0x00000000u;
    g_pramin[0x0813u] = 0x00000000u;

    g_pramin[0x0814u] = 0x01008057u; /* NV04_CHROMA (replaces unused SOLID_LINE) */
    g_pramin[0x0815u] = 0x00000000u;
    g_pramin[0x0816u] = 0x00000000u;
    g_pramin[0x0817u] = 0x00000000u;

    g_pramin[0x0818u] = is_nv10 ? 0x0100805Fu : 0x0100809Fu; /* ImageBlit */
    g_pramin[0x0819u] = 0x00000000u;
    g_pramin[0x081Au] = 0x12001200u;
    g_pramin[0x081Bu] = 0x00000000u;

    g_pramin[0x081Cu] = 0x0100804Au; /* NV04_GDI_RECTANGLE_TEXT */
    g_pramin[0x081Du] = 0x00000002u;
    g_pramin[0x081Eu] = 0x00000000u;
    g_pramin[0x081Fu] = 0x00000000u;

    g_pramin[0x0820u] = 0x01018077u; /* NV04_SCALED_IMAGE_FROM_MEMORY */
    g_pramin[0x0821u] = 0x00000000u;
    g_pramin[0x0822u] = 0x12001200u;
    g_pramin[0x0823u] = 0x00000000u;

    g_pramin[0x0824u] = 0x00003002u; /* DMA pushbuffer context */
    g_pramin[0x0825u] = 0x00007FFFu;
    g_pramin[0x0826u] = fb_usable | 0x00000002u;
    g_pramin[0x0827u] = 0x00000002u;

    /* ImageBlit with CHROMA_ENABLE (bit 12 = 0x1000), instance 0x120A */
    g_pramin[0x0828u] = (is_nv10 ? 0x0100805Fu : 0x0100809Fu) | 0x00001000u;
    g_pramin[0x0829u] = 0x00000000u;
    g_pramin[0x082Au] = 0x12001200u;
    g_pramin[0x082Bu] = 0x00000000u;

    /* Celsius 3D object (NV10=0x0056, NV11=0x1196 -> bit22|0x96, NV15=0x0096), instance 0x120B */
    g_pramin[0x082Cu] = is_nv10 ? 0x00000056u : (is_nv11 ? 0x00400096u : 0x00000096u);
    g_pramin[0x082Du] = 0x00000A00u; /* CTX_SWITCH2 color format LE_A8R8G8B8 */
    g_pramin[0x082Eu] = 0x00000000u;
    g_pramin[0x082Fu] = 0x00000000u;

    /* 3D VRAM DMA object (NV03_DMA_IN_MEMORY_CLASS=0x3D | VRAM=0x3000), instance 0x120C */
    g_pramin[0x0830u] = 0x0000303Du;
    g_pramin[0x0831u] = fb_map - 1u;
    g_pramin[0x0832u] = 0x00000003u;
    g_pramin[0x0833u] = 0x00000003u;

    /* PGRAPH init (nv_hw.c NV_ARCH_10) */
    g_pgraph[0x0080u / 4u] = 0xFFFFFFFFu;
    g_pgraph[0x0080u / 4u] = 0x00000000u;

    g_pgraph[0x0140u / 4u] = 0x00000000u;
    g_pgraph[0x0100u / 4u] = 0xFFFFFFFFu;
    g_pgraph[0x0144u / 4u] = 0x10010100u;
    g_pgraph[0x0714u / 4u] = 0xFFFFFFFFu;
    g_pgraph[0x0720u / 4u] = 0x00000001u;
    g_pgraph[0x0710u / 4u] = (g_pgraph[0x0710u / 4u] & 0x0007FF00u) | 0x00020100u;

    g_pgraph[0x0084u / 4u] = 0x00118700u;
    g_pgraph[0x0088u / 4u] = 0x24E00810u;
    g_pgraph[0x008Cu / 4u] = 0x55DE0030u;

    for (i = 0u; i < 32u; i++) {
        g_pgraph[(0x0B00u / 4u) + i] = g_pfb[(0x0240u / 4u) + i];
    }

    g_pgraph[0x0640u / 4u] = 0u;
    g_pgraph[0x0644u / 4u] = 0u;
    g_pgraph[0x0684u / 4u] = fb_map - 1u;
    g_pgraph[0x0688u / 4u] = fb_map - 1u;

    g_pgraph[0x0810u / 4u] = 0x00000000u;
    g_pgraph[0x0608u / 4u] = 0xFFFFFFFFu;

    g_pgraph[0x053Cu / 4u] = 0u;
    g_pgraph[0x0540u / 4u] = 0u;
    g_pgraph[0x0544u / 4u] = 0x00007FFFu;
    g_pgraph[0x0548u / 4u] = 0x00007FFFu;

    /* PFIFO init (nv_hw.c:1379-1413) */
    g_pfifo[0x0140u] = 0x00000000u;
    g_pfifo[0x0141u] = 0x00000001u;
    g_pfifo[0x0480u] = 0x00000000u;
    g_pfifo[0x0494u] = 0x00000000u;
    g_pfifo[0x0481u] = 0x00000100u;
    g_pfifo[0x0490u] = 0x00000000u;
    g_pfifo[0x0491u] = 0x00000000u;
    g_pfifo[0x048Bu] = 0x00001209u;
    g_pfifo[0x0400u] = 0x00000000u;
    g_pfifo[0x0414u] = 0x00000000u;
    g_pfifo[0x0084u] = 0x03000100u;
    g_pfifo[0x0085u] = 0x00000110u;
    g_pfifo[0x0086u] = 0x00000112u;
    g_pfifo[0x0143u] = 0x0000FFFFu;
    g_pfifo[0x0496u] = 0x0000FFFFu;
    g_pfifo[0x0050u] = 0x00000000u;
    g_pfifo[0x0040u] = 0xFFFFFFFFu;
    g_pfifo[0x0415u] = 0x00000001u;
    g_pfifo[0x048Cu] = 0x00000000u;
    g_pfifo[0x04A0u] = 0x00000000u;
    g_pfifo[0x0489u] = 0x000F0078u;
    g_pfifo[0x0488u] = 0x00000001u;
    g_pfifo[0x0480u] = 0x00000001u;
    g_pfifo[0x0494u] = 0x00000001u;
    g_pfifo[0x0495u] = 0x00000001u;
    g_pfifo[0x0140u] = 0x00000001u;

    /* Initialize PVIDEO DMA offsets/limits & keep overlay stopped (nv_hw.c:1433-1438) */
    g_pmc[0x8704u / 4u] = 1u;          /* PVIDEO_STOP */
    g_pmc[0x8140u / 4u] = 0u;          /* PVIDEO_INTR_EN */
    g_pmc[0x8920u / 4u] = 0u;          /* PVIDEO_OFFSET_0 */
    g_pmc[0x8924u / 4u] = 0u;          /* PVIDEO_OFFSET_1 */
    g_pmc[0x8908u / 4u] = fb_map - 1u; /* PVIDEO_LIMIT_0 */
    g_pmc[0x890Cu / 4u] = fb_map - 1u; /* PVIDEO_LIMIT_1 */

    /* Setup 32 KB DMA pushbuffer at fb_usable */
    g_dma_base = (volatile uint32_t *)(g_fb_linear + fb_usable);
    for (i = 0u; i < NV_DMA_SKIPS; i++) {
        g_dma_base[i] = 0x00000000u;
    }
    g_dma_base[0x0u + NV_DMA_SKIPS] = 0x00040000u;
    g_dma_base[0x1u + NV_DMA_SKIPS] = 0x80000010u;
    g_dma_base[0x2u + NV_DMA_SKIPS] = 0x00042000u;
    g_dma_base[0x3u + NV_DMA_SKIPS] = 0x80000011u;
    g_dma_base[0x4u + NV_DMA_SKIPS] = 0x00044000u;
    g_dma_base[0x5u + NV_DMA_SKIPS] = 0x80000012u;
    g_dma_base[0x6u + NV_DMA_SKIPS] = 0x00046000u;
    g_dma_base[0x7u + NV_DMA_SKIPS] = 0x80000013u;
    g_dma_base[0x8u + NV_DMA_SKIPS] = 0x00048000u;
    g_dma_base[0x9u + NV_DMA_SKIPS] = 0x80000014u;
    g_dma_base[0xAu + NV_DMA_SKIPS] = 0x0004A000u;
    g_dma_base[0xBu + NV_DMA_SKIPS] = 0x80000015u;
    g_dma_base[0xCu + NV_DMA_SKIPS] = 0x0004C000u;
    g_dma_base[0xDu + NV_DMA_SKIPS] = 0x80000016u;
    g_dma_base[0xEu + NV_DMA_SKIPS] = 0x0004E000u;
    g_dma_base[0xFu + NV_DMA_SKIPS] = 0x80000017u;

    g_dma_put     = 0u;
    g_dma_current = 16u + NV_DMA_SKIPS;
    g_dma_free    = NV_DMA_MAX_DWORDS - g_dma_current;

    g_cached_bpp        = 0u;
    g_cached_src_pitch  = 0u;
    g_cached_dst_pitch  = 0u;
    g_cached_src_off    = 0xFFFFFFFFu;
    g_cached_dst_off    = 0xFFFFFFFFu;
    g_cached_rop        = 0xFFFFFFFFu;
    g_cached_blit_ck    = 0u;
    g_cached_chroma_bpp = 0u;
    g_cached_chroma_val = 0xFFFFFFFFu;
    g_cached_subch7_obj = 0x80000017u;

    g_stats.active = 1u;

    nv11_bind_surfaces(bpp, pitch, pitch, 0u, 0u);
    if (nv11_dma_start(NV_PATTERN_COLOR_0, 4u)) {
        nv11_dma_next(0xFFFFFFFFu);
        nv11_dma_next(0xFFFFFFFFu);
        nv11_dma_next(0xFFFFFFFFu);
        nv11_dma_next(0xFFFFFFFFu);
    }
    if (nv11_dma_start(NV_ROP_SET, 1u)) {
        nv11_dma_next(0xCCu);
        g_cached_rop = 0xCCu;
    }
    if (nv11_dma_start(NV_CLIP_POINT, 2u)) {
        nv11_dma_next(0u);
        nv11_dma_next(0x7FFF7FFFu);
    }

    hx_nv11_sync();
    return g_stats.active;
}

/* --------------------------------------------------------------------------
 * Public Lifecycle & Allocator API
 * -------------------------------------------------------------------------- */

HX_STDCALL HX_NO_SSE void hx_nv11_init(uint32_t allow_hw) {
    char buf[16];
    uint32_t n;

    g_allow_hw = allow_hw ? 1u : 0u;
    g_allow_hw_ck = 1u;
    buf[0] = '\0';
    n = GetEnvironmentVariableA("HX_NV11_CK", buf, (uint32_t)sizeof(buf));
    if (n > 0u && n < (uint32_t)sizeof(buf) && buf[0] == '0' && buf[1] == '\0') {
        g_allow_hw_ck = 0u;
    }

    if (g_allow_hw) {
        nv11_probe_pci_and_map();
    } else if (!g_probed) {
        /* Still probe read-only PCI identity once for GetDeviceIdentifier */
        nv11_probe_pci_and_map();
    }
    if (!g_allow_hw && g_stats.active) {
        hx_nv11_on_mode_restore();
    }
}

HX_STDCALL HX_NO_SSE void hx_nv11_on_mode_set(void *fb_linear,
                                              uint32_t vram_total,
                                              uint32_t width,
                                              uint32_t height,
                                              uint32_t bpp,
                                              uint32_t pitch) {
    uint32_t i, primary_end, heap_limit;

    if (g_stats.active) {
        hx_nv11_on_mode_restore();
    }

    g_fb_linear = (uint8_t *)fb_linear;
    g_display_bpp = bpp;
    for (i = 0u; i < NV_MAX_ALLOCS; i++) {
        g_allocs[i].offset = 0u;
        g_allocs[i].size   = 0u;
        g_allocs[i].used   = 0u;
    }
    g_heap_start = 0u;
    g_heap_end   = 0u;

    if (!fb_linear || pitch == 0u || height == 0u) {
        return;
    }

    if (g_stats.hw_present && g_stats.vram_bytes >= (4u * 1024u * 1024u)) {
        heap_limit = g_stats.vram_bytes - NV_HEAP_GUARD_BYTES;
    } else {
        heap_limit = vram_total;
    }

    primary_end = (height * pitch + 4095u) & ~4095u;
    if (primary_end < heap_limit) {
        g_heap_start = primary_end;
        g_heap_end   = heap_limit;
    }

    if (g_allow_hw && g_stats.hw_present && !g_stats.faulted &&
        (bpp == 8u || bpp == 16u || bpp == 32u)) {
        (void)nv11_hw_start(width, height, bpp, pitch);
    }
}

HX_STDCALL HX_NO_SSE void hx_nv11_on_mode_restore(void) {
    hx_nv11_overlay_on_mode_restore();
    if (g_stats.active) {
        hx_nv11_sync();
        if (g_pmc) {
            g_pmc[0x8704u / 4u] = 1u; /* disable PVIDEO */
        }
        if (g_pfifo) {
            g_pfifo[0x0480u] = 0u;
            g_pfifo[0x0494u] = 0u;
            g_pfifo[0x0140u] = 0u;
        }
        if (g_pcrtc0) {
            g_pcrtc0[0x0800u / 4u] = 0u;
        }
        g_stats.active = 0u;
        g_cached_subch7_obj = 0u;
    }
}

HX_STDCALL HX_NO_SSE void hx_nv11_shutdown(void) {
    hx_nv11_on_mode_restore();
    if (g_bar0_linear != 0u) {
        dpmi_unmap_phys(g_bar0_linear);
        g_bar0_linear = 0u;
    }
    g_pmc = g_pfifo = g_ptimer = g_pfb = g_pgraph = g_pcrtc0 = g_pramin = g_fifo = HX_NULL;
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_is_active(void) {
    return (g_stats.active && !g_stats.faulted) ? 1u : 0u;
}

HX_STDCALL HX_NO_SSE void *hx_nv11_vram_alloc(uint32_t bytes) {
    uint32_t need, cand, i, free_slot;

    if (!g_fb_linear || bytes == 0u || g_heap_end <= g_heap_start) {
        return HX_NULL;
    }
    need = (bytes + 4095u) & ~4095u;
    if (need > (g_heap_end - g_heap_start)) {
        return HX_NULL;
    }

    free_slot = NV_MAX_ALLOCS;
    for (i = 0u; i < NV_MAX_ALLOCS; i++) {
        if (!g_allocs[i].used) {
            free_slot = i;
            break;
        }
    }
    if (free_slot == NV_MAX_ALLOCS) {
        return HX_NULL;
    }

    /* Simple first-fit scan across active slots */
    cand = g_heap_start;
    while (cand + need <= g_heap_end) {
        uint32_t hit = 0u;
        uint32_t next_cand = cand;
        for (i = 0u; i < NV_MAX_ALLOCS; i++) {
            if (!g_allocs[i].used) continue;
            if (cand < (g_allocs[i].offset + g_allocs[i].size) &&
                (cand + need) > g_allocs[i].offset) {
                uint32_t after = g_allocs[i].offset + g_allocs[i].size;
                if (after > next_cand) next_cand = after;
                hit = 1u;
            }
        }
        if (!hit) {
            g_allocs[free_slot].offset = cand;
            g_allocs[free_slot].size   = need;
            g_allocs[free_slot].used   = 1u;
            return (void *)(g_fb_linear + cand);
        }
        cand = next_cand;
    }

    return HX_NULL;
}

HX_STDCALL HX_NO_SSE void hx_nv11_vram_free(void *ptr) {
    uint32_t off, i;
    if (!ptr || !g_fb_linear) {
        return;
    }
    if ((uint8_t *)ptr < g_fb_linear) {
        return;
    }
    off = (uint32_t)((uint8_t *)ptr - g_fb_linear);
    for (i = 0u; i < NV_MAX_ALLOCS; i++) {
        if (g_allocs[i].used && g_allocs[i].offset == off) {
            g_allocs[i].used   = 0u;
            g_allocs[i].offset = 0u;
            g_allocs[i].size   = 0u;
            return;
        }
    }
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_vram_free_bytes(void) {
    uint32_t total, used = 0u, i;
    if (g_heap_end <= g_heap_start) {
        return 0u;
    }
    total = g_heap_end - g_heap_start;
    for (i = 0u; i < NV_MAX_ALLOCS; i++) {
        if (g_allocs[i].used) {
            used += g_allocs[i].size;
        }
    }
    return (used < total) ? (total - used) : 0u;
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_flip(uint32_t byte_offset) {
    if (!g_stats.active || g_stats.faulted || !g_pcrtc0) {
        return 0u;
    }
    hx_nv11_sync();
    if (g_stats.faulted) {
        return 0u;
    }
    g_pcrtc0[0x0800u / 4u] = byte_offset;
    HX_COMPILER_BARRIER();
    g_stats.hw_flip_ops++;
    return 1u;
}

HX_STDCALL HX_NO_SSE void hx_nv11_get_stats(HX_NV11_STATS *out) {
    uint32_t i;
    uint8_t *d = (uint8_t *)out;
    const uint8_t *s = (const uint8_t *)&g_stats;
    if (!out) {
        return;
    }
    if (g_stats.active && g_fifo) {
        g_stats.last_read_get = nv11_read_get();
        g_stats.last_dma_put  = g_dma_put;
    }
    for (i = 0u; i < (uint32_t)sizeof(HX_NV11_STATS); i++) {
        d[i] = s[i];
    }
}

/* --------------------------------------------------------------------------
 * Hardware 2D Acceleration Dispatch
 * -------------------------------------------------------------------------- */

volatile uint32_t *hx_nv11_get_pmc(void) {
    return g_pmc;
}

uint32_t hx_nv11_get_display_bpp(void) {
    return g_display_bpp;
}

uint32_t HX_STDCALL HX_NO_SSE hx_nv11_ptr_to_offset(const void *ptr, uint32_t *out_off) {
    uintptr_t base = (uintptr_t)g_fb_linear;
    uintptr_t p    = (uintptr_t)ptr;
    uint32_t off;
    if (!g_fb_linear || p < base) {
        return 0u;
    }
    off = (uint32_t)(p - base);
    if (off >= g_stats.vram_usable_bytes || (off & 63u) != 0u) {
        return 0u;
    }
    *out_off = off;
    return 1u;
}

/* --------------------------------------------------------------------------
 * Phase 4C-1: Celsius 3D Pipe Init & Shared DMA Bridge Helpers
 * -------------------------------------------------------------------------- */

static HX_NO_SSE uint32_t nv11_pgraph_idle(void) {
    uint32_t spins = 0u;
    while (g_pgraph[0x0700u / 4u] != 0u) {
        if (++spins > NV_POLL_LIMIT) {
            nv11_fault_disable();
            return 0u;
        }
    }
    return 1u;
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_3d_init_pipe(void) {
    static const uint32_t pipe_6400_tail[25] = {
        0x3F800000u, 0x40000000u, 0x40000000u, 0x40000000u, 0x40000000u,
        0x00000000u, 0x00000000u, 0x3F800000u, 0x00000000u, 0x3F000000u,
        0x3F000000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x3F800000u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
        0x00000000u, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u
    };
    uint32_t is_nv11 = (g_stats.device_id >= 0x0110u && g_stats.device_id <= 0x0113u) ? 1u : 0u;
    uint32_t i;

    if (!g_stats.active || g_stats.faulted || !g_pgraph) {
        return 0u;
    }

    hx_nv11_sync();
    if (g_stats.faulted) {
        return 0u;
    }

    /* Briefly pause PFIFO -> PGRAPH while updating 3D debug & pipe RAM */
    g_pgraph[0x0720u / 4u] = 0u;
    if (!nv11_pgraph_idle()) {
        return 0u;
    }

    /* Zero 3D/clip/state regs (preserve 2D BOFFSET0/1, BBASE0/1, BPITCH0/1, BLIMIT0/1) */
    for (i = 0x0500u; i <= 0x058Cu; i += 4u) g_pgraph[i / 4u] = 0u;
    for (i = 0x0600u; i <= 0x060Cu; i += 4u) g_pgraph[i / 4u] = 0u;
    for (i = 0x0648u; i <= 0x0654u; i += 4u) g_pgraph[i / 4u] = 0u;
    for (i = 0x0660u; i <= 0x066Cu; i += 4u) g_pgraph[i / 4u] = 0u;
    for (i = 0x0678u; i <= 0x0680u; i += 4u) g_pgraph[i / 4u] = 0u;
    for (i = 0x068Cu; i <= 0x06A0u; i += 4u) g_pgraph[i / 4u] = 0u;
    g_pgraph[0x0710u / 4u] = 0u; /* NV10_PGRAPH_SURFACE */
    g_pgraph[0x0714u / 4u] = 0u; /* NV10_PGRAPH_STATE */
    g_pgraph[0x0724u / 4u] = 0u; /* NV04_PGRAPH_BPIXEL */
    for (i = 0x0800u; i <= 0x0814u; i += 4u) g_pgraph[i / 4u] = 0u;
    g_pgraph[0x0830u / 4u] = 0u; /* NV04_PGRAPH_STORED_FMT */
    for (i = 0x0E00u; i <= 0x0EA8u; i += 4u) g_pgraph[i / 4u] = 0u;
    for (i = 0x0F00u; i <= 0x0F4Cu; i += 4u) g_pgraph[i / 4u] = 0u; /* WINCLIP, XFMODE0/1, GLOBALSTATE0/1 */

    /* 3D-enabled PGRAPH debug & channel context defaults (NV11 bit 27 on DEBUG_2) */
    g_pgraph[0x0084u / 4u] = 0x00118700u;
    g_pgraph[0x0088u / 4u] = is_nv11 ? 0x2DF92AD9u : 0x25F92AD9u;
    g_pgraph[0x008Cu / 4u] = 0xF5DE0830u;
    g_pgraph[0x0090u / 4u] = 0x00000000u;

    g_pgraph[0x0E88u / 4u] = 0x08000000u;
    g_pgraph[0x0E9Cu / 4u] = 0x4B7FFFFFu;
    g_pgraph[0x0514u / 4u] = 0x0001FFFFu;
    g_pgraph[0x0E10u / 4u] = 0x00001000u;
    g_pgraph[0x0E14u / 4u] = 0x00001000u;
    g_pgraph[0x0E30u / 4u] = 0x00080008u;
    g_pgraph[0x0E34u / 4u] = 0x00080008u;

    /* Hidden Celsius Transform Pipe RAM load (nv10_gr_load_pipe + nv10_gr_create_pipe) */
    g_pgraph[0x0F40u / 4u] = 0x10000000u;
    g_pgraph[0x0F44u / 4u] = 0x00000000u;

    g_pgraph[0x0F50u / 4u] = 0x000064C0u;
    for (i = 0u; i < 4u; i++) g_pgraph[0x0F54u / 4u] = 0x3F800000u;
    for (i = 0u; i < 4u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;

    g_pgraph[0x0F50u / 4u] = 0x00006AB0u;
    for (i = 0u; i < 3u; i++) g_pgraph[0x0F54u / 4u] = 0x3F800000u;

    g_pgraph[0x0F50u / 4u] = 0x00006A80u;
    for (i = 0u; i < 3u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;

    g_pgraph[0x0F50u / 4u] = 0x00000040u;
    g_pgraph[0x0F54u / 4u] = 0x00000008u;

    g_pgraph[0x0F50u / 4u] = 0x00000200u;
    for (i = 0u; i < 48u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    if (!nv11_pgraph_idle()) {
        return 0u;
    }

    g_pgraph[0x0F40u / 4u] = 0u;
    g_pgraph[0x0F44u / 4u] = 0u;

    /* 0x6400: 211 zeros + 25-word tail (0x3B0 bytes) */
    g_pgraph[0x0F50u / 4u] = 0x00006400u;
    for (i = 0u; i < 211u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    for (i = 0u; i < 25u; i++)  g_pgraph[0x0F54u / 4u] = pipe_6400_tail[i];

    /* 0x6800: 162 zeros + 1.0f + 25 zeros (0x2F0 bytes) */
    g_pgraph[0x0F50u / 4u] = 0x00006800u;
    for (i = 0u; i < 162u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    g_pgraph[0x0F54u / 4u] = 0x3F800000u;
    for (i = 0u; i < 25u; i++)  g_pgraph[0x0F54u / 4u] = 0x00000000u;

    /* 0x6C00: 4 zeros + -1.0f + 7 zeros (0x030 bytes) */
    g_pgraph[0x0F50u / 4u] = 0x00006C00u;
    for (i = 0u; i < 4u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    g_pgraph[0x0F54u / 4u] = 0xBF800000u;
    for (i = 0u; i < 7u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;

    /* 0x7000: 12 zeros + 7*(0x7149F2CA,0,0,0) + 0x7149F2CA + 35 zeros (0x130 bytes) */
    g_pgraph[0x0F50u / 4u] = 0x00007000u;
    for (i = 0u; i < 12u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    for (i = 0u; i < 7u; i++) {
        g_pgraph[0x0F54u / 4u] = 0x7149F2CAu;
        g_pgraph[0x0F54u / 4u] = 0x00000000u;
        g_pgraph[0x0F54u / 4u] = 0x00000000u;
        g_pgraph[0x0F54u / 4u] = 0x00000000u;
    }
    g_pgraph[0x0F54u / 4u] = 0x7149F2CAu;
    for (i = 0u; i < 35u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;

    /* 0x7400, 0x7800, 0x4400, 0x0000, 0x0040 */
    g_pgraph[0x0F50u / 4u] = 0x00007400u;
    for (i = 0u; i < 48u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    g_pgraph[0x0F50u / 4u] = 0x00007800u;
    for (i = 0u; i < 48u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    g_pgraph[0x0F50u / 4u] = 0x00004400u;
    for (i = 0u; i < 32u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    g_pgraph[0x0F50u / 4u] = 0x00000000u;
    for (i = 0u; i < 16u; i++) g_pgraph[0x0F54u / 4u] = 0x00000000u;
    g_pgraph[0x0F50u / 4u] = 0x00000040u;
    for (i = 0u; i < 4u; i++)  g_pgraph[0x0F54u / 4u] = 0x00000000u;

    if (!nv11_pgraph_idle()) {
        return 0u;
    }

    g_pgraph[0x0144u / 4u] = 0x10010100u;                          /* NV10_PGRAPH_CTX_CONTROL */
    g_pgraph[0x0148u / 4u] = g_pgraph[0x0148u / 4u] & 0x00FFFFFFu; /* NV10_PGRAPH_CTX_USER (chid=0) */
    g_pgraph[0x0764u / 4u] = g_pgraph[0x0764u / 4u] & 0xCFFFFFFFu; /* NV10_PGRAPH_FFINTFC_ST2 */
    g_pgraph[0x0714u / 4u] = 0x00000000u;                          /* NV10_PGRAPH_STATE (clean Celsius) */
    g_pgraph[0x0100u / 4u] = 0xFFFFFFFFu;                          /* clear stale INTR bits */
    g_pgraph[0x0720u / 4u] = 0x00000001u;                          /* re-enable PFIFO -> PGRAPH */
    HX_COMPILER_BARRIER();
    return g_stats.faulted ? 0u : 1u;
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_3d_bind(void) {
    if (!g_stats.active || g_stats.faulted) {
        return 0u;
    }
    if (g_cached_subch7_obj != NV_OBJ_HANDLE_CELSIUS_3D) {
        if (!nv11_dma_start(NV_SUBCH7_SET_OBJECT, 1u)) {
            return 0u;
        }
        nv11_dma_next(NV_OBJ_HANDLE_CELSIUS_3D);
        g_cached_subch7_obj = NV_OBJ_HANDLE_CELSIUS_3D;
    }
    g_cached_bpp       = 0u;
    g_cached_src_pitch = 0u;
    g_cached_dst_pitch = 0u;
    g_cached_src_off   = 0xFFFFFFFFu;
    g_cached_dst_off   = 0xFFFFFFFFu;
    g_cached_rop       = 0xFFFFFFFFu;
    return g_stats.faulted ? 0u : 1u;
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_dma_start_pub(uint32_t tag, uint32_t count) {
    if (!g_stats.active || g_stats.faulted) {
        return 0u;
    }
    return nv11_dma_start(tag, count);
}

HX_STDCALL HX_NO_SSE void hx_nv11_dma_next_pub(uint32_t data) {
    nv11_dma_next(data);
}

HX_STDCALL HX_NO_SSE void hx_nv11_kickoff_pub(void) {
    nv11_kickoff();
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_2d_fill_rect(uint32_t dst_off,
                                                   uint32_t pitch,
                                                   uint32_t bpp,
                                                   uint32_t x,
                                                   uint32_t y,
                                                   uint32_t w,
                                                   uint32_t h,
                                                   uint32_t fill_val) {
    if (!g_stats.active || g_stats.faulted || w == 0u || h == 0u || pitch == 0u) {
        return 0u;
    }
    if (bpp != 8u && bpp != 16u && bpp != 32u) {
        return 0u;
    }
    if ((dst_off & 63u) != 0u || (pitch & 63u) != 0u) {
        return 0u;
    }
    nv11_bind_surfaces(bpp, pitch, pitch, dst_off, dst_off);
    if (g_cached_rop != 0xCCu) {
        if (!nv11_dma_start(NV_ROP_SET, 1u)) return 0u;
        nv11_dma_next(0xCCu);
        g_cached_rop = 0xCCu;
    }
    if (!nv11_dma_start(NV_RECT_SOLID_COLOR, 1u)) return 0u;
    nv11_dma_next(fill_val);
    if (!nv11_dma_start(NV_RECT_SOLID_RECTS_0, 2u)) return 0u;
    nv11_dma_next((x << 16) | (y & 0xFFFFu));
    nv11_dma_next((w << 16) | (h & 0xFFFFu));
    nv11_kickoff();
    g_stats.hw_fill_ops++;
    return g_stats.faulted ? 0u : 1u;
}

HX_STDCALL HX_NO_SSE void hx_nv11_get_pgraph_debug(void *out64) {
    uint32_t *d = (uint32_t *)out64;
    if (!d) {
        return;
    }
    if (g_pgraph) {
        d[0]  = g_pgraph[0x0100u / 4u]; /* INTR */
        d[1]  = g_pgraph[0x0104u / 4u]; /* NSTATUS */
        d[2]  = g_pgraph[0x0108u / 4u]; /* NSOURCE */
        d[3]  = g_pgraph[0x0700u / 4u]; /* STATUS */
        d[4]  = g_pgraph[0x0704u / 4u]; /* TRAPPED_ADDR */
        d[5]  = g_pgraph[0x0708u / 4u]; /* TRAPPED_DATA */
        d[8]  = g_pgraph[0x0710u / 4u]; /* SURFACE */
        d[9]  = g_pgraph[0x0714u / 4u]; /* STATE */
        d[10] = g_pgraph[0x0724u / 4u]; /* BPIXEL */
        d[11] = g_pgraph[0x0648u / 4u]; /* BOFFSET2 */
        d[12] = g_pgraph[0x068Cu / 4u]; /* BLIMIT2 */
        d[13] = g_pgraph[0x0148u / 4u]; /* CTX_USER */
        d[14] = g_pgraph[0x014Cu / 4u]; /* CTX_SWITCH1 */
        d[15] = g_pgraph[0x0F00u / 4u]; /* WINCLIP_H0 */
    } else {
        d[0] = d[1] = d[2] = d[3] = d[4] = d[5] = 0u;
        d[8] = d[9] = d[10] = d[11] = d[12] = d[13] = d[14] = d[15] = 0u;
    }
    d[6] = g_fifo ? nv11_read_get() : 0u;
    d[7] = g_dma_put;
}

HX_STDCALL HX_NO_SSE uint32_t hx_nv11_try_blt(const HX_DD_BLT_PARAMS *p) {
    const HX_DD_SURFACE_INFO *dst;
    HX_DD_RECT drect;
    uint32_t dst_off, clip_count, ci;

    if (!g_stats.active || g_stats.faulted || !p || !p->dst || !p->dst->lpSurface) {
        return 0u;
    }
    dst = p->dst;
    if (dst->dwBpp != 8u && dst->dwBpp != 16u && dst->dwBpp != 32u) {
        return 0u;
    }
    if ((dst->lPitch & 63u) != 0u || dst->lPitch == 0u || dst->lPitch > 0xFFFFu) {
        return 0u;
    }
    if (!hx_nv11_ptr_to_offset(dst->lpSurface, &dst_off)) {
        return 0u;
    }

    if (p->dstRect != HX_NULL) {
        drect = *p->dstRect;
    } else {
        drect.left = 0;
        drect.top = 0;
        drect.right = (int32_t)dst->dwWidth;
        drect.bottom = (int32_t)dst->dwHeight;
    }
    if (drect.right <= drect.left || drect.bottom <= drect.top) {
        return 1u;
    }

    clip_count = (p->clipCount > 0u && p->clipRects != HX_NULL) ? p->clipCount : 1u;

    /* Case 1: Hardware Solid Fill (GdiRect) */
    if ((p->dwFlags & HX_DDBLT_COLORFILL) != 0u) {
        uint32_t emitted = 0u;
        nv11_bind_surfaces(dst->dwBpp, dst->lPitch, dst->lPitch, dst_off, dst_off);
        if (g_cached_rop != 0xCCu) {
            if (!nv11_dma_start(NV_ROP_SET, 1u)) return 0u;
            nv11_dma_next(0xCCu);
            g_cached_rop = 0xCCu;
        }
        if (!nv11_dma_start(NV_RECT_SOLID_COLOR, 1u)) return 0u;
        nv11_dma_next(p->dwFillColor);

        for (ci = 0u; ci < clip_count; ci++) {
            HX_DD_RECT clip;
            int32_t cx0, cy0, cx1, cy1;
            uint32_t w, h;
            if (p->clipCount > 0u && p->clipRects != HX_NULL) {
                clip = p->clipRects[ci];
                if (clip.left < 0) clip.left = 0;
                if (clip.top < 0) clip.top = 0;
                if (clip.right > (int32_t)dst->dwWidth) clip.right = (int32_t)dst->dwWidth;
                if (clip.bottom > (int32_t)dst->dwHeight) clip.bottom = (int32_t)dst->dwHeight;
            } else {
                clip.left = 0; clip.top = 0;
                clip.right = (int32_t)dst->dwWidth; clip.bottom = (int32_t)dst->dwHeight;
            }
            cx0 = (drect.left > clip.left) ? drect.left : clip.left;
            cy0 = (drect.top > clip.top) ? drect.top : clip.top;
            cx1 = (drect.right < clip.right) ? drect.right : clip.right;
            cy1 = (drect.bottom < clip.bottom) ? drect.bottom : clip.bottom;
            if (cx1 <= cx0 || cy1 <= cy0) continue;
            w = (uint32_t)(cx1 - cx0);
            h = (uint32_t)(cy1 - cy0);
            if (!nv11_dma_start(NV_RECT_SOLID_RECTS_0, 2u)) return 0u;
            nv11_dma_next(((uint32_t)cx0 << 16) | ((uint32_t)cy0 & 0xFFFFu));
            nv11_dma_next((w << 16) | (h & 0xFFFFu));
            emitted = 1u;
        }
        if (emitted) {
            nv11_kickoff();
            g_stats.hw_fill_ops++;
        }
        return g_stats.faulted ? 0u : 1u;
    }

    /* Source-based HW blits require VRAM source and no DstColorKey */
    if (!p->src || !p->src->lpSurface) {
        return 0u;
    }
    if ((p->dwFlags & (HX_DDBLT_KEYDEST | HX_DDBLT_KEYDESTOVERRIDE)) != 0u) {
        return 0u;
    }
    {
        const HX_DD_SURFACE_INFO *src = p->src;
        HX_DD_RECT srect;
        uint32_t src_off;
        int32_t src_w, src_h, dst_w, dst_h;
        uint32_t is_stretch, is_conv;
        uint32_t use_sck = 0u, sck_lo = 0u, sck_hi = 0u;

        if ((p->dwFlags & HX_DDBLT_KEYSRCOVERRIDE) != 0u) {
            use_sck = 1u;
            sck_lo = p->dwOvrSrcCkLow;
            sck_hi = p->dwOvrSrcCkHigh;
        } else if ((p->dwFlags & HX_DDBLT_KEYSRC) != 0u) {
            use_sck = 1u;
            sck_lo = src->dwSrcCkLow;
            sck_hi = src->dwSrcCkHigh;
        }
        if (use_sck && (!g_allow_hw_ck || sck_lo != sck_hi)) {
            return 0u;
        }

        if ((src->lPitch & 63u) != 0u || src->lPitch == 0u || src->lPitch > 0xFFFFu) {
            return 0u;
        }
        if (!hx_nv11_ptr_to_offset(src->lpSurface, &src_off)) {
            return 0u;
        }

        if (p->srcRect != HX_NULL) {
            srect = *p->srcRect;
        } else {
            srect.left = 0;
            srect.top = 0;
            srect.right = (int32_t)src->dwWidth;
            srect.bottom = (int32_t)src->dwHeight;
        }
        if (srect.left < 0) srect.left = 0;
        if (srect.top < 0) srect.top = 0;
        if (srect.right > (int32_t)src->dwWidth) srect.right = (int32_t)src->dwWidth;
        if (srect.bottom > (int32_t)src->dwHeight) srect.bottom = (int32_t)src->dwHeight;

        src_w = srect.right - srect.left;
        src_h = srect.bottom - srect.top;
        dst_w = drect.right - drect.left;
        dst_h = drect.bottom - drect.top;
        if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
            return 1u;
        }

        is_stretch = (dst_w != src_w || dst_h != src_h) ? 1u : 0u;
        is_conv    = (src->dwBpp != dst->dwBpp || src->dwFourCC != 0u) ? 1u : 0u;

        /* Case 2: 1:1 same-bpp VRAM->VRAM ImageBlit (opaque or single SrcColorKey) */
        if (!is_stretch && !is_conv) {
            uint32_t emitted = 0u;
            nv11_bind_surfaces(dst->dwBpp, src->lPitch, dst->lPitch, src_off, dst_off);
            if (g_cached_blit_ck != use_sck) {
                if (!nv11_dma_start(NV_BLIT_SET_OBJECT, 1u)) return 0u;
                nv11_dma_next(use_sck ? NV_OBJ_HANDLE_BLIT_CHROMA : NV_OBJ_HANDLE_BLIT_OPAQUE);
                g_cached_blit_ck = use_sck;
            }
            if (use_sck) {
                uint32_t cfmt, cval;
                if (dst->dwBpp == 16u) {
                    cfmt = NV_CHROMA_FORMAT_DEPTH16;
                    cval = 0xFFFF0000u | (sck_lo & 0xFFFFu);
                } else if (dst->dwBpp == 32u) {
                    cfmt = NV_CHROMA_FORMAT_DEPTH24;
                    cval = 0xFF000000u | (sck_lo & 0x00FFFFFFu);
                } else {
                    cfmt = NV_CHROMA_FORMAT_DEPTH8;
                    cval = 0xFF000000u | (sck_lo & 0xFFu);
                }
                if (g_cached_chroma_bpp != dst->dwBpp || g_cached_chroma_val != cval) {
                    if (!nv11_dma_start(NV_CHROMA_FORMAT, 2u)) return 0u;
                    nv11_dma_next(cfmt);
                    nv11_dma_next(cval);
                    g_cached_chroma_bpp = dst->dwBpp;
                    g_cached_chroma_val = cval;
                }
            }
            if (g_cached_rop != 0xCCu) {
                if (!nv11_dma_start(NV_ROP_SET, 1u)) return 0u;
                nv11_dma_next(0xCCu);
                g_cached_rop = 0xCCu;
            }
            for (ci = 0u; ci < clip_count; ci++) {
                HX_DD_RECT clip;
                int32_t cx0, cy0, cx1, cy1, sx0, sy0;
                uint32_t w, h;
                if (p->clipCount > 0u && p->clipRects != HX_NULL) {
                    clip = p->clipRects[ci];
                    if (clip.left < 0) clip.left = 0;
                    if (clip.top < 0) clip.top = 0;
                    if (clip.right > (int32_t)dst->dwWidth) clip.right = (int32_t)dst->dwWidth;
                    if (clip.bottom > (int32_t)dst->dwHeight) clip.bottom = (int32_t)dst->dwHeight;
                } else {
                    clip.left = 0; clip.top = 0;
                    clip.right = (int32_t)dst->dwWidth; clip.bottom = (int32_t)dst->dwHeight;
                }
                cx0 = (drect.left > clip.left) ? drect.left : clip.left;
                cy0 = (drect.top > clip.top) ? drect.top : clip.top;
                cx1 = (drect.right < clip.right) ? drect.right : clip.right;
                cy1 = (drect.bottom < clip.bottom) ? drect.bottom : clip.bottom;
                if (cx1 <= cx0 || cy1 <= cy0) continue;
                sx0 = srect.left + (cx0 - drect.left);
                sy0 = srect.top + (cy0 - drect.top);
                w = (uint32_t)(cx1 - cx0);
                h = (uint32_t)(cy1 - cy0);
                if (!nv11_dma_start(NV_BLIT_POINT_SRC, 3u)) return 0u;
                nv11_dma_next(((uint32_t)sy0 << 16) | ((uint32_t)sx0 & 0xFFFFu));
                nv11_dma_next(((uint32_t)cy0 << 16) | ((uint32_t)cx0 & 0xFFFFu));
                nv11_dma_next((h << 16) | (w & 0xFFFFu));
                emitted = 1u;
            }
            if (emitted) {
                nv11_kickoff();
                if (use_sck) {
                    g_stats.hw_ck_blit_ops++;
                } else {
                    g_stats.hw_blit_ops++;
                }
            }
            return g_stats.faulted ? 0u : 1u;
        }

        /* Case 3: Hardware ScaledImage (0x77) does not support SrcColorKey */
        if (use_sck) {
            return 0u;
        }

        /* Case 3: Hardware ScaledImage (0x77) for 16/32bpp RGB or YUY2/UYVY -> RGB */
        if (((src->dwFourCC == HX_FOURCC_YUY2 || src->dwFourCC == HX_FOURCC_UYVY) ||
             (src->dwFourCC == 0u && (src->dwBpp == 16u || src->dwBpp == 32u))) &&
            (dst->dwBpp == 16u || dst->dwBpp == 32u) &&
            src_w >= 2 && src_h >= 2 &&
            src->dwWidth <= 2046u && src->dwHeight <= 2046u) {
            uint32_t dsdx = hx_udiv64_32(((uint64_t)(uint32_t)src_w << 20), (uint32_t)dst_w);
            uint32_t dtdy = hx_udiv64_32(((uint64_t)(uint32_t)src_h << 20), (uint32_t)dst_h);
            uint32_t sfmt;
            uint32_t is_yuv = (src->dwFourCC == HX_FOURCC_YUY2 || src->dwFourCC == HX_FOURCC_UYVY) ? 1u : 0u;
            if (src->dwFourCC == HX_FOURCC_YUY2) {
                sfmt = NV_STRETCH_BLIT_FORMAT_YUYV;
            } else if (src->dwFourCC == HX_FOURCC_UYVY) {
                sfmt = NV_STRETCH_BLIT_FORMAT_UYVY;
            } else {
                sfmt = (src->dwBpp == 16u) ? NV_STRETCH_BLIT_FORMAT_DEPTH16
                                           : NV_STRETCH_BLIT_FORMAT_X8R8G8B8;
            }
            uint32_t src_pitch_flags = src->lPitch | (1u << 16) | (1u << 24); /* ORIGIN_CENTER | BILINEAR */
            uint32_t src_point = (((uint32_t)srect.top << 20) & 0xFFFF0000u) |
                                 (((uint32_t)srect.left << 4) & 0xFFFFu);
            uint32_t dst_point = (((uint32_t)drect.top << 16) & 0xFFFF0000u) |
                                 ((uint32_t)drect.left & 0xFFFFu);
            uint32_t dst_size  = ((uint32_t)dst_h << 16) | ((uint32_t)dst_w & 0xFFFFu);
            uint32_t emitted = 0u;

            nv11_bind_surfaces(dst->dwBpp, dst->lPitch, dst->lPitch, dst_off, dst_off);
            if (g_cached_subch7_obj != 0x80000017u) {
                if (!nv11_dma_start(NV_SUBCH7_SET_OBJECT, 1u)) return 0u;
                nv11_dma_next(0x80000017u);
                g_cached_subch7_obj = 0x80000017u;
            }
            if (!nv11_dma_start(NV_STRETCH_BLIT_FORMAT, 2u)) return 0u;
            nv11_dma_next(sfmt);
            nv11_dma_next(NV_STRETCH_BLIT_OPERATION_COPY);

            for (ci = 0u; ci < clip_count; ci++) {
                HX_DD_RECT clip;
                int32_t cx0, cy0, cx1, cy1;
                uint32_t cw, ch;
                if (p->clipCount > 0u && p->clipRects != HX_NULL) {
                    clip = p->clipRects[ci];
                    if (clip.left < 0) clip.left = 0;
                    if (clip.top < 0) clip.top = 0;
                    if (clip.right > (int32_t)dst->dwWidth) clip.right = (int32_t)dst->dwWidth;
                    if (clip.bottom > (int32_t)dst->dwHeight) clip.bottom = (int32_t)dst->dwHeight;
                } else {
                    clip.left = 0; clip.top = 0;
                    clip.right = (int32_t)dst->dwWidth; clip.bottom = (int32_t)dst->dwHeight;
                }
                cx0 = (drect.left > clip.left) ? drect.left : clip.left;
                cy0 = (drect.top > clip.top) ? drect.top : clip.top;
                cx1 = (drect.right < clip.right) ? drect.right : clip.right;
                cy1 = (drect.bottom < clip.bottom) ? drect.bottom : clip.bottom;
                if (cx1 <= cx0 || cy1 <= cy0) continue;
                cw = (uint32_t)(cx1 - cx0);
                ch = (uint32_t)(cy1 - cy0);

                /* NV quirk (nv_video.c:608) */
                if (!nv11_dma_start(NV_RECT_SOLID_COLOR, 1u)) return 0u;
                nv11_dma_next(0u);

                if (!nv11_dma_start(NV_STRETCH_BLIT_CLIP_POINT, 6u)) return 0u;
                nv11_dma_next(((uint32_t)cy0 << 16) | ((uint32_t)cx0 & 0xFFFFu));
                nv11_dma_next((ch << 16) | (cw & 0xFFFFu));
                nv11_dma_next(dst_point);
                nv11_dma_next(dst_size);
                nv11_dma_next(dsdx);
                nv11_dma_next(dtdy);

                if (!nv11_dma_start(NV_STRETCH_BLIT_SRC_SIZE, 4u)) return 0u;
                nv11_dma_next(((uint32_t)src->dwHeight << 16) | (src->dwWidth & 0xFFFFu));
                nv11_dma_next(src_pitch_flags);
                nv11_dma_next(src_off);
                nv11_dma_next(src_point);
                emitted = 1u;
            }
            if (emitted) {
                nv11_kickoff();
                g_stats.hw_stretch_ops++;
                if (is_yuv) {
                    hx_nv11_note_ovl_yuv_blit();
                }
            }
            return g_stats.faulted ? 0u : 1u;
        }
    }

    return 0u;
}
