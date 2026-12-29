/*
 * NVPROBE.EXE - Read-Only Hardware & VBE/LFB Bandwidth Probe for HX-DOS-X
 *
 * Collects real-hardware ground truth before Milestone 3 driver implementation:
 *   1. CPUID vendor, family/model/stepping, MMX/FXSR/SSE1/SSE2/MTRR, RDTSC Hz
 *   2. PCI bus scan (0xCF8/0xCFC) for Display (0x03), NVIDIA (10DE), 3dfx (121A)
 *   3. Read-only NVIDIA BAR0 MMIO snapshot (ZERO GPU writes!)
 *   4. VBE 2.0/3.0 info, full target mode matrix, and OEM string via VESA32.DLL
 *   5. Non-destructive offscreen (+4MB) LFB bandwidth & MTRR WC estimate
 *
 * Logs simultaneously to stdout and NVPROBE.TXT in the current directory.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"

#define STD_OUTPUT_HANDLE    ((uint32_t)-11)
#define HX_GENERIC_WRITE     0x40000000u
#define HX_CREATE_ALWAYS     2u
#define HX_FILE_ATTR_NORM    0x00000080u
#define HX_INVALID_HANDLE    ((void *)(intptr_t)-1)
#define HX_MEM_COMMIT        0x00001000u
#define HX_MEM_RELEASE       0x00008000u
#define HX_PAGE_RW           0x00000004u

#define VESAATTR_SUPPORTED   0x0001u
#define VESAATTR_IS_GFX_MODE 0x0010u
#define VESAATTR_LFB_SUPP    0x0080u

/* Exact packed layout match with Include/VESA32.INC */
typedef struct __attribute__((packed)) hx_vesainfo {
    char     VESASignature[4];  /* 0 */
    uint16_t VESAVersion;       /* 4 */
    uint32_t OEMStringPtr;      /* 6 */
    uint32_t Capabilities;      /* 10 */
    uint32_t VideoModePtr;      /* 14 */
    uint16_t TotalMemory;       /* 18 (in 64KB blocks) */
    uint16_t OemSoftwareRevLo;  /* 20 */
    uint32_t OEMSoftwareRev;    /* 22 */
    uint32_t OEMVendorNamePtr;  /* 26 */
    uint32_t OEMProductRevPtr;  /* 30 */
    uint8_t  VIReserved[222];   /* 34 */
    uint8_t  VIReserved2[256];  /* 256 */
} HX_VESAINFO;

_Static_assert(sizeof(HX_VESAINFO) == 512, "HX_VESAINFO must be 512 bytes");

typedef struct __attribute__((packed)) hx_svgainfo {
    uint16_t ModeAttributes;      /* +00 */
    uint8_t  WinAAttributes;      /* +02 */
    uint8_t  WinBAttributes;      /* +03 */
    uint16_t WinGranularity;      /* +04 */
    uint16_t WinSize;             /* +06 */
    uint16_t WinASegment;         /* +08 */
    uint16_t WinBSegment;         /* +0A */
    uint32_t WinFuncPtr;          /* +0C */
    uint16_t BytesPerScanLine;    /* +10 */
    uint16_t XResolution;         /* +12 */
    uint16_t YResolution;         /* +14 */
    uint8_t  XCharSize;           /* +16 */
    uint8_t  YCharSize;           /* +17 */
    uint8_t  NumberOfPlanes;      /* +18 */
    uint8_t  BitsPerPixel;        /* +19 */
    uint8_t  NumberOfBanks;       /* +1A */
    uint8_t  MemoryModel;         /* +1B */
    uint8_t  BankSize;            /* +1C */
    uint8_t  NumberOfImagePages;  /* +1D */
    uint8_t  Reserved;            /* +1E */
    uint8_t  RedMaskSize;         /* +1F */
    uint8_t  RedFieldPosition;    /* +20 */
    uint8_t  GreenMaskSize;       /* +21 */
    uint8_t  GreenFieldPosition;  /* +22 */
    uint8_t  BlueMaskSize;        /* +23 */
    uint8_t  BlueFieldPosition;   /* +24 */
    uint8_t  RsvdMaskSize;        /* +25 */
    uint8_t  RsvdFieldPosition;   /* +26 */
    uint8_t  DirectColorModeInfo; /* +27 */
    uint32_t PhysBasePtr;         /* +28 */
    uint32_t OffScreenMemOffset;  /* +2C */
    uint16_t OffScreenMemSize;    /* +30 */
    uint8_t  Reserved2[206];      /* +32 */
} HX_SVGAINFO;

