/*
 * V2PROBE.EXE - Safe 3dfx Voodoo2 (SST-2 / CVG) Hardware & RAMDAC Probe
 *
 * Milestone 4 Phase 4-0 probe for HX-DOS-X.
 * Collects real-hardware ground truth before implementing Phase 4B (SST-2 HAL):
 *   1. CPUID vendor, family/model/stepping, MMX/FXSR/SSE1/SSE2/MTRR, RDTSC Hz
 *   2. PCI scan (0xCF8/0xCFC) for 3dfx (121A) and NVIDIA (10DE) devices
 *   3. Read-only Voodoo2 BAR0 MMIO snapshot (status, fbiInit0..7, video, stats)
 *   4. Non-disruptive external RAMDAC detection (ICS5342 / ATT20C409 / TI TVP3409)
 *      mirroring refs/voodoo2/glide/glide3x/cvg/init/dac.c sst1InitDacDetect().
 *      Safety gate: runs ONLY when fbiInit0[0] == vgaPassPowerOn (VGA pass-through
 *      active so display remains on GeForce2 MX; on this card 0 = pass-through,
 *      1 = Voodoo2 owns monitor per sst1init.c:396) and status.fbiBusy == 0.
 *      NEVER modifies fbiInit0.
 *
 * Logs simultaneously to stdout and V2PROBE.TXT in the current directory.
 * Strictly freestanding C11, HX_NO_SSE (zero SSE2, zero CRT / libgcc).
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"

#define STD_OUTPUT_HANDLE       ((uint32_t)-11)
#define HX_GENERIC_WRITE        0x40000000u
#define HX_CREATE_ALWAYS        2u
#define HX_FILE_ATTR_NORM       0x00000080u
#define HX_INVALID_HANDLE       ((void *)(intptr_t)-1)

/* PCI config offsets for Voodoo2 (SST-2 / CVG) */
#define V2_VENDOR_ID            0x121Au
#define V2_DEVICE_ID            0x0002u
#define NV_VENDOR_ID            0x10DEu
#define V2_PCI_INIT_ENABLE      0x40u
#define V2_PCI_BUS_SNOOP0       0x44u
#define V2_PCI_BUS_SNOOP1       0x48u
#define V2_PCI_CFG_STATUS       0x4Cu

#define SST_INITWR_EN           (1u << 0)
#define SST_PCI_FIFOWR_EN       (1u << 1)
#define SST_FBIINIT23_REMAP     (1u << 2)
#define SST_SCANLINE_SLI_SLV    (1u << 11)

/* BAR0 MMIO byte offsets (verified against cvgregs.h) */
#define V2_MMIO_SIZE            0x01000000u /* 16 MB BAR0 */
#define V2_REG_STATUS           (0x000u >> 2)
#define V2_REG_PIXELS_IN        (0x14Cu >> 2)
#define V2_REG_CHROMA_FAIL      (0x150u >> 2)
#define V2_REG_ZFUNC_FAIL       (0x154u >> 2)
#define V2_REG_AFUNC_FAIL       (0x158u >> 2)
#define V2_REG_PIXELS_OUT       (0x15Cu >> 2)
#define V2_REG_CMDFIFO_BASE     (0x1E0u >> 2)
#define V2_REG_CMDFIFO_DEPTH    (0x1F4u >> 2)
#define V2_REG_CMDFIFO_HOLES    (0x1F8u >> 2)
#define V2_REG_FBIINIT4         (0x200u >> 2)
#define V2_REG_VRETRACE         (0x204u >> 2)
#define V2_REG_BACKPORCH        (0x208u >> 2)
#define V2_REG_VIDEODIM         (0x20Cu >> 2)
#define V2_REG_FBIINIT0         (0x210u >> 2)
#define V2_REG_FBIINIT1         (0x214u >> 2)
#define V2_REG_FBIINIT2         (0x218u >> 2) /* remapped to SST_DAC_RD_DATA */
#define V2_REG_FBIINIT3         (0x21Cu >> 2)
#define V2_REG_HSYNC            (0x220u >> 2)
#define V2_REG_VSYNC            (0x224u >> 2)
#define V2_REG_DACDATA          (0x22Cu >> 2)
#define V2_REG_FBIINIT5         (0x244u >> 2)
#define V2_REG_FBIINIT6         (0x248u >> 2)
#define V2_REG_FBIINIT7         (0x24Cu >> 2)
#define V2_REG_SWAP_HISTORY     (0x258u >> 2)
#define V2_REG_TRIANGLES_OUT    (0x25Cu >> 2)