_Static_assert(sizeof(HX_SVGAINFO) == 256, "HX_SVGAINFO must be 256 bytes");

typedef uint32_t (HX_STDCALL *HX_VESA_ENUM_CB)(uint32_t dwVesaMode, HX_SVGAINFO *pInfo, uint32_t dwParm);

/* DKRNL32 imports */
extern void *   HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern HX_BOOL  HX_STDCALL WriteFile(void *hFile, const void *lpBuffer, uint32_t nBytes, uint32_t *lpWritten, void *lpOv);
extern void *   HX_STDCALL CreateFileA(const char *path, uint32_t acc, uint32_t sh, void *sec, uint32_t disp, uint32_t attr, void *tpl);
extern HX_BOOL  HX_STDCALL CloseHandle(void *h);
extern void *   HX_STDCALL VirtualAlloc(void *addr, uint32_t size, uint32_t type, uint32_t prot);
extern HX_BOOL  HX_STDCALL VirtualFree(void *addr, uint32_t size, uint32_t type);
extern void     HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));

/* VESA32 imports */
extern uint32_t HX_STDCALL GetVesaInfo(HX_VESAINFO *pInfo);
extern uint32_t HX_STDCALL GetVesaVideoMemorySize(void);
extern uint32_t HX_STDCALL EnumVesaModes(HX_VESA_ENUM_CB cb, uint32_t dwParm);
extern uint32_t HX_STDCALL GetVesaModeInfo(uint32_t dwMode, HX_SVGAINFO *pInfo);
extern uint32_t HX_STDCALL SearchVesaMode(uint32_t xres, uint32_t yres, uint32_t bpp);

static void *g_hOut  = HX_NULL;
static void *g_hLog  = HX_INVALID_HANDLE;

static uint32_t c_len(const char *s) {
    uint32_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

static void log_str(const char *s) {
    uint32_t len = c_len(s);
    uint32_t w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, len, &w, HX_NULL);
    if (g_hLog != HX_INVALID_HANDLE) WriteFile(g_hLog, s, len, &w, HX_NULL);
}