/* Status & fbiInit bits (cvgdefs.h / sst1init.h) */
#define SST_FIFOLEVEL_MASK      0x3Fu
#define SST_VRETRACE            (1u << 6)
#define SST_FBI_BUSY            (1u << 7)
#define SST_TREX_BUSY           (1u << 8)
#define SST_BUSY                (1u << 9)
#define SST_EN_VGA_PASSTHRU     (1u << 0)
#define SST_VIDEO_RESET         (1u << 8)
#define SST_EN_DRAM_REFRESH     (1u << 22)
#define SST_EN_CMDFIFO          (1u << 8)

/* DAC access bits */
#define SST_DACDATA_DATA        0xFFu
#define SST_DACDATA_ADDR_SHIFT  8u
#define SST_DACDATA_RD          (1u << 11)

#define SST_DACREG_WMA                  0x0u
#define SST_DACREG_RMR                  0x2u
#define SST_DACREG_ICS_PLLADDR_DATA     0x5u
#define SST_DACREG_ICS_PLLADDR_RD       0x7u
#define SST_DACREG_ICS_PLLADDR_VCLK1    0x1u
#define SST_DACREG_ICS_PLLADDR_VCLK7    0x7u
#define SST_DACREG_ICS_PLLADDR_GCLK1    0xBu
#define SST_DACREG_ICS_GCLK1_DEFAULT    0x79u
#define SST_DACREG_ICS_VCLK1_DEFAULT    0x55u
#define SST_DACREG_ICS_VCLK7_DEFAULT    0x71u
#define SST_DACREG_INDEX_CR0            0x1u
#define SST_DACREG_INDEX_MIR            0x2u
#define SST_DACREG_INDEX_DIR            0x3u
#define SST_DACREG_MIR_ATT              0x84u
#define SST_DACREG_DIR_ATT              0x09u
#define SST_DACREG_MIR_TI               0x97u
#define SST_DACREG_DIR_TI               0x09u
#define SST_DACREG_CR0_INDEXED          0x01u
#define SST_DACREG_CR0_8BIT             0x02u

/* DKRNL32 imports */
extern void *  HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern HX_BOOL HX_STDCALL WriteFile(void *hFile, const void *lpBuffer, uint32_t nBytes, uint32_t *lpWritten, void *lpOv);
extern void *  HX_STDCALL CreateFileA(const char *path, uint32_t acc, uint32_t sh, void *sec, uint32_t disp, uint32_t attr, void *tpl);
extern HX_BOOL HX_STDCALL CloseHandle(void *h);
extern void    HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));

static void *g_hOut = HX_NULL;
static void *g_hLog = HX_INVALID_HANDLE;

static uint32_t c_len(const char *s) {
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

HX_NO_SSE static void log_str(const char *s) {
    uint32_t len = c_len(s);
    uint32_t w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, len, &w, HX_NULL);
    if (g_hLog != HX_INVALID_HANDLE) WriteFile(g_hLog, s, len, &w, HX_NULL);
}

HX_NO_SSE static void log_u32(uint32_t v) {
    char buf[16], rev[16];
    int i = 0, r = 0;
    if (v == 0u) {
        buf[i++] = '0';
    } else {
        while (v != 0u) {
            uint32_t q = v / 10u;
            rev[r++] = (char)('0' + (v - q * 10u));
            v = q;
        }
        while (r > 0) buf[i++] = rev[--r];
    }
    buf[i] = '\0';
    log_str(buf);
}

HX_NO_SSE static void log_u64(uint64_t v) {
    char buf[24], rev[24];
    int i = 0, r = 0;
    if (v == 0u) {
        buf[i++] = '0';
    } else {
        while (v != 0u) {
            uint64_t q = hx_udiv64_32(v, 10u);
            uint32_t rem = (uint32_t)(v - q * 10u);
            rev[r++] = (char)('0' + rem);
            v = q;
        }
        while (r > 0) buf[i++] = rev[--r];
    }
    buf[i] = '\0';
    log_str(buf);
}

HX_NO_SSE static void log_hex_w(uint32_t v, int width) {
    static const char hx[] = "0123456789ABCDEF";
    char buf[12];
    int i = 0;
    buf[i++] = '0';
    buf[i++] = 'x';
    int start = (width > 0) ? ((width - 1) * 4) : 28;
    int started = (width > 0) ? 1 : 0;
    for (int sh = start; sh >= 0; sh -= 4) {
        uint32_t nib = (v >> sh) & 0xFu;
        if (nib != 0u || started || sh == 0) {
            started = 1;
            buf[i++] = hx[nib];
        }
    }
    buf[i] = '\0';
    log_str(buf);
}

/* ============================================================================
 * CPUID, P6 Fence, PCI Config Space & DPMI Physical Memory Mapping
 * ============================================================================ */

HX_NO_SSE static void do_cpuid(uint32_t leaf, uint32_t *ea, uint32_t *eb, uint32_t *ec, uint32_t *ed) {
    __asm__ volatile("cpuid"
                     : "=a"(*ea), "=b"(*eb), "=c"(*ec), "=d"(*ed)
                     : "a"(leaf), "c"(0u));
}

static volatile uint32_t g_p6_fence_var = 0u;

HX_NO_SSE static inline void p6_fence(void) {
    uint32_t tmp = 0u;
    __asm__ volatile("xchg %0, %1" : "+r"(tmp), "+m"(g_p6_fence_var) : : "memory");
}

HX_NO_SSE static uint32_t pci_cfg_addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    return 0x80000000u
         | ((uint32_t)bus << 16)
         | ((uint32_t)(dev & 0x1Fu) << 11)
         | ((uint32_t)(fn & 0x07u) << 8)
         | ((uint32_t)(off & 0xFCu));
}

HX_NO_SSE static uint32_t pci_cfg_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    hx_outl(0xCF8u, pci_cfg_addr(bus, dev, fn, off));
    return hx_inl(0xCFCu);
}

HX_NO_SSE static void pci_cfg_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t val) {
    hx_outl(0xCF8u, pci_cfg_addr(bus, dev, fn, off));
    hx_outl(0xCFCu, val);
}

static volatile uint32_t g_dpmi_phys __asm__("_hx_v2p_dpmi_phys") = 0u;
static volatile uint32_t g_dpmi_size __asm__("_hx_v2p_dpmi_size") = 0u;
static volatile uint32_t g_dpmi_lin  __asm__("_hx_v2p_dpmi_lin")  = 0u;
static volatile uint8_t  g_dpmi_err  __asm__("_hx_v2p_dpmi_err")  = 0u;

HX_NO_SSE static uint32_t dpmi_map_phys(uint32_t phys, uint32_t size) {
    g_dpmi_phys = phys;
    g_dpmi_size = size;
    g_dpmi_lin  = 0u;
    g_dpmi_err  = 0u;

    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "movl _hx_v2p_dpmi_phys, %%eax\n\t"
        "movw %%ax, %%cx\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%bx\n\t"
        "movl _hx_v2p_dpmi_size, %%eax\n\t"
        "movw %%ax, %%di\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%si\n\t"
        "movw $0x0800, %%ax\n\t"
        "int $0x31\n\t"
        "jc 1f\n\t"
        "shll $16, %%ebx\n\t"
        "movzwl %%cx, %%ecx\n\t"
        "orl %%ecx, %%ebx\n\t"
        "movl %%ebx, _hx_v2p_dpmi_lin\n\t"
        "jmp 2f\n\t"
        "1:\n\t"
        "movb $1, _hx_v2p_dpmi_err\n\t"
        "2:\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        ::: "eax", "ecx", "cc", "memory"
    );

    return g_dpmi_err ? 0u : g_dpmi_lin;
}

HX_NO_SSE static void dpmi_unmap_phys(uint32_t lin) {
    if (lin == 0u) return;
    g_dpmi_lin = lin;

    __asm__ volatile(
        "pushl %%ebx\n\t"
        "movl _hx_v2p_dpmi_lin, %%eax\n\t"
        "movw %%ax, %%cx\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%bx\n\t"
        "movw $0x0801, %%ax\n\t"
        "int $0x31\n\t"
        "popl %%ebx\n\t"
        ::: "eax", "ecx", "cc", "memory"
    );
}

/* ============================================================================
 * Voodoo2 Idle & Safe External RAMDAC Detection Helpers
 * ============================================================================ */

HX_NO_SSE static uint32_t v2_idle_fbi_nonop(volatile uint32_t *mmio) {
    uint32_t ok_cnt = 0u;
    for (uint32_t i = 0u; i < 2000000u; i++) {
        uint32_t st = mmio[V2_REG_STATUS];
        if ((st & SST_FBI_BUSY) == 0u) {
            if (++ok_cnt >= 3u) return 1u;
        } else {
            ok_cnt = 0u;
        }
    }
    return 0u;
}