static void log_u32(uint32_t v) {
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

static void log_hex_w(uint32_t v, int width) {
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

static void log_u64(uint64_t v) {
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

/* ============================================================================
 * CPUID, PCI Config Access & DPMI Physical Memory Mapping
 * ============================================================================ */

HX_NO_SSE static void do_cpuid(uint32_t leaf, uint32_t *ea, uint32_t *eb, uint32_t *ec, uint32_t *ed) {
    __asm__ volatile("cpuid"
                     : "=a"(*ea), "=b"(*eb), "=c"(*ec), "=d"(*ed)
                     : "a"(leaf), "c"(0u));
}

HX_NO_SSE static uint32_t pci_cfg_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    uint32_t addr = 0x80000000u
                  | ((uint32_t)bus << 16)
                  | ((uint32_t)(dev & 0x1Fu) << 11)
                  | ((uint32_t)(fn & 0x07u) << 8)
                  | ((uint32_t)(off & 0xFCu));
    hx_outl(0xCF8u, addr);
    return hx_inl(0xCFCu);
}

static volatile uint32_t g_dpmi_phys __asm__("_hx_nvp_dpmi_phys") = 0u;
static volatile uint32_t g_dpmi_size __asm__("_hx_nvp_dpmi_size") = 0u;
static volatile uint32_t g_dpmi_lin  __asm__("_hx_nvp_dpmi_lin")  = 0u;
static volatile uint8_t  g_dpmi_err  __asm__("_hx_nvp_dpmi_err")  = 0u;

HX_NO_SSE static uint32_t dpmi_map_phys(uint32_t phys, uint32_t size) {
    g_dpmi_phys = phys;
    g_dpmi_size = size;
    g_dpmi_lin  = 0u;
    g_dpmi_err  = 0u;

    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "movl _hx_nvp_dpmi_phys, %%eax\n\t"
        "movw %%ax, %%cx\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%bx\n\t"
        "movl _hx_nvp_dpmi_size, %%eax\n\t"
        "movw %%ax, %%di\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%si\n\t"
        "movw $0x0800, %%ax\n\t"
        "int $0x31\n\t"
        "jc 1f\n\t"
        "shll $16, %%ebx\n\t"
        "movzwl %%cx, %%ecx\n\t"
        "orl %%ecx, %%ebx\n\t"
        "movl %%ebx, _hx_nvp_dpmi_lin\n\t"
        "jmp 2f\n\t"
        "1:\n\t"
        "movb $1, _hx_nvp_dpmi_err\n\t"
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
        "movl _hx_nvp_dpmi_lin, %%eax\n\t"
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
 * LFB Bandwidth Micro-Benchmarks (Scalar vs Katmai SSE1 movntps)
 * ============================================================================ */

HX_NO_SSE static void copy_scalar(void *dst, const void *src, uint32_t bytes) {
    uint32_t dwords = bytes >> 2;
    void *d = dst;
    const void *s = src;
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(dwords) :: "memory");
}

HX_NO_SSE static void fill_scalar(void *dst, uint32_t val, uint32_t bytes) {
    uint32_t dwords = bytes >> 2;
    void *d = dst;
    __asm__ volatile("rep stosl" : "+D"(d), "+c"(dwords) : "a"(val) : "memory");
}

static void copy_sse1_nt(void *dst, const void *src, uint32_t bytes) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t blocks = bytes >> 6; /* 64 bytes per iteration */
    for (uint32_t i = 0u; i < blocks; i++) {
        __asm__ volatile(
            "prefetchnta 256(%1)\n\t"
            "movaps   (%1), %%xmm0\n\t"
            "movaps 16(%1), %%xmm1\n\t"
            "movaps 32(%1), %%xmm2\n\t"
            "movaps 48(%1), %%xmm3\n\t"
            "movntps %%xmm0,   (%0)\n\t"
            "movntps %%xmm1, 16(%0)\n\t"
            "movntps %%xmm2, 32(%0)\n\t"
            "movntps %%xmm3, 48(%0)\n\t"
            :: "r"(d), "r"(s)
            : "xmm0", "xmm1", "xmm2", "xmm3", "memory"
        );
        s += 64;
        d += 64;
    }
    __asm__ volatile("sfence" ::: "memory");
}

static uint32_t calc_mb_per_s(uint32_t total_bytes, uint64_t ticks, uint64_t qpf) {
    if (ticks == 0u || qpf == 0u) return 0u;
    /* MB/s = (total_bytes / 1048576) * qpf / ticks; avoid uint64 overflow */
    uint32_t mb = total_bytes >> 20;
    uint64_t numer = (uint64_t)mb * qpf;
    uint32_t div = (ticks > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t)ticks;
    return (uint32_t)hx_udiv64_32(numer, div);
}

/* ============================================================================
 * VESA Mode Enumeration Callback
 * ============================================================================ */

static uint32_t g_vbe_total_gfx = 0u;
static uint32_t g_vbe_total_lfb = 0u;
static uint32_t g_vbe_lfb_phys  = 0u;

static uint32_t HX_STDCALL vbe_enum_cb(uint32_t mode, HX_SVGAINFO *info, uint32_t parm) {
    (void)parm;
    if (!info) return 0u;
    uint16_t attr = info->ModeAttributes;
    if ((attr & (VESAATTR_SUPPORTED | VESAATTR_IS_GFX_MODE)) !=
        (VESAATTR_SUPPORTED | VESAATTR_IS_GFX_MODE)) {
        return 0u;
    }
    g_vbe_total_gfx++;
    if ((attr & VESAATTR_LFB_SUPP) == 0u) {
        return 0u;
    }
    g_vbe_total_lfb++;
    if (g_vbe_lfb_phys == 0u && info->PhysBasePtr != 0u) {
        g_vbe_lfb_phys = info->PhysBasePtr;
    }

    uint16_t w = info->XResolution;
    uint16_t h = info->YResolution;
    uint8_t  bpp = info->BitsPerPixel;
    if ((w == 320u && (h == 200u || h == 240u)) ||
        (w == 640u && h == 480u) ||
        (w == 800u && h == 600u) ||
        (w == 1024u && h == 768u)) {
        log_str("  MODE ");
        log_hex_w(mode, 4);
        log_str("  ");
        log_u32(w); log_str("x"); log_u32(h); log_str("x"); log_u32(bpp);
        log_str("  pitch="); log_u32(info->BytesPerScanLine);
        log_str("  RGB="); log_u32(info->RedMaskSize); log_str("/");
        log_u32(info->GreenMaskSize); log_str("/"); log_u32(info->BlueMaskSize);
        log_str(" pos="); log_u32(info->RedFieldPosition); log_str("/");
        log_u32(info->GreenFieldPosition); log_str("/"); log_u32(info->BlueFieldPosition);
        log_str("  pages="); log_u32((uint32_t)info->NumberOfImagePages + 1u);
        log_str("  LFB="); log_hex_w(info->PhysBasePtr, 8);
        log_str("\r\n");
    }
    return 0u; /* continue */
}

static void log_rm_str(uint32_t rm_ptr) {
    if (rm_ptr == 0u) {
        log_str("(null)");
        return;
    }
    uint32_t lin = ((rm_ptr >> 16) << 4) + (rm_ptr & 0xFFFFu);
    if (lin == 0u || lin >= 0x100000u) {
        log_str("(unmapped)");
        return;
    }
    const char *s = (const char *)lin;
    char tmp[80];
    uint32_t i = 0u;
    while (i < sizeof(tmp) - 1u && s[i] >= 0x20 && s[i] <= 0x7E) {
        tmp[i] = s[i];
        i++;
    }
    tmp[i] = '\0';
    log_str(tmp);
}

void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hLog = CreateFileA("NVPROBE.TXT", HX_GENERIC_WRITE, 0u, HX_NULL,
                         HX_CREATE_ALWAYS, HX_FILE_ATTR_NORM, HX_NULL);

    log_str("=== HX-DOS-X NVPROBE (Read-Only Hardware & VBE Audit) ===\r\n");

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
    uint64_t qpf = (uint64_t)qpf_li.QuadPart;

    log_str("[CPU]\r\n");
    log_str("  Vendor="); log_str(vendor);
    log_str("  Sig="); log_hex_w(fms, 8);
    log_str("  Family="); log_u32((fms >> 8) & 0xFu);
    log_str("  Model="); log_u32((fms >> 4) & 0xFu);
    log_str("  Step="); log_u32(fms & 0xFu);
    log_str("\r\n");
    log_str("  MMX="); log_u32(has_mmx);
    log_str(" FXSR="); log_u32(has_fxsr);
    log_str(" SSE1="); log_u32(has_sse1);
    log_str(" SSE2="); log_u32(has_sse2);
    log_str(" MTRR="); log_u32(has_mtrr);
    log_str(" QPF="); log_u64(qpf); log_str(" Hz\r\n");

    /* 2. PCI Bus Scan */
    log_str("[PCI]\r\n");
    uint32_t nv_bar0 = 0u, nv_bar1 = 0u, nv_did = 0u;
    uint32_t pfb_vram_bytes = 0u;
    uint32_t pci_hits = 0u;

    for (uint32_t bus = 0u; bus < 8u; bus++) {
        for (uint32_t dev = 0u; dev < 32u; dev++) {
            uint32_t id0 = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, 0u, 0x00u);
            if (id0 == 0xFFFFFFFFu || (id0 & 0xFFFFu) == 0xFFFFu) continue;
            uint32_t hdr = (pci_cfg_read32((uint8_t)bus, (uint8_t)dev, 0u, 0x0Cu) >> 16) & 0xFFu;
            uint32_t max_fn = (hdr & 0x80u) ? 8u : 1u;

            for (uint32_t fn = 0u; fn < max_fn; fn++) {
                uint32_t id = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x00u);
                uint16_t vid = (uint16_t)(id & 0xFFFFu);
                uint16_t did = (uint16_t)(id >> 16);
                if (vid == 0xFFFFu || vid == 0x0000u) continue;

                uint32_t cls_reg = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x08u);
                uint8_t  rev     = (uint8_t)(cls_reg & 0xFFu);
                uint8_t  subcls  = (uint8_t)((cls_reg >> 16) & 0xFFu);
                uint8_t  cls     = (uint8_t)((cls_reg >> 24) & 0xFFu);

                if (cls == 0x03u || vid == 0x10DEu || vid == 0x121Au) {
                    uint32_t cmd  = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x04u) & 0xFFFFu;
                    uint32_t bar0 = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x10u);
                    uint32_t bar1 = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x14u);
                    uint32_t bar2 = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x18u);
                    uint32_t irq  = pci_cfg_read32((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x3Cu) & 0xFFu;
                    pci_hits++;

                    log_str("  "); log_u32(bus); log_str(":"); log_u32(dev); log_str("."); log_u32(fn);
                    log_str("  VID:DID="); log_hex_w(vid, 4); log_str(":"); log_hex_w(did, 4);
                    log_str(" Rev="); log_hex_w(rev, 2);
                    log_str(" Cls="); log_hex_w(cls, 2); log_str(":"); log_hex_w(subcls, 2);
                    log_str(" Cmd="); log_hex_w(cmd, 4);
                    log_str(" IRQ="); log_u32(irq);
                    log_str("\r\n");
                    log_str("    BAR0="); log_hex_w(bar0, 8);
                    log_str(" BAR1="); log_hex_w(bar1, 8);
                    log_str(" BAR2="); log_hex_w(bar2, 8);
                    log_str("\r\n");

                    if (vid == 0x10DEu && cls == 0x03u && nv_bar0 == 0u) {
                        nv_bar0 = bar0 & ~0xFu;
                        nv_bar1 = bar1 & ~0xFu;
                        nv_did  = did;
                    }
                }
            }
        }
    }
    if (pci_hits == 0u) {
        log_str("  (no display/NVIDIA/3dfx devices found)\r\n");
    }

    /* 3. Read-Only NVIDIA BAR0 MMIO Snapshot */
    if (nv_bar0 != 0u) {
        log_str("[NVIDIA_MMIO_RO] DID="); log_hex_w(nv_did, 4);
        log_str(" BAR0="); log_hex_w(nv_bar0, 8);
        log_str(" BAR1="); log_hex_w(nv_bar1, 8);
        log_str("\r\n");

        uint32_t mmio_lin = dpmi_map_phys(nv_bar0, 0x01000000u);
        if (mmio_lin != 0u) {
            volatile uint32_t *regs = (volatile uint32_t *)mmio_lin;
            uint32_t pmc_boot0    = regs[0x000000u / 4u];
            uint32_t pvideo_buf   = regs[0x008700u / 4u];
            uint32_t pfb_cstatus  = regs[0x10020Cu / 4u];
            uint32_t pextdev_boot = regs[0x101000u / 4u];
            uint32_t pgraph_stat  = regs[0x400700u / 4u];
            uint32_t pcrtc0_start = regs[0x600800u / 4u];
            uint32_t ram_kb       = (pfb_cstatus & 0xFFF00000u) >> 10;
            if (ram_kb > 256u * 1024u) ram_kb = 256u * 1024u;
            pfb_vram_bytes = ram_kb * 1024u;

            log_str("  PMC_BOOT_0    = "); log_hex_w(pmc_boot0, 8); log_str("\r\n");
            log_str("  PFB_CSTATUS   = "); log_hex_w(pfb_cstatus, 8);
            log_str("  (VRAM="); log_u32(ram_kb >> 10); log_str(" MB)\r\n");
            log_str("  PEXTDEV_BOOT0 = "); log_hex_w(pextdev_boot, 8);
            log_str("  (crystal="); log_str((pextdev_boot & (1u << 6)) ? "14318" : "13500"); log_str(" kHz)\r\n");
            log_str("  PGRAPH_STATUS = "); log_hex_w(pgraph_stat, 8); log_str("\r\n");
            log_str("  PCRTC0_START  = "); log_hex_w(pcrtc0_start, 8); log_str("\r\n");
            log_str("  PVIDEO_BUFFER = "); log_hex_w(pvideo_buf, 8); log_str("\r\n");

            dpmi_unmap_phys(mmio_lin);
        } else {
            log_str("  ERROR: DPMI 0x0800 failed mapping BAR0 (16MB)\r\n");
        }
    }

    /* 4. VBE 2.0/3.0 Inspection via VESA32.DLL */
    log_str("[VBE]\r\n");
    HX_VESAINFO vi;
    for (uint32_t i = 0u; i < sizeof(vi); i++) ((uint8_t *)&vi)[i] = 0u;
    uint32_t vbe_ok = GetVesaInfo(&vi);
    uint32_t vbe_mem_bytes = GetVesaVideoMemorySize();
    if (vbe_ok) {
        log_str("  VBE_VER="); log_u32((vi.VESAVersion >> 8) & 0xFFu);
        log_str("."); log_u32(vi.VESAVersion & 0xFFu);
        log_str("  VRAM="); log_u32(vbe_mem_bytes >> 20); log_str(" MB (");
        log_u32(vbe_mem_bytes >> 10); log_str(" KB)");
        log_str("  Caps="); log_hex_w(vi.Capabilities, 8);
        log_str("\r\n");
        log_str("  OEM='"); log_rm_str(vi.OEMStringPtr); log_str("'\r\n");
    } else {
        log_str("  ERROR: GetVesaInfo failed\r\n");
    }

    (void)EnumVesaModes(vbe_enum_cb, 0u);
    log_str("  TOTAL_GFX_MODES="); log_u32(g_vbe_total_gfx);
    log_str("  TOTAL_LFB_MODES="); log_u32(g_vbe_total_lfb);
    log_str("\r\n");

    log_str("[TARGET_MATRIX]\r\n");
    static const struct { uint16_t w, h; uint8_t bpp; } targets[] = {
        {  320, 200,  8 }, {  320, 200, 16 },
        {  320, 240,  8 }, {  320, 240, 16 },
        {  640, 480,  8 }, {  640, 480, 16 }, {  640, 480, 32 },
        {  800, 600,  8 }, {  800, 600, 16 }, {  800, 600, 32 },
        { 1024, 768, 16 }, { 1024, 768, 32 }
    };
    for (uint32_t i = 0u; i < sizeof(targets) / sizeof(targets[0]); i++) {
        uint32_t m = SearchVesaMode(targets[i].w, targets[i].h, targets[i].bpp);
        log_str("  "); log_u32(targets[i].w); log_str("x");
        log_u32(targets[i].h); log_str("x"); log_u32(targets[i].bpp);
        log_str(" -> ");
        if (m != 0u) {
            HX_SVGAINFO si;
            for (uint32_t j = 0u; j < sizeof(si); j++) ((uint8_t *)&si)[j] = 0u;
            (void)GetVesaModeInfo(m, &si);
            log_str("OK "); log_hex_w(m, 4);
            log_str(" pitch="); log_u32(si.BytesPerScanLine);
            log_str(" LFB="); log_str((si.ModeAttributes & VESAATTR_LFB_SUPP) ? "YES" : "NO");
        } else {
            log_str("MISSING");
        }
        log_str("\r\n");
    }

    /* 5. Non-Destructive Offscreen LFB Bandwidth & MTRR WC Probe */
    uint32_t lfb_phys   = (g_vbe_lfb_phys != 0u) ? g_vbe_lfb_phys : nv_bar1;
    uint32_t vram_bytes = (pfb_vram_bytes != 0u) ? pfb_vram_bytes : vbe_mem_bytes;
    log_str("[LFB_BENCH] base="); log_hex_w(lfb_phys, 8);
    log_str(" vram="); log_u32(vram_bytes >> 20); log_str(" MB\r\n");

    const uint32_t win_bytes = 0x00100000u; /* 1 MB test window */
    const uint32_t test_off  = 0x00400000u; /* +4 MB offscreen (safe in text mode) */
    if (lfb_phys != 0u && vram_bytes >= (test_off + win_bytes) && qpf != 0u) {
        uint8_t *sys_src = (uint8_t *)VirtualAlloc(HX_NULL, win_bytes, HX_MEM_COMMIT, HX_PAGE_RW);
        uint8_t *sys_dst = (uint8_t *)VirtualAlloc(HX_NULL, win_bytes, HX_MEM_COMMIT, HX_PAGE_RW);
        uint32_t vram_lin = dpmi_map_phys(lfb_phys + test_off, win_bytes);

        if (sys_src && sys_dst && vram_lin != 0u) {
            uint8_t *vram = (uint8_t *)vram_lin;
            uint32_t *src32 = (uint32_t *)sys_src;
            for (uint32_t i = 0u; i < (win_bytes >> 2); i++) {
                src32[i] = 0xA5000000u ^ (i * 2654435761u);
            }

            HX_LARGE_INTEGER t0, t1;
            t0.QuadPart = 0; t1.QuadPart = 0;

            /* SYS -> SYS (32 MB) */
            QueryPerformanceCounter(&t0);
            for (uint32_t p = 0u; p < 32u; p++) copy_scalar(sys_dst, sys_src, win_bytes);
            QueryPerformanceCounter(&t1);
            uint32_t sys_scalar_mbs = calc_mb_per_s(32u * win_bytes, (uint64_t)(t1.QuadPart - t0.QuadPart), qpf);

            uint32_t sys_sse_mbs = 0u;
            if (has_sse1) {
                QueryPerformanceCounter(&t0);
                for (uint32_t p = 0u; p < 32u; p++) copy_sse1_nt(sys_dst, sys_src, win_bytes);
                QueryPerformanceCounter(&t1);
                sys_sse_mbs = calc_mb_per_s(32u * win_bytes, (uint64_t)(t1.QuadPart - t0.QuadPart), qpf);
            }

            /* CPU -> VRAM scalar fill (32 MB) */
            QueryPerformanceCounter(&t0);
            for (uint32_t p = 0u; p < 32u; p++) fill_scalar(vram, 0x12345678u + p, win_bytes);
            QueryPerformanceCounter(&t1);
            uint32_t vram_fill_mbs = calc_mb_per_s(32u * win_bytes, (uint64_t)(t1.QuadPart - t0.QuadPart), qpf);

            /* CPU -> VRAM SSE1 movntps write (32 MB) */
            uint32_t vram_sse_mbs = 0u;
            uint32_t mismatch = 0u;
            if (has_sse1) {
                QueryPerformanceCounter(&t0);
                for (uint32_t p = 0u; p < 32u; p++) copy_sse1_nt(vram, sys_src, win_bytes);
                QueryPerformanceCounter(&t1);
                vram_sse_mbs = calc_mb_per_s(32u * win_bytes, (uint64_t)(t1.QuadPart - t0.QuadPart), qpf);

                volatile uint32_t *vr32 = (volatile uint32_t *)vram;
                for (uint32_t i = 0u; i < 256u; i++) {
                    if (vr32[i] != src32[i]) mismatch++;
                }
            }

            /* VRAM -> SYS scalar read (4 MB) */
            QueryPerformanceCounter(&t0);
            for (uint32_t p = 0u; p < 4u; p++) copy_scalar(sys_dst, vram, win_bytes);
            QueryPerformanceCounter(&t1);
            uint32_t vram_rd_mbs = calc_mb_per_s(4u * win_bytes, (uint64_t)(t1.QuadPart - t0.QuadPart), qpf);

            log_str("  SYS->SYS_SCALAR = "); log_u32(sys_scalar_mbs); log_str(" MB/s\r\n");
            log_str("  SYS->SYS_SSE1   = "); log_u32(sys_sse_mbs);    log_str(" MB/s\r\n");
            log_str("  CPU->VRAM_FILL  = "); log_u32(vram_fill_mbs);  log_str(" MB/s\r\n");
            log_str("  CPU->VRAM_SSE1  = "); log_u32(vram_sse_mbs);   log_str(" MB/s  (verify_mismatch=");
            log_u32(mismatch); log_str(")\r\n");
            log_str("  VRAM->SYS_READ  = "); log_u32(vram_rd_mbs);    log_str(" MB/s\r\n");

            uint32_t best_wr = (vram_sse_mbs > vram_fill_mbs) ? vram_sse_mbs : vram_fill_mbs;
            log_str("  MTRR_WC_ESTIMATE=");
            if (best_wr >= 150u)      log_str("ON\r\n");
            else if (best_wr >= 60u)  log_str("LOW/PARTIAL\r\n");
            else                      log_str("OFF (Uncached ~UC)\r\n");
        } else {
            log_str("  ERROR: alloc/map failed (vram_lin="); log_hex_w(vram_lin, 8); log_str(")\r\n");
        }

        if (vram_lin != 0u) dpmi_unmap_phys(vram_lin);
        if (sys_src) VirtualFree(sys_src, 0u, HX_MEM_RELEASE);
        if (sys_dst) VirtualFree(sys_dst, 0u, HX_MEM_RELEASE);
    } else {
        log_str("  SKIPPED (insufficient VRAM or no LFB)\r\n");
    }

    log_str("=== NVPROBE DONE ===\r\n");
    if (g_hLog != HX_INVALID_HANDLE) {
        CloseHandle(g_hLog);
        uint32_t w = 0u;
        if (g_hOut) WriteFile(g_hOut, "LOG_SAVED=NVPROBE.TXT\r\n", 23u, &w, HX_NULL);
    } else {
        uint32_t w = 0u;
        if (g_hOut) WriteFile(g_hOut, "LOG_SAVED=FAIL\r\n", 16u, &w, HX_NULL);
    }
    ExitProcess(0u);
}