HX_NO_SSE static void v2_dac_wr(volatile uint32_t *mmio, uint32_t addr, uint32_t data) {
    mmio[V2_REG_DACDATA] = (data & SST_DACDATA_DATA) | ((addr & 0x7u) << SST_DACDATA_ADDR_SHIFT);
    p6_fence();
    (void)v2_idle_fbi_nonop(mmio);
}

HX_NO_SSE static uint32_t v2_dac_rd(volatile uint32_t *mmio, uint32_t addr) {
    mmio[V2_REG_DACDATA] = ((addr & 0x7u) << SST_DACDATA_ADDR_SHIFT) | SST_DACDATA_RD;
    p6_fence();
    (void)v2_idle_fbi_nonop(mmio);
    return mmio[V2_REG_FBIINIT2] & SST_DACDATA_DATA;
}

HX_NO_SSE static void probe_voodoo2_board(uint32_t idx, uint8_t bus, uint8_t dev, uint8_t fn,
                                        uint32_t vid_did, uint32_t rev_cls, uint32_t cmd_sts,
                                        uint32_t bar0_raw) {
    uint32_t init_en = pci_cfg_read32(bus, dev, fn, V2_PCI_INIT_ENABLE);
    uint32_t snoop0  = pci_cfg_read32(bus, dev, fn, V2_PCI_BUS_SNOOP0);
    uint32_t snoop1  = pci_cfg_read32(bus, dev, fn, V2_PCI_BUS_SNOOP1);
    uint32_t cfg_sts = pci_cfg_read32(bus, dev, fn, V2_PCI_CFG_STATUS);

    log_str("[VOODOO2_PCI #"); log_u32(idx); log_str("]\r\n");
    log_str("  BDF="); log_u32(bus); log_str(":"); log_u32(dev); log_str("."); log_u32(fn);
    log_str("  VID:DID="); log_hex_w(vid_did & 0xFFFFu, 4); log_str(":"); log_hex_w(vid_did >> 16, 4);
    log_str("  Rev="); log_hex_w(rev_cls & 0xFFu, 2);
    log_str("  Class="); log_hex_w(rev_cls >> 8, 6);
    log_str("\r\n");
    log_str("  Cmd="); log_hex_w(cmd_sts & 0xFFFFu, 4);
    log_str("  Status="); log_hex_w(cmd_sts >> 16, 4);
    log_str("  BAR0="); log_hex_w(bar0_raw, 8);
    log_str("\r\n");
    log_str("  initEnable(0x40)="); log_hex_w(init_en, 8);
    log_str("  initWrEn="); log_u32(init_en & 1u);
    log_str("  pciFifoWrEn="); log_u32((init_en >> 1) & 1u);
    log_str("  fbiInit23Remap="); log_u32((init_en >> 2) & 1u);
    log_str("  sliSlave="); log_u32((init_en >> 11) & 1u);
    log_str("  chuckRev="); log_u32((init_en >> 12) & 0xFu);
    log_str("  chuckMfg="); log_u32((init_en >> 16) & 0xFu);
    log_str("\r\n");
    log_str("  busSnoop0(0x44)="); log_hex_w(snoop0, 8);
    log_str("  busSnoop1(0x48)="); log_hex_w(snoop1, 8);
    log_str("  cfgStatus(0x4C)="); log_hex_w(cfg_sts, 8);
    log_str("\r\n");

    uint32_t bar0_phys = bar0_raw & 0xFFFFFFF0u;
    if (bar0_phys == 0u || (cmd_sts & 0x2u) == 0u) {
        log_str("[VOODOO2_MMIO #"); log_u32(idx); log_str("] SKIPPED (BAR0=0 or MemSpace disabled)\r\n");
        return;
    }

    uint32_t lin = dpmi_map_phys(bar0_phys, V2_MMIO_SIZE);
    if (lin == 0u) {
        log_str("[VOODOO2_MMIO #"); log_u32(idx); log_str("] ERROR: DPMI 0800h map failed\r\n");
        return;
    }

    volatile uint32_t *mmio = (volatile uint32_t *)lin;

    /* 3. Strict Read-Only MMIO Snapshot (ZERO writes) */
    uint32_t st       = mmio[V2_REG_STATUS];
    uint32_t init0    = mmio[V2_REG_FBIINIT0];
    uint32_t init1    = mmio[V2_REG_FBIINIT1];
    uint32_t init2    = mmio[V2_REG_FBIINIT2];
    uint32_t init3    = mmio[V2_REG_FBIINIT3];
    uint32_t init4    = mmio[V2_REG_FBIINIT4];
    uint32_t init5    = mmio[V2_REG_FBIINIT5];
    uint32_t init6    = mmio[V2_REG_FBIINIT6];
    uint32_t init7    = mmio[V2_REG_FBIINIT7];
    uint32_t vdim     = mmio[V2_REG_VIDEODIM];
    uint32_t hsync    = mmio[V2_REG_HSYNC];
    uint32_t vsync    = mmio[V2_REG_VSYNC];
    uint32_t bporch   = mmio[V2_REG_BACKPORCH];
    uint32_t swaphist = mmio[V2_REG_SWAP_HISTORY];
    uint32_t tris_out = mmio[V2_REG_TRIANGLES_OUT];
    uint32_t pix_in   = mmio[V2_REG_PIXELS_IN];
    uint32_t pix_out  = mmio[V2_REG_PIXELS_OUT];

    uint32_t vga_pass      = init0 & 1u;
    uint32_t vid_reset     = (init1 >> 8) & 1u;
    uint32_t fbi_cfg       = (init3 >> 8) & 7u;
    uint32_t vga_pwr_on    = (init3 >> 11) & 1u; /* Spec r1.16 p.70: fbiInit3[11]=VGA_PASS reset */
    uint32_t hardcode_bar0 = (init3 >> 12) & 1u; /* Spec r1.16 p.70: fbiInit3[12]=Hardcode 0x10000000 */
    uint32_t fbi_bid       = ((init5 >> 5) & 0xFu) | ((init7 & 1u) << 4);
    uint32_t sli_pin       = (init5 >> 14) & 1u;
    uint32_t cmd_fifo_en   = (init7 >> 8) & 1u;

    log_str("[VOODOO2_MMIO #"); log_u32(idx); log_str("] phys="); log_hex_w(bar0_phys, 8);
    log_str(" lin="); log_hex_w(lin, 8); log_str("\r\n");
    log_str("  status="); log_hex_w(st, 8);
    log_str("  pciFifoFree="); log_u32(st & SST_FIFOLEVEL_MASK);
    log_str("  vRetrace="); log_u32((st >> 6) & 1u);
    log_str("  fbiBusy="); log_u32((st >> 7) & 1u);
    log_str("  trexBusy="); log_u32((st >> 8) & 1u);
    log_str("  sstBusy="); log_u32((st >> 9) & 1u);
    log_str("  dispBuf="); log_u32((st >> 10) & 3u);
    log_str("  memFifoFree="); log_u32((st >> 12) & 0xFFFFu);
    log_str("  swapPending="); log_u32((st >> 28) & 7u);
    log_str("\r\n");
    log_str("  fbiInit0="); log_hex_w(init0, 8);
    log_str("  fbiInit1="); log_hex_w(init1, 8);
    log_str("  fbiInit2="); log_hex_w(init2, 8);
    log_str("  fbiInit3="); log_hex_w(init3, 8);
    log_str("\r\n");
    log_str("  fbiInit4="); log_hex_w(init4, 8);
    log_str("  fbiInit5="); log_hex_w(init5, 8);
    log_str("  fbiInit6="); log_hex_w(init6, 8);
    log_str("  fbiInit7="); log_hex_w(init7, 8);
    log_str("\r\n");
    log_str("  vgaPass="); log_u32(vga_pass);
    log_str("  videoReset="); log_u32(vid_reset);
    log_str("  fbiConfig="); log_u32(fbi_cfg);
    log_str("  vgaPassPowerOn="); log_u32(vga_pwr_on);
    log_str("  hardcodeBar0="); log_u32(hardcode_bar0);
    log_str("  fbiBoardID="); log_u32(fbi_bid);
    log_str("  sliDetectPin="); log_u32(sli_pin);
    log_str("  cmdFifoEn="); log_u32(cmd_fifo_en);
    log_str("\r\n");
    log_str("  videoDimensions="); log_hex_w(vdim, 8);
    log_str("  hSync="); log_hex_w(hsync, 8);
    log_str("  vSync="); log_hex_w(vsync, 8);
    log_str("  backPorch="); log_hex_w(bporch, 8);
    log_str("\r\n");
    log_str("  fbiSwapHistory="); log_hex_w(swaphist, 8);
    log_str("  fbiTrianglesOut="); log_u32(tris_out);
    log_str("  fbiPixelsIn="); log_u32(pix_in);
    log_str("  fbiPixelsOut="); log_u32(pix_out);
    log_str("\r\n");

    /* 4. Non-Disruptive RAMDAC Probe (Glide sst1InitDacDetect sequence) */
    log_str("[VOODOO2_DAC #"); log_u32(idx); log_str("]\r\n");
    if (vga_pass != vga_pwr_on || (st & SST_FBI_BUSY) != 0u) {
        log_str("  SKIPPED (safety gate: vgaPass="); log_u32(vga_pass);
        log_str(" vgaPassPowerOn="); log_u32(vga_pwr_on);
        log_str(" fbiBusy="); log_u32((st & SST_FBI_BUSY) ? 1u : 0u);
        log_str(")\r\n");
        dpmi_unmap_phys(lin);
        return;
    }

    uint32_t orig_init_en = init_en;
    uint32_t orig_init1   = init1;
    uint32_t orig_init2   = init2;

    /* Put video unit in reset and stop DRAM refresh while remapping DAC readback.
     * NEVER touch fbiInit0 so VGA pass-through remains locked to GeForce2 MX. */
    pci_cfg_write32(bus, dev, fn, V2_PCI_INIT_ENABLE, SST_INITWR_EN);
    p6_fence();
    mmio[V2_REG_FBIINIT1] = orig_init1 | SST_VIDEO_RESET;
    mmio[V2_REG_FBIINIT2] = orig_init2 & ~SST_EN_DRAM_REFRESH;
    p6_fence();
    uint32_t idle_enter = v2_idle_fbi_nonop(mmio);

    pci_cfg_write32(bus, dev, fn, V2_PCI_INIT_ENABLE, SST_INITWR_EN | SST_FBIINIT23_REMAP);
    p6_fence();
    (void)v2_idle_fbi_nonop(mmio);

    const char *dac_name = "UNKNOWN";
    uint32_t gclk1 = 0xFFu, vclk1 = 0xFFu, vclk7 = 0xFFu;
    uint32_t mir = 0xFFu, dir = 0xFFu;
    uint32_t matched = 0u;

    /* 4a. Probe ICS5342 (up to 16 retries) */
    for (uint32_t n = 0u; n < 16u; n++) {
        (void)v2_idle_fbi_nonop(mmio);
        v2_dac_wr(mmio, SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_PLLADDR_GCLK1);
        gclk1 = v2_dac_rd(mmio, SST_DACREG_ICS_PLLADDR_DATA);
        (void)v2_dac_rd(mmio, SST_DACREG_ICS_PLLADDR_DATA);
        v2_dac_wr(mmio, SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_PLLADDR_VCLK1);
        vclk1 = v2_dac_rd(mmio, SST_DACREG_ICS_PLLADDR_DATA);
        (void)v2_dac_rd(mmio, SST_DACREG_ICS_PLLADDR_DATA);
        v2_dac_wr(mmio, SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_PLLADDR_VCLK7);
        vclk7 = v2_dac_rd(mmio, SST_DACREG_ICS_PLLADDR_DATA);
        (void)v2_dac_rd(mmio, SST_DACREG_ICS_PLLADDR_DATA);
        if (gclk1 == SST_DACREG_ICS_GCLK1_DEFAULT &&
            vclk1 == SST_DACREG_ICS_VCLK1_DEFAULT &&
            vclk7 == SST_DACREG_ICS_VCLK7_DEFAULT) {
            dac_name = "ICS5342";
            matched = 1u;
            break;
        }
    }

    /* 4b. Probe ATT20C409 / TI TVP3409 indexed DAC ID (up to 16 retries) */
    if (!matched) {
        for (uint32_t n = 0u; n < 16u; n++) {
            (void)v2_idle_fbi_nonop(mmio);
            v2_dac_wr(mmio, SST_DACREG_WMA, 0x0u);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);

            v2_dac_wr(mmio, SST_DACREG_WMA, 0x0u);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            (void)v2_dac_rd(mmio, SST_DACREG_RMR);
            v2_dac_wr(mmio, SST_DACREG_RMR, SST_DACREG_CR0_INDEXED | SST_DACREG_CR0_8BIT);

            v2_dac_wr(mmio, SST_DACREG_WMA, SST_DACREG_INDEX_MIR);
            mir = v2_dac_rd(mmio, SST_DACREG_RMR);
            v2_dac_wr(mmio, SST_DACREG_WMA, SST_DACREG_INDEX_DIR);
            dir = v2_dac_rd(mmio, SST_DACREG_RMR);

            /* Always leave DAC out of indexed addressing mode */
            v2_dac_wr(mmio, SST_DACREG_WMA, SST_DACREG_INDEX_CR0);
            uint32_t cr0 = v2_dac_rd(mmio, SST_DACREG_RMR);
            v2_dac_wr(mmio, SST_DACREG_RMR, cr0 & ~SST_DACREG_CR0_INDEXED);

            if (mir == SST_DACREG_MIR_ATT && dir == SST_DACREG_DIR_ATT) {
                dac_name = "ATT20C409";
                matched = 1u;
                break;
            }
            if (mir == SST_DACREG_MIR_TI && dir == SST_DACREG_DIR_TI) {
                dac_name = "TI_TVP3409";
                matched = 1u;
                break;
            }
        }
    }

    /* Restore fbiInit1, fbiInit2, and PCI initEnable verbatim */
    pci_cfg_write32(bus, dev, fn, V2_PCI_INIT_ENABLE, SST_INITWR_EN);
    p6_fence();
    (void)v2_idle_fbi_nonop(mmio);
    mmio[V2_REG_FBIINIT1] = orig_init1;
    mmio[V2_REG_FBIINIT2] = orig_init2;
    p6_fence();
    (void)v2_idle_fbi_nonop(mmio);
    pci_cfg_write32(bus, dev, fn, V2_PCI_INIT_ENABLE, orig_init_en);
    p6_fence();
    uint32_t idle_after = v2_idle_fbi_nonop(mmio);

    uint32_t vga_pass_after = mmio[V2_REG_FBIINIT0] & SST_EN_VGA_PASSTHRU;

    log_str("  IDLE_ENTER="); log_u32(idle_enter);
    log_str("  ICS(gclk1,vclk1,vclk7)=");
    log_hex_w(gclk1, 2); log_str(","); log_hex_w(vclk1, 2); log_str(","); log_hex_w(vclk7, 2);
    log_str("  IDX(mir,dir)=");
    log_hex_w(mir, 2); log_str(","); log_hex_w(dir, 2);
    log_str("\r\n");
    log_str("  DAC_TYPE="); log_str(dac_name);
    log_str("  VGA_PASS_BIT_AFTER="); log_u32(vga_pass_after);
    log_str("  VGA_PASS_MATCH="); log_u32((vga_pass_after == vga_pwr_on) ? 1u : 0u);
    log_str("  IDLE_AFTER="); log_u32(idle_after);
    log_str("\r\n");

    dpmi_unmap_phys(lin);
}

HX_NO_SSE void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hLog = CreateFileA("V2PROBE.TXT", HX_GENERIC_WRITE, 0u, HX_NULL,
                         HX_CREATE_ALWAYS, HX_FILE_ATTR_NORM, HX_NULL);

    log_str("=== HX-DOS-X V2PROBE (Milestone 4 Phase 4-0 Voodoo2 Probe) ===\r\n");

    /* 1. CPUID & Timing */
    uint32_t max_leaf = 0u, vb = 0u, vc = 0u, vd = 0u;
    do_cpuid(0u, &max_leaf, &vb, &vc, &vd);
    char vendor[13];
    ((uint32_t *)vendor)[0] = vb;
    ((uint32_t *)vendor)[1] = vd;
    ((uint32_t *)vendor)[2] = vc;
    vendor[12] = '\0';

    uint32_t fms = 0u, f_ebx = 0u, f_ecx = 0u, f_edx = 0u;
    do_cpuid(1u, &fms, &f_ebx, &f_ecx, &f_edx);
    uint32_t has_mmx  = (f_edx >> 23) & 1u;
    uint32_t has_fxsr = (f_edx >> 24) & 1u;
    uint32_t has_sse1 = (f_edx >> 25) & 1u;
    uint32_t has_sse2 = (f_edx >> 26) & 1u;
    uint32_t has_mtrr = (f_edx >> 12) & 1u;

    HX_LARGE_INTEGER qpf_li;
    qpf_li.QuadPart = 0;
    (void)QueryPerformanceFrequency(&qpf_li);

    log_str("[CPU]\r\n");
    log_str("  Vendor="); log_str(vendor);
    log_str("  Sig="); log_hex_w(fms, 8);
    log_str("  Family="); log_u32((fms >> 8) & 0xFu);
    log_str("  Model="); log_u32((fms >> 4) & 0xFu);
    log_str("  Step="); log_u32(fms & 0xFu);
    log_str("\r\n");
    log_str("  MMX="); log_u32(has_mmx);
    log_str("  FXSR="); log_u32(has_fxsr);
    log_str("  SSE1="); log_u32(has_sse1);
    log_str("  SSE2="); log_u32(has_sse2);
    log_str("  MTRR="); log_u32(has_mtrr);
    log_str("  QPF="); log_u64((uint64_t)qpf_li.QuadPart);
    log_str(" Hz\r\n");

    /* 2. PCI Bus Scan (bus 0..7) for 3dfx (121A) and NVIDIA (10DE) */
    log_str("[PCI]\r\n");
    uint32_t v2_count = 0u;
    uint32_t v2_bus[4], v2_dev[4], v2_fn[4], v2_viddid[4], v2_revcls[4], v2_cmdsts[4], v2_bar0[4];

    for (uint32_t bus = 0u; bus < 8u; bus++) {
        for (uint32_t dev = 0u; dev < 32u; dev++) {
            uint32_t id0 = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, 0u, 0x00u);
            if ((id0 & 0xFFFFu) == 0xFFFFu) continue;
            uint32_t hdr = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, 0u, 0x0Cu);
            uint32_t max_fn = ((hdr >> 16) & 0x80u) ? 8u : 1u;
            for (uint32_t fn = 0u; fn < max_fn; fn++) {
                uint32_t viddid = (fn == 0u) ? id0 : pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x00u);
                uint32_t vid = viddid & 0xFFFFu;
                if (vid == 0xFFFFu) continue;
                uint32_t did = viddid >> 16;
                if (vid != V2_VENDOR_ID && vid != NV_VENDOR_ID) continue;

                uint32_t revcls = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x08u);
                uint32_t cmdsts = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x04u);
                uint32_t bar0   = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x10u);
                uint32_t bar1   = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x14u);

                log_str("  "); log_u32(bus); log_str(":"); log_u32(dev); log_str("."); log_u32(fn);
                log_str("  VID:DID="); log_hex_w(vid, 4); log_str(":"); log_hex_w(did, 4);
                log_str("  Rev="); log_hex_w(revcls & 0xFFu, 2);
                log_str("  Cls="); log_hex_w((revcls >> 24) & 0xFFu, 2); log_str(":");
                log_hex_w((revcls >> 16) & 0xFFu, 2);
                log_str("  Cmd="); log_hex_w(cmdsts & 0xFFFFu, 4);
                log_str("  BAR0="); log_hex_w(bar0, 8);
                log_str("  BAR1="); log_hex_w(bar1, 8);
                log_str("\r\n");

                if (vid == V2_VENDOR_ID && did == V2_DEVICE_ID && v2_count < 4u) {
                    v2_bus[v2_count]    = bus;
                    v2_dev[v2_count]    = dev;
                    v2_fn[v2_count]     = fn;
                    v2_viddid[v2_count] = viddid;
                    v2_revcls[v2_count] = revcls;
                    v2_cmdsts[v2_count] = cmdsts;
                    v2_bar0[v2_count]   = bar0;
                    v2_count++;
                }
            }
        }
    }

    log_str("VOODOO2_COUNT="); log_u32(v2_count); log_str("\r\n");

    /* 3 & 4. Inspect each detected Voodoo2 board */
    for (uint32_t i = 0u; i < v2_count; i++) {
        probe_voodoo2_board(i, (uint8_t)v2_bus[i], (uint8_t)v2_dev[i], (uint8_t)v2_fn[i],
                            v2_viddid[i], v2_revcls[i], v2_cmdsts[i], v2_bar0[i]);
    }

    log_str("=== V2PROBE DONE ===\r\n");
    if (g_hLog != HX_INVALID_HANDLE) {
        CloseHandle(g_hLog);
        uint32_t w = 0u;
        if (g_hOut) WriteFile(g_hOut, "LOG_SAVED=V2PROBE.TXT\r\n", 23u, &w, HX_NULL);
    } else {
        uint32_t w = 0u;
        if (g_hOut) WriteFile(g_hOut, "LOG_SAVED=FAIL\r\n", 16u, &w, HX_NULL);
    }
    ExitProcess(0u);
}
