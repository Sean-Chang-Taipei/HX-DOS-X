/*
 * HX-DOS-X Milestone 4 Phase 4B: 3dfx Voodoo2 12MB (SST-2 / CVG) HAL Backend
 *
 * Implements freestanding Direct3D 7 hardware acceleration for 3dfx Voodoo2:
 *   - PCI discovery (121A:0002), DPMI physical BAR0 mapping (16 MB)
 *   - Verified ICS5342 RAMDAC clock/mode programming (with ATT/TI probe fallback)
 *   - Full FBI + dual-TMU (4 MB + 4 MB) initialization & TMU clock-delay calibration
 *   - 640x480@60 and 800x600@60 video timings + linear gamma LUT
 *   - CMDFIFO ring buffer transport (Packets 0, 1, 3, 5)
 *   - Hardware triangle setup (Packet Type 3, packed sARGB, Z, dual-TMU ST/W)
 *   - Dual-TMU texture cache respecting the 4 MB 2-bank (2 MB) DRAM boundary
 *   - Flip hook (swapbufferCMD), LFB RGB565 readback, real HW stat counters
 *   - Safe VGA pass-through restore (fbiInit0[0] = 0 -> GeForce2 MX owns monitor)
 *
 * Verified against Voodoo2 Spec r1.16, Glide 3x cvg tree, and real-HW V2PROBE.TXT.
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2 (uses P6 xchg fence only), zero CRT / libgcc / libm, zero 8-bit BAR0 accesses.
 */

#include "hx_d3d7_internal.h"

/* DKRNL32 file I/O for flushed bring-up trace (already linked via dkrnl32.lib) */
#define V2_GENERIC_WRITE        0x40000000u
#define V2_CREATE_ALWAYS        2u
#define V2_FILE_ATTR_NORM       0x00000080u
#define V2_INVALID_HANDLE       ((void *)(intptr_t)-1)

extern void *  HX_STDCALL CreateFileA(const char *p, uint32_t a, uint32_t s, void *sec,
                                      uint32_t d, uint32_t at, void *t);
extern HX_BOOL HX_STDCALL WriteFile(void *h, const void *buf, uint32_t len, uint32_t *w, void *ov);
extern HX_BOOL HX_STDCALL FlushFileBuffers(void *h);
extern HX_BOOL HX_STDCALL CloseHandle(void *h);

/* ============================================================================
 * PCI & BAR0 Constants (verified against cvgregs.h / cvgdefs.h / sst1init.h)
 * ============================================================================ */
#define V2_VENDOR_ID                0x121Au
#define V2_DEVICE_ID                0x0002u
#define V2_MMIO_SIZE                0x01000000u /* 16 MB BAR0 */

#define V2_PCI_COMMAND              0x04u
#define V2_PCI_BAR0                 0x10u
#define V2_PCI_INIT_ENABLE          0x40u
#define V2_PCI_BUS_SNOOP0           0x44u
#define V2_PCI_BUS_SNOOP1           0x48u

#define SST_PCIMEM_ACCESS_EN        (1u << 1)
#define SST_INITWR_EN               (1u << 0)
#define SST_PCI_FIFOWR_EN           (1u << 1)
#define SST_FBIINIT23_REMAP         (1u << 2)

/* BAR0 Aperture Offsets */
#define V2_CMDFIFO_OFFSET           0x00200000u
#define V2_LFB_OFFSET               0x00400000u
#define V2_TEX_OFFSET               0x00800000u

/* Direct MMIO byte offsets */
#define V2_REG_STATUS               0x000u
#define V2_REG_INTRCTRL             0x004u
#define V2_REG_VA_X                 0x008u
#define V2_REG_VA_Y                 0x00Cu
#define V2_REG_VB_X                 0x010u
#define V2_REG_VB_Y                 0x014u
#define V2_REG_VC_X                 0x018u
#define V2_REG_VC_Y                 0x01Cu
#define V2_REG_R                    0x020u
#define V2_REG_G                    0x024u
#define V2_REG_B                    0x028u
#define V2_REG_S                    0x034u
#define V2_REG_T                    0x038u
#define V2_REG_W                    0x03Cu
#define V2_REG_DSDX                 0x054u
#define V2_REG_DTDX                 0x058u
#define V2_REG_DWDX                 0x05Cu
#define V2_REG_DSDY                 0x074u
#define V2_REG_DTDY                 0x078u
#define V2_REG_DWDY                 0x07Cu
#define V2_REG_TRICMD               0x080u

#define V2_REG_FBZCOLORPATH         0x104u
#define V2_REG_FOGMODE              0x108u
#define V2_REG_ALPHAMODE            0x10Cu
#define V2_REG_FBZMODE              0x110u
#define V2_REG_LFBMODE              0x114u
#define V2_REG_CLIP_LR              0x118u
#define V2_REG_CLIP_BT              0x11Cu
#define V2_REG_NOPCMD               0x120u
#define V2_REG_FASTFILLCMD          0x124u
#define V2_REG_SWAPBUFCMD           0x128u
#define V2_REG_FOGCOLOR             0x12Cu
#define V2_REG_ZACOLOR              0x130u
#define V2_REG_CHROMAKEY            0x134u
#define V2_REG_CHROMARANGE          0x138u
#define V2_REG_C0                   0x144u
#define V2_REG_C1                   0x148u
#define V2_REG_PIXELS_IN            0x14Cu
#define V2_REG_CHROMA_FAIL          0x150u
#define V2_REG_ZFUNC_FAIL           0x154u
#define V2_REG_AFUNC_FAIL           0x158u
#define V2_REG_PIXELS_OUT           0x15Cu

#define V2_REG_CMDFIFO_BASE         0x1E0u
#define V2_REG_CMDFIFO_BUMP         0x1E4u
#define V2_REG_CMDFIFO_READPTR      0x1E8u
#define V2_REG_CMDFIFO_AMIN         0x1ECu
#define V2_REG_CMDFIFO_AMAX         0x1F0u
#define V2_REG_CMDFIFO_DEPTH        0x1F4u
#define V2_REG_CMDFIFO_HOLES        0x1F8u

#define V2_REG_FBIINIT4             0x200u
#define V2_REG_VRETRACE             0x204u
#define V2_REG_BACKPORCH            0x208u
#define V2_REG_VIDEODIM             0x20Cu
#define V2_REG_FBIINIT0             0x210u
#define V2_REG_FBIINIT1             0x214u
#define V2_REG_FBIINIT2             0x218u /* remapped to SST_DAC_RD_DATA */
#define V2_REG_FBIINIT3             0x21Cu
#define V2_REG_HSYNC                0x220u
#define V2_REG_VSYNC                0x224u
#define V2_REG_CLUTDATA             0x228u
#define V2_REG_DACDATA              0x22Cu
#define V2_REG_VIDFILTER_THRESH     0x230u
#define V2_REG_FBIINIT5             0x244u
#define V2_REG_FBIINIT6             0x248u
#define V2_REG_FBIINIT7             0x24Cu
#define V2_REG_SWAP_HISTORY         0x258u
#define V2_REG_TRIANGLES_OUT        0x25Cu

#define V2_REG_BLTSRCBASE           0x2C0u
#define V2_REG_BLTDSTBASE           0x2C4u
#define V2_REG_BLTXYSTRIDES         0x2C8u
#define V2_REG_BLTDSTXY             0x2E4u
#define V2_REG_BLTSIZE              0x2E8u
#define V2_REG_BLTCOLOR             0x2F0u
#define V2_REG_BLTCMD               0x2F8u

#define V2_REG_TEXTUREMODE          0x300u
#define V2_REG_TLOD                 0x304u
#define V2_REG_TDETAIL              0x308u
#define V2_REG_TEXBASEADDR          0x30Cu
#define V2_REG_TREXINIT0            0x31Cu
#define V2_REG_TREXINIT1            0x320u
#define V2_REG_NCCTABLE0_4          0x334u
#define V2_REG_TCHROMAKEY           0x384u
#define V2_REG_TCHROMARANGE         0x388u

/* TMU direct addressing offsets */
#define V2_TMU_DIRECT_OFF(tmu)      (0x800u << (tmu))

/* CMDFIFO ChipField IDs (fxglide.h) */
#define V2_CHIP_FBI                 0x01u
#define V2_CHIP_TMU0                0x02u
#define V2_CHIP_TMU1                0x04u
#define V2_CHIP_BROADCAST           0x0Fu

/* CMDFIFO Packet Types (cvgdefs.h) */
#define SSTCP_PKT0                  0u
#define SSTCP_PKT1                  1u
#define SSTCP_PKT3                  3u
#define SSTCP_PKT5                  5u
#define SSTCP_PKT0_JMP_LOCAL        ((3u << 3) | SSTCP_PKT0)
#define SSTCP_PKT3_BDDBDD           (0u << 3)
#define SSTCP_PKT3_PACKEDCOLOR      (1u << 28)
#define SSTCP_PKT5_TEXPORT          (3u << 30)

/* Status bits */
#define SST_FIFOLEVEL_MASK          0x3Fu
#define SST_VRETRACE                (1u << 6)
#define SST_FBI_BUSY                (1u << 7)
#define SST_TMU_BUSY                (1u << 8)
#define SST_BUSY                    (1u << 9)
#define SST_SWAPBUFPENDING_SHIFT    28u
#define SST_SWAPBUFPENDING_MASK     (0x7u << SST_SWAPBUFPENDING_SHIFT)

/* fbiInit defaults & bits */
#define SST_EN_VGA_PASSTHRU         (1u << 0)
#define SST_GRX_RESET               (1u << 1)
#define SST_PCI_FIFO_RESET          (1u << 2)
#define SST_EN_ENDIAN_SWAPPING      (1u << 3)
#define SST_PCI_FIFO_LWM_SHIFT      6u
#define SST_PCI_FIFO_LWM_MASK       (0x1Fu << 6)
#define SST_EN_LFB_MEMFIFO          (1u << 11)
#define SST_EN_TEX_MEMFIFO          (1u << 12)
#define SST_MEM_FIFO_EN             (1u << 13)
#define SST_FBIINIT0_DEFAULT        (0x00000410u | SST_EN_TEX_MEMFIFO | SST_EN_LFB_MEMFIFO)

#define SST_PCI_WRWS_1              (1u << 1)
#define SST_LFB_READ_EN             (1u << 3)
#define SST_VIDEO_TILES_MASK        0x010000F0u
#define SST_VIDEO_TILES_X_SHIFT     4u
#define SST_VIDEO_TILES_X_MSB_SHIFT 24u
#define SST_VIDEO_RESET             (1u << 8)
#define SST_VIDEO_BLANK_EN          (1u << 12)
#define SST_VIDEO_DATA_OE_EN        (1u << 13)
#define SST_VIDEO_BLANK_OE_EN       (1u << 14)
#define SST_VIDEO_HVSYNC_OE_EN      (1u << 15)
#define SST_VIDEO_DCLK_OE_EN        (1u << 16)
#define SST_VIDEO_24BPP_EN          (1u << 22)
#define SST_VIDEO_FILTER_EN         (1u << 25)
#define SST_VIDEO_MASK              0x7E7FFE00u
#define SST_VIDEO_VCLK_DEL_SHIFT    29u
#define SST_FBIINIT1_DEFAULT        0x00201102u

#define SST_DRAM_BANKING_CONFIG     (1u << 1)
#define SST_EN_FAST_RAS_READ        (1u << 5)
#define SST_EN_FAST_RD_AHEAD_WR     (1u << 7)
#define SST_SWAP_ALGORITHM_MASK     (0x3u << 9)
#define SST_SWAP_VSYNC              (0u << 9)
#define SST_VIDEO_BUF_OFF_SHIFT     11u
#define SST_VIDEO_BUF_OFF_MASK      (0x1FFu << 11)
#define SST_EN_DRAM_BANKED          (1u << 20)
#define SST_EN_DRAM_RD_AHEAD_FIFO   (1u << 21)
#define SST_EN_DRAM_REFRESH         (1u << 22)
#define SST_DRAM_REFRESH_CNTR_MASK  (0x1FFu << 23)
#define SST_DRAM_REFRESH_16MS       (0x30u << 23)
#define SST_FBIINIT2_DEFAULT        0x80000040u

#define SST_ALT_REGMAPPING          (1u << 0)
#define SST_VIDEO_FIFO_THRESH_SHIFT 1u
#define SST_VIDEO_FIFO_THRESH_MASK  (0x1Fu << 1)
#define SST_TEXMAP_DISABLE          (1u << 6)
#define SST_FT_CLK_DEL_SHIFT        13u
#define SST_FT_CLK_DEL_MASK         (0xFu << 13)
#define SST_TF_FIFO_THRESH_SHIFT    17u
#define SST_TF_FIFO_THRESH_MASK     (0x1Fu << 17)
#define SST_YORIGIN_TOP_SHIFT       22u
#define SST_YORIGIN_TOP_MASK        (0x3FFu << 22)
#define SST_FBIINIT3_DEFAULT        (0x001E4000u | SST_TEXMAP_DISABLE)

#define SST_PCI_RDWS_2              (1u << 0)
#define SST_EN_LFB_RDAHEAD          (1u << 1)
#define SST_MEM_FIFO_LWM_SHIFT      2u
#define SST_MEM_FIFO_LWM_MASK       (0x3Fu << 2)
#define SST_MEM_FIFO_ROW_BASE_SHIFT 8u
#define SST_MEM_FIFO_ROW_BASE_MASK  (0x3FFu << 8)
#define SST_MEM_FIFO_ROW_ROLL_SHIFT 18u
#define SST_MEM_FIFO_ROW_ROLL_MASK  (0x3FFu << 18)
#define SST_FBIINIT4_DEFAULT        0x00000001u

#define SST_BUFFER_ALLOC_MASK       (0x3u << 9)
#define SST_BUFFER_ALLOC_2C1Z       (0x0u << 9)
#define SST_VIDEO_CLK_SLAVE_OE_EN   (1u << 11)
#define SST_VID_CLK_2X_OUT_OE_EN    (1u << 12)
#define SST_VID_CLK_DAC_DATA16_SEL  (1u << 13)
#define SST_HVRETRACE_SYNC_READS    (1u << 15)
#define SST_GAMMA_CORRECT_16BPP_EN  (1u << 22)
#define SST_GPIO_1_SEL              (1u << 27)
#define SST_FBIINIT5_DEFAULT        (SST_HVRETRACE_SYNC_READS | SST_GAMMA_CORRECT_16BPP_EN | SST_GPIO_1_SEL)

#define SST_VIDEO_TILES_X_LSB_SHIFT 30u
#define SST_VIDEO_TILES_X_LSB       (1u << 30)
#define SST_FBIINIT6_DEFAULT        0x0u

#define SST_EN_CMDFIFO              (1u << 8)
#define SST_EN_CMDFIFO_OFFSCREEN    (1u << 9)
#define SST_CMDFIFO_DISABLE_HOLES   (1u << 10)
#define SST_CMDFIFO_RDFETCH_SHIFT   11u
#define SST_CMDFIFO_RDFETCH_MASK    (0x1Fu << 11)
#define SST_CMDFIFO_SYNC_WRITES     (1u << 16)
#define SST_CMDFIFO_SYNC_READS      (1u << 17)
#define SST_TMU_CHROMA_REG_WR_EN    (1u << 19)
#define SST_CMDFIFO_TIMEOUT_SHIFT   20u
#define SST_CMDFIFO_TIMEOUT_MASK    (0x7Fu << 20)
#define SST_TEXMEMWR_BURST_EN       (1u << 27)
#define SST_FBIINIT7_DEFAULT        (SST_TEXMEMWR_BURST_EN | SST_TMU_CHROMA_REG_WR_EN)

/* trexInit defaults (4 MB EDO, 2nd RAS bit 18) */
#define SST_TREXINIT0_DEFAULT       (1u | (0x020u << 1) | (1u << 10) | (1u << 12) | (1u << 14))
#define SST_TEX_TF_CLK_DEL_SHIFT    12u
#define SST_TEX_TF_CLK_DEL_MASK     (0xFu << 12)
#define SST_TEX_RESET_FIFO          (1u << 19)
#define SST_TEX_RESET_GRX           (1u << 20)
#define SST_TREXINIT1_DEFAULT       ((0x8u << 2) | (0x8u << 7) | (0xFu << 12))

/* 2D fast fill */
#define SSTG_FRECTFILL              3u
#define SSTG_GO                     (1u << 31)

/* DAC access & ICS5342 constants */
#define SST_DACDATA_RD              (1u << 11)
#define SST_DACREG_ICS_PLLADDR_WR   0x4u
#define SST_DACREG_ICS_PLLADDR_DATA 0x5u
#define SST_DACREG_ICS_CMD          0x6u
#define SST_DACREG_ICS_PLLADDR_RD   0x7u
#define SST_DACREG_ICS_COL_16BPP    0x50u
#define SST_DACREG_ICS_COL_24BPP    0x70u
#define SST_DACREG_ICS_VCLK0        0x0u
#define SST_DACREG_ICS_VCLK1        0x1u
#define SST_DACREG_ICS_VCLK7        0x7u
#define SST_DACREG_ICS_GCLK0        0xAu
#define SST_DACREG_ICS_GCLK1        0xBu
#define SST_DACREG_ICS_PLLCTRL      0xEu
#define SST_DACREG_ICS_GCLK1_DEF    0x79u
#define SST_DACREG_ICS_VCLK1_DEF    0x55u
#define SST_DACREG_ICS_VCLK7_DEF    0x71u
#define SST_DACREG_ICS_CLK1SEL      (1u << 4)
#define SST_DACREG_ICS_CLK0SEL      (1u << 5)
#define SST_DACREG_ICS_CLK0FREQ     0x7u

/* 3D Render register bits */
#define SST_ENRECTCLIP              (1u << 0)
#define SST_ENCHROMAKEY             (1u << 1)
#define SST_ENDEPTHBUFFER           (1u << 4)
#define SST_ZFUNC_SHIFT             5u
#define SST_ENDITHER                (1u << 8)
#define SST_RGBWRMASK               (1u << 9)
#define SST_ZAWRMASK                (1u << 10)
#define SST_DRAWBUFFER_BACK         (1u << 14)

#define SST_RGBSEL_RGBA             (0u << 0)
#define SST_RGBSEL_TMUOUT           (1u << 0)
#define SST_RGBSEL_C1               (2u << 0)
#define SST_ASEL_RGBA               (0u << 2)
#define SST_ASEL_TMUOUT             (1u << 2)
#define SST_CC_ZERO_OTHER           (1u << 8)
#define SST_CC_SUB_CLOCAL           (1u << 9)
#define SST_CC_MONE                 (0u << 10)
#define SST_CC_MCLOCAL              (1u << 10)
#define SST_CC_REV_BLEND            (1u << 13)
#define SST_CC_ADD_CLOCAL           (1u << 14)
#define SST_CC_PASS                 (SST_CC_MONE)
#define SST_CC_REPLACE              (SST_CC_ZERO_OTHER | SST_CC_ADD_CLOCAL)
#define SST_CC_ADD                  (SST_CC_MONE | SST_CC_ADD_CLOCAL)
#define SST_CC_MULT                 (SST_CC_MCLOCAL | SST_CC_REV_BLEND)
#define SST_CCA_ZERO_OTHER          (1u << 17)
#define SST_CCA_MONE                (0u << 19)
#define SST_CCA_MCLOCAL             (1u << 19)
#define SST_CCA_REV_BLEND           (1u << 22)
#define SST_CCA_ADD_CLOCAL          (1u << 23)
#define SST_CCA_PASS                (SST_CCA_MONE)
#define SST_CCA_REPLACE             (SST_CCA_ZERO_OTHER | SST_CCA_ADD_CLOCAL)
#define SST_CCA_ADD                 (SST_CCA_MONE | SST_CCA_ADD_CLOCAL)
#define SST_CCA_MULT                (SST_CCA_MCLOCAL | SST_CCA_REV_BLEND)
#define SST_PARMADJUST              (1u << 26)
#define SST_ENTEXTUREMAP            (1u << 27)
#define SST_RGBAZ_CLAMP             (1u << 28)

#define SST_ENALPHAFUNC             (1u << 0)
#define SST_ALPHAFUNC_SHIFT         1u
#define SST_ENALPHABLEND            (1u << 4)
#define SST_RGBSRCFACT_SHIFT        8u
#define SST_RGBDSTFACT_SHIFT        12u
#define SST_ASRCFACT_SHIFT          16u
#define SST_ADSTFACT_SHIFT          20u
#define SST_ALPHAREF_SHIFT          24u
#define SST_A_ZERO                  0u
#define SST_A_SRCALPHA              1u
#define SST_A_COLOR                 2u
#define SST_A_DSTALPHA              3u
#define SST_A_ONE                   4u
#define SST_AOM_SRCALPHA            5u
#define SST_AOM_COLOR               6u
#define SST_AOM_DSTALPHA            7u

#define SST_ENFOGGING               (1u << 0)
#define SST_FOG_ALPHA               (1u << 3)

#define SST_LFB_565                 0u
#define SST_LFB_READFRONT           (0u << 6)
#define SST_LFB_READBACK            (1u << 6)
#define SST_LFB_LANES_ARGB          (0u << 9)

#define SST_TPERSP_ST               (1u << 0)
#define SST_TMINFILTER              (1u << 1)
#define SST_TMAGFILTER              (1u << 2)
#define SST_TLODDITHER              (1u << 4)
#define SST_TCLAMPS                 (1u << 6)
#define SST_TCLAMPT                 (1u << 7)
#define SST_TFMT_P8_ARGB6666        (6u << 8)
#define SST_TFMT_RGB565             (10u << 8)
#define SST_TFMT_ARGB1555           (11u << 8)
#define SST_TFMT_ARGB4444           (12u << 8)
#define SST_TC_ZERO_OTHER           (1u << 12)
#define SST_TC_MONE                 (0u << 14)
#define SST_TC_MCLOCAL              (1u << 14)
#define SST_TC_REV_BLEND            (1u << 17)
#define SST_TC_ADD_CLOCAL           (1u << 18)
#define SST_TC_PASS                 (SST_TC_MONE)
#define SST_TC_REPLACE              (SST_TC_ZERO_OTHER | SST_TC_ADD_CLOCAL)
#define SST_TC_ADD                  (SST_TC_MONE | SST_TC_ADD_CLOCAL)
#define SST_TC_MULT                 (SST_TC_MCLOCAL | SST_TC_REV_BLEND)
#define SST_TCA_ZERO_OTHER          (1u << 21)
#define SST_TCA_MONE                (0u << 23)
#define SST_TCA_MCLOCAL             (1u << 23)
#define SST_TCA_REV_BLEND           (1u << 26)
#define SST_TCA_ADD_CLOCAL          (1u << 27)
#define SST_TCA_PASS                (SST_TCA_MONE)
#define SST_TCA_REPLACE             (SST_TCA_ZERO_OTHER | SST_TCA_ADD_CLOCAL)
#define SST_TCA_ADD                 (SST_TCA_MONE | SST_TCA_ADD_CLOCAL)
#define SST_TCA_MULT                (SST_TCA_MCLOCAL | SST_TCA_REV_BLEND)

#define SST_LODBIAS_SHIFT           12u
#define SST_LOD_S_IS_WIDER          (1u << 20)
#define SST_LOD_ASPECT_SHIFT        21u
#define SST_TMIRRORS                (1u << 28)
#define SST_TMIRRORT                (1u << 29)

/* Packet 3 sSetupMode parameter mask bits */
#define SST_SETUP_RGB               (1u << 0)
#define SST_SETUP_A                 (1u << 1)
#define SST_SETUP_Z                 (1u << 2)
#define SST_SETUP_WFBI              (1u << 3)
#define SST_SETUP_W0                (1u << 4)
#define SST_SETUP_ST0               (1u << 5)
#define SST_SETUP_W1                (1u << 6)
#define SST_SETUP_ST1               (1u << 7)

#define V2_TMU_BANK_SIZE            0x00200000u /* 2 MB per DRAM bank */
#define V2_TMU_TOTAL_MEM            0x00400000u /* 4 MB per TMU */
#define V2_TEX_CACHE_SLOTS          32u
#define V2_FIFO_END_ADJUST          8u          /* room for JMP_LOCAL + fence */

/* ============================================================================
 * Video Timing Table (verified against sst1init.h)
 * ============================================================================ */
typedef struct v2_vid_timing {
    uint32_t width, height;
    uint32_t hsync_on, hsync_off;
    uint32_t vsync_on, vsync_off;
    uint32_t hbp, vbp;
    uint32_t mem_offset;
    uint32_t tiles_in_x;
    uint32_t vfifo_thresh;
    float    clk24_mhz;
} V2_VID_TIMING;

static const V2_VID_TIMING g_v2_timings[2] = {
    {  640u, 480u,  96u, 704u, 2u, 523u, 38u, 25u, 150u, 20u, 25u, 50.350f },
    {  800u, 600u, 127u, 927u, 4u, 624u, 86u, 23u, 247u, 26u, 23u, 80.000f }
};

/* ============================================================================
 * Texture Cache Entry & Device State
 * ============================================================================ */
typedef struct v2_tex_slot {
    HX_DDS7  *surf;
    uint8_t  *src_bits;
    uint32_t  fourcc;
    uint32_t  mip_count;
    uint32_t  tmu_addr;       /* byte offset in TMU DRAM (aligned to 8 B) */
    uint32_t  tex_base_addr;  /* virtual LOD 0 addr >> 3 */
    uint32_t  tmu_fmt;        /* SST_TFMT_* */
    uint32_t  lod_bits;       /* SST_LODMIN/MAX + aspect */
    uint32_t  aspect_bits;
    uint32_t  large_lod;      /* 0..8 */
    uint32_t  small_lod;      /* large_lod..8 */
    uint32_t  hw_w, hw_h;     /* uploaded pow2 dimensions (1..256) */
    float     s_scale, t_scale;
    uint32_t  last_use;
} V2_TEX_SLOT;

typedef struct v2_state {
    uint32_t  pci_probed;
    uint32_t  pci_found;
    uint8_t   bus, dev, fn;
    uint32_t  bar0_phys;
    uint32_t  cold_pci_init_en;
    uint32_t  cold_fbi_init7;

    volatile uint8_t  *mmio;      /* mapped 16 MB BAR0 */
    uint32_t  hw_active;          /* 1 if initialized & owning HW */
    uint32_t  dac_type;
    uint32_t  grx_clk_mhz;
    uint32_t  tmu_init0[2];
    uint32_t  tmu_init1[2];
    uint32_t  width, height;
    uint32_t  mem_offset;
    uint32_t  fbi_init6;
    uint32_t  vga_active;         /* 1 if Voodoo2 owns monitor */

    /* CMDFIFO ring state */
    uint32_t  cmdfifo_en;
    uint32_t  fifo_offset;        /* byte offset in FBI DRAM */
    uint32_t  fifo_size;          /* bytes */
    uint32_t  fifo_jmp_hdr;
    volatile uint32_t *fifo_start;
    volatile uint32_t *fifo_end;
    volatile uint32_t *fifo_ptr;
    uint32_t  fifo_read_off;      /* byte offset from start */
    int32_t   room_to_end;        /* bytes */
    int32_t   room_to_read;       /* bytes */

    /* Cached render state */
    uint32_t  state_dirty;
    uint32_t  z_enable;
    uint32_t  hw_fog;
    uint32_t  spec_en;
    uint32_t  stage_active[2];
    uint32_t  cur_pmask;
    uint32_t  cur_vsize_dwords;
    float     cur_s_scale[2];
    float     cur_t_scale[2];
    uint32_t  tex_gen;
    V2_TEX_SLOT tex_cache[2][V2_TEX_CACHE_SLOTS];
    uint32_t  tex_alloc[2];       /* bump ptr inside 4 MB TMU DRAM */
    uint32_t  swaps;
    uint32_t  in_flip_hook;
    uint32_t  faulted;
    uint32_t  last_tex_en;
} V2_STATE;

static V2_STATE g_v2;
static volatile uint32_t g_v2_p6_fence_var = 0u;
static void *g_v2_trace_h = V2_INVALID_HANDLE;

/* Scratch buffer for texture conversion/upload (static 256x256*2 max = 128 KB) */
static uint16_t g_v2_tex_tmp[256u * 256u];

/* ============================================================================
 * Flushed Step Trace (V2_TRACE.TXT) — safe for real-HW bring-up diagnosis
 * ============================================================================ */
HX_NO_SSE static uint32_t v2_trace_append_hex8(char *dst, uint32_t pos, uint32_t val) {
    static const char hx[] = "0123456789ABCDEF";
    dst[pos++] = '0';
    dst[pos++] = 'x';
    for (int i = 0; i < 8; i++) {
        dst[pos++] = hx[(val >> (28 - i * 4)) & 0xFu];
    }
    return pos;
}

HX_NO_SSE static void v2_trace_close(void) {
    if (g_v2_trace_h != V2_INVALID_HANDLE) {
        FlushFileBuffers(g_v2_trace_h);
        CloseHandle(g_v2_trace_h);
        g_v2_trace_h = V2_INVALID_HANDLE;
    }
}

HX_NO_SSE static void v2_trace_step(const char *tag, uint32_t v1, uint32_t v2) {
    if (g_v2_trace_h == V2_INVALID_HANDLE) return;
    char buf[96];
    uint32_t n = 0u;
    while (tag[n] && n < 48u) {
        buf[n] = tag[n];
        n++;
    }
    buf[n++] = ' ';
    n = v2_trace_append_hex8(buf, n, v1);
    buf[n++] = ' ';
    n = v2_trace_append_hex8(buf, n, v2);
    buf[n++] = '\r';
    buf[n++] = '\n';
    uint32_t w = 0u;
    WriteFile(g_v2_trace_h, buf, n, &w, HX_NULL);
    FlushFileBuffers(g_v2_trace_h);
}

HX_NO_SSE static void v2_trace_open(void) {
    v2_trace_close();
    char env[16];
    uint32_t en = GetEnvironmentVariableA("HX_V2_TRACE", env, sizeof(env));
    if (en == 0u || en >= sizeof(env) || env[0] != '1') return;
    g_v2_trace_h = CreateFileA("V2_TRACE.TXT", V2_GENERIC_WRITE, 0u, HX_NULL,
                               V2_CREATE_ALWAYS, V2_FILE_ATTR_NORM, HX_NULL);
}

/* ============================================================================
 * P6 Fence, PCI I/O, DPMI Physical Memory Mapping (STRICTLY HX_NO_SSE)
 * ============================================================================ */
HX_NO_SSE static inline void v2_p6_fence(void) {
    uint32_t tmp = 0u;
    __asm__ volatile("xchg %0, %1" : "+r"(tmp), "+m"(g_v2_p6_fence_var) : : "memory");
}

HX_NO_SSE static uint32_t v2_pci_addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    return 0x80000000u
         | ((uint32_t)bus << 16)
         | ((uint32_t)(dev & 0x1Fu) << 11)
         | ((uint32_t)(fn & 0x07u) << 8)
         | ((uint32_t)(off & 0xFCu));
}

HX_NO_SSE static uint32_t v2_pci_rd32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    hx_outl(0xCF8u, v2_pci_addr(bus, dev, fn, off));
    return hx_inl(0xCFCu);
}

HX_NO_SSE static void v2_pci_wr32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t val) {
    hx_outl(0xCF8u, v2_pci_addr(bus, dev, fn, off));
    hx_outl(0xCFCu, val);
}

static volatile uint32_t g_v2_dpmi_phys __asm__("_hx_v2_dpmi_phys") = 0u;
static volatile uint32_t g_v2_dpmi_size __asm__("_hx_v2_dpmi_size") = 0u;
static volatile uint32_t g_v2_dpmi_lin  __asm__("_hx_v2_dpmi_lin")  = 0u;

HX_NO_SSE static uint32_t v2_dpmi_map(uint32_t phys, uint32_t size) {
    g_v2_dpmi_phys = phys;
    g_v2_dpmi_size = size;
    g_v2_dpmi_lin  = 0u;
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "pushl %%edi\n\t"
        "movl _hx_v2_dpmi_phys, %%eax\n\t"
        "movw %%ax, %%cx\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%bx\n\t"
        "movl _hx_v2_dpmi_size, %%eax\n\t"
        "movw %%ax, %%di\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%si\n\t"
        "movw $0x0800, %%ax\n\t"
        "int $0x31\n\t"
        "jc 1f\n\t"
        "shll $16, %%ebx\n\t"
        "movzwl %%cx, %%ecx\n\t"
        "orl %%ecx, %%ebx\n\t"
        "movl %%ebx, _hx_v2_dpmi_lin\n\t"
        "1:\n\t"
        "popl %%edi\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        : : : "eax", "ecx", "edx", "cc", "memory");
    return g_v2_dpmi_lin;
}

HX_NO_SSE static void v2_dpmi_unmap(uint32_t lin) {
    if (!lin) return;
    g_v2_dpmi_lin = lin;
    __asm__ volatile(
        "pushl %%ebx\n\t"
        "pushl %%esi\n\t"
        "movl _hx_v2_dpmi_lin, %%eax\n\t"
        "movw %%ax, %%cx\n\t"
        "shrl $16, %%eax\n\t"
        "movw %%ax, %%bx\n\t"
        "movw $0x0801, %%ax\n\t"
        "int $0x31\n\t"
        "popl %%esi\n\t"
        "popl %%ebx\n\t"
        : : : "eax", "ecx", "edx", "cc", "memory");
}

HX_NO_SSE static inline uint32_t v2_rd(uint32_t byte_off) {
    v2_p6_fence();
    return *(volatile uint32_t *)(g_v2.mmio + byte_off);
}

HX_NO_SSE static inline void v2_wr(uint32_t byte_off, uint32_t val) {
    v2_p6_fence();
    *(volatile uint32_t *)(g_v2.mmio + byte_off) = val;
    v2_p6_fence();
}

HX_NO_SSE static void v2_delay_reads(uint32_t count) {
    for (uint32_t i = 0u; i < count; i++) {
        (void)v2_rd(V2_REG_STATUS);
    }
}

HX_NO_SSE static uint32_t v2_idle_fbi_nonop(uint32_t timeout) {
    uint32_t ok = 0u;
    for (uint32_t i = 0u; i < timeout; i++) {
        if ((v2_rd(V2_REG_STATUS) & SST_FBI_BUSY) == 0u) {
            if (++ok > 5u) return 1u;
        } else {
            ok = 0u;
        }
    }
    return 0u;
}

HX_NO_SSE static uint32_t v2_idle_direct(uint32_t timeout) {
    v2_wr(V2_REG_NOPCMD, 0u);
    uint32_t ok = 0u;
    for (uint32_t i = 0u; i < timeout; i++) {
        if ((v2_rd(V2_REG_STATUS) & SST_BUSY) == 0u) {
            if (++ok >= 3u) return 1u;
        } else {
            ok = 0u;
        }
    }
    return 0u;
}

HX_NO_SSE static uint32_t v2_probe_pci(void) {
    if (g_v2.pci_probed) return g_v2.pci_found;
    g_v2.pci_probed = 1u;
    g_v2.pci_found  = 0u;

    for (uint32_t bus = 0u; bus < 8u; bus++) {
        for (uint32_t dev = 0u; dev < 32u; dev++) {
            uint32_t id = v2_pci_rd32((uint8_t)bus, (uint8_t)dev, 0u, 0x00u);
            if ((id & 0xFFFFu) == V2_VENDOR_ID && ((id >> 16) & 0xFFFFu) == V2_DEVICE_ID) {
                uint32_t bar0 = v2_pci_rd32((uint8_t)bus, (uint8_t)dev, 0u, V2_PCI_BAR0);
                uint32_t phys = bar0 & 0xFFFFFFF0u;
                if (phys != 0u && phys != 0xFFFFFFF0u) {
                    g_v2.bus       = (uint8_t)bus;
                    g_v2.dev       = (uint8_t)dev;
                    g_v2.fn        = 0u;
                    g_v2.bar0_phys = phys;
                    g_v2.pci_found = 1u;
                    return 1u;
                }
            }
        }
    }
    return 0u;
}

static uint32_t v2_parse_env_u32(const char *name, uint32_t defv) {
    char buf[32];
    uint32_t n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0u || n >= sizeof(buf)) return defv;
    uint32_t v = 0u, any = 0u;
    for (uint32_t i = 0u; i < n; i++) {
        if (buf[i] >= '0' && buf[i] <= '9') {
            v = v * 10u + (uint32_t)(buf[i] - '0');
            any = 1u;
        } else break;
    }
    return any ? v : defv;
}

/* ============================================================================
 * RAMDAC (ICS5342) Access & PLL Computation
 * ============================================================================ */
HX_NO_SSE static void v2_dac_wr(uint32_t addr, uint32_t data) {
    v2_wr(V2_REG_DACDATA, ((addr & 7u) << 8) | (data & 0xFFu));
    v2_idle_fbi_nonop(100000u);
}

HX_NO_SSE static uint32_t v2_dac_rd(uint32_t addr) {
    v2_wr(V2_REG_DACDATA, SST_DACDATA_RD | ((addr & 7u) << 8));
    v2_delay_reads(2u);
    v2_idle_fbi_nonop(100000u);
    return v2_rd(V2_REG_FBIINIT2) & 0xFFu;
}

static uint32_t v2_compute_pll_ics(float freq_mhz, uint32_t *out_m, uint32_t *out_n, uint32_t *out_p) {
    float vco_div = 1.0f;
    uint32_t p = 4u;
    if (freq_mhz * 1.0f >= 120.0f && freq_mhz * 1.0f <= 240.0f) { vco_div = 1.0f; p = 0u; }
    else if (freq_mhz * 2.0f >= 120.0f && freq_mhz * 2.0f <= 240.0f) { vco_div = 2.0f; p = 1u; }
    else if (freq_mhz * 4.0f >= 120.0f && freq_mhz * 4.0f <= 240.0f) { vco_div = 4.0f; p = 2u; }
    else if (freq_mhz * 8.0f >= 120.0f && freq_mhz * 8.0f <= 240.0f) { vco_div = 8.0f; p = 3u; }
    if (p > 3u) return 0u;

    float ratio = (freq_mhz * vco_div) * 0.06984216f; /* / 14.318 MHz */
    float best_err = 9999.0f;
    uint32_t best_m = 0u, best_n = 0u;
    for (uint32_t np2 = 3u; np2 < 32u; np2++) {
        int32_t mp2 = (int32_t)((float)np2 * ratio + 0.5f);
        if (mp2 < 2 || mp2 >= 129) continue;
        float err = hx_d3d_fabsf(((float)mp2 / (float)np2) - ratio);
        if (err < best_err) {
            best_err = err;
            best_n = np2 - 2u;
            best_m = (uint32_t)(mp2 - 2);
        }
    }
    if (best_n == 0u) return 0u;
    *out_m = best_m;
    *out_n = best_n;
    *out_p = p;
    return 1u;
}

HX_NO_SSE static uint32_t v2_dac_detect_ics(void) {
    uint32_t init1_s = v2_rd(V2_REG_FBIINIT1);
    uint32_t init2_s = v2_rd(V2_REG_FBIINIT2);
    uint32_t cfg_s   = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE);

    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT1, init1_s | SST_VIDEO_RESET);
    v2_wr(V2_REG_FBIINIT2, init2_s & ~SST_EN_DRAM_REFRESH);
    v2_idle_fbi_nonop(100000u);

    /* Per Glide3x dac.c:236: disallow PCI FIFO writes while FBIINIT23_REMAP is set */
    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE,
                SST_INITWR_EN | SST_FBIINIT23_REMAP);
    v2_idle_fbi_nonop(100000u);

    uint32_t gclk1 = 0xFFu, vclk1 = 0xFFu, vclk7 = 0xFFu;
    uint32_t exact = 0u, attempt = 0u;
    for (attempt = 1u; attempt <= 20u; attempt++) {
        v2_idle_fbi_nonop(100000u);
        /* Per dac.c:438-449: read PLL data TWICE per register to preserve 2-byte toggle */
        v2_dac_wr(SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_GCLK1);
        gclk1 = v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);
        (void)v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);

        v2_dac_wr(SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_VCLK1);
        vclk1 = v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);
        (void)v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);

        v2_dac_wr(SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_VCLK7);
        vclk7 = v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);
        (void)v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);

        if (gclk1 == SST_DACREG_ICS_GCLK1_DEF &&
            vclk1 == SST_DACREG_ICS_VCLK1_DEF &&
            vclk7 == SST_DACREG_ICS_VCLK7_DEF) {
            exact = 1u;
            break;
        }
    }

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT1, init1_s);
    v2_wr(V2_REG_FBIINIT2, init2_s);
    v2_idle_fbi_nonop(100000u);

    v2_trace_step("S03_DAC_ICS", ((gclk1 & 0xFFu) << 16) | ((vclk1 & 0xFFu) << 8) | (vclk7 & 0xFFu),
                  (exact << 16) | (attempt & 0xFFFFu));

    if (exact) {
        g_v2.dac_type = HX_D3D7_V2_DAC_ICS5342;
        return 1u;
    }
    /* Accept ICS programming path even if registers were modified by prior run */
    if (gclk1 != 0xFFu && vclk1 != 0xFFu) {
        g_v2.dac_type = HX_D3D7_V2_DAC_ICS5342;
        return 1u;
    }
    g_v2.dac_type = HX_D3D7_V2_DAC_UNKNOWN;
    return 0u;
}

HX_NO_SSE static uint32_t v2_reset_fbi(void) {
    uint32_t f0 = v2_rd(V2_REG_FBIINIT0) | SST_GRX_RESET | SST_PCI_FIFO_RESET;
    v2_wr(V2_REG_FBIINIT0, f0);
    v2_delay_reads(1000u);
    f0 &= ~SST_PCI_FIFO_RESET;
    v2_wr(V2_REG_FBIINIT0, f0);
    v2_delay_reads(1000u);
    f0 &= ~SST_GRX_RESET;
    v2_wr(V2_REG_FBIINIT0, f0);
    v2_delay_reads(1000u);
    return 1u;
}

HX_NO_SSE static uint32_t v2_reset_tmus(void) {
    v2_wr(V2_REG_FBIINIT3, v2_rd(V2_REG_FBIINIT3) | SST_TEXMAP_DISABLE);
    v2_delay_reads(1000u);

    for (uint32_t attempt = 0u; attempt < 8u; attempt++) {
        v2_wr(V2_TMU_DIRECT_OFF(0) + V2_REG_TREXINIT0, g_v2.tmu_init0[0]);
        v2_wr(V2_TMU_DIRECT_OFF(1) + V2_REG_TREXINIT0, g_v2.tmu_init0[1]);
        v2_delay_reads(1000u);
        v2_wr(V2_TMU_DIRECT_OFF(0) + V2_REG_TREXINIT1, g_v2.tmu_init1[0]);
        v2_wr(V2_TMU_DIRECT_OFF(1) + V2_REG_TREXINIT1, g_v2.tmu_init1[1]);
        v2_delay_reads(1000u);

        v2_wr(V2_TMU_DIRECT_OFF(0) + V2_REG_TREXINIT1, g_v2.tmu_init1[0] | SST_TEX_RESET_FIFO | SST_TEX_RESET_GRX);
        v2_wr(V2_TMU_DIRECT_OFF(1) + V2_REG_TREXINIT1, g_v2.tmu_init1[1] | SST_TEX_RESET_FIFO | SST_TEX_RESET_GRX);
        v2_delay_reads(1000u);

        v2_wr(V2_TMU_DIRECT_OFF(1) + V2_REG_TREXINIT1, g_v2.tmu_init1[1]);
        v2_delay_reads(1000u);
        v2_wr(V2_TMU_DIRECT_OFF(0) + V2_REG_TREXINIT1, g_v2.tmu_init1[0]);
        v2_delay_reads(1000u);

        v2_reset_fbi();
        v2_wr(V2_REG_FBIINIT3, v2_rd(V2_REG_FBIINIT3) & ~SST_TEXMAP_DISABLE);
        v2_delay_reads(1000u);

        uint32_t d = 0u;
        while ((v2_rd(V2_REG_STATUS) & (SST_TMU_BUSY | SST_FBI_BUSY)) != 0u && d < 50000u) d++;
        if (d < 50000u) {
            /* Glide3x workaround for first TMU texture download drop */
            v2_wr(0x00F00000u, 0xDEADBEEFu);
            v2_idle_direct(200000u);
            return 1u;
        }
    }
    return 0u;
}

HX_NO_SSE static uint32_t v2_set_grx_clk_ics(float freq_mhz, uint32_t reset_tmus) {
    uint32_t m = 0u, n = 0u, p = 0u;
    if (!v2_compute_pll_ics(freq_mhz, &m, &n, &p)) return 0u;

    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) | SST_GRX_RESET | SST_PCI_FIFO_RESET);
    v2_idle_fbi_nonop(100000u);

    uint32_t init1_s = v2_rd(V2_REG_FBIINIT1);
    uint32_t init2_s = v2_rd(V2_REG_FBIINIT2);
    uint32_t cfg_s   = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE);

    v2_wr(V2_REG_FBIINIT1, init1_s | SST_VIDEO_RESET);
    v2_wr(V2_REG_FBIINIT2, init2_s & ~SST_EN_DRAM_REFRESH);
    v2_idle_fbi_nonop(100000u);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s | SST_FBIINIT23_REMAP);
    v2_idle_fbi_nonop(100000u);

    v2_dac_wr(SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_PLLCTRL);
    uint32_t pll_ctrl = v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);

    v2_dac_wr(SST_DACREG_ICS_PLLADDR_WR, SST_DACREG_ICS_GCLK0);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_DATA, m);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_DATA, (p << 5) | n);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_WR, SST_DACREG_ICS_PLLCTRL);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_DATA, pll_ctrl & ~SST_DACREG_ICS_CLK1SEL);
    v2_idle_fbi_nonop(100000u);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT1, init1_s);
    v2_wr(V2_REG_FBIINIT2, init2_s);
    v2_idle_fbi_nonop(100000u);

    v2_delay_reads(200000u);

    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~SST_PCI_FIFO_RESET);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~SST_GRX_RESET);
    v2_idle_fbi_nonop(100000u);

    if (reset_tmus) return v2_reset_tmus();
    return 1u;
}

HX_NO_SSE static uint32_t v2_set_vid_mode_ics(uint32_t video16bpp) {
    v2_idle_fbi_nonop(100000u);
    uint32_t init1_s = v2_rd(V2_REG_FBIINIT1);
    uint32_t init2_s = v2_rd(V2_REG_FBIINIT2);
    uint32_t cfg_s   = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE);

    v2_wr(V2_REG_FBIINIT1, init1_s | SST_VIDEO_RESET);
    v2_wr(V2_REG_FBIINIT2, init2_s & ~SST_EN_DRAM_REFRESH);
    v2_idle_fbi_nonop(100000u);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s | SST_FBIINIT23_REMAP);
    v2_idle_fbi_nonop(100000u);

    v2_dac_wr(SST_DACREG_ICS_CMD, video16bpp ? SST_DACREG_ICS_COL_16BPP : SST_DACREG_ICS_COL_24BPP);
    v2_idle_fbi_nonop(100000u);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT1, init1_s);
    v2_wr(V2_REG_FBIINIT2, init2_s);
    v2_idle_fbi_nonop(100000u);
    return 1u;
}

HX_NO_SSE static uint32_t v2_set_vid_clk_ics(float freq_mhz) {
    uint32_t m = 0u, n = 0u, p = 0u;
    if (!v2_compute_pll_ics(freq_mhz, &m, &n, &p)) return 0u;

    v2_idle_fbi_nonop(100000u);
    uint32_t init1_s = v2_rd(V2_REG_FBIINIT1);
    uint32_t init2_s = v2_rd(V2_REG_FBIINIT2);
    uint32_t cfg_s   = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE);

    v2_wr(V2_REG_FBIINIT1, init1_s | SST_VIDEO_RESET);
    v2_wr(V2_REG_FBIINIT2, init2_s & ~SST_EN_DRAM_REFRESH);
    v2_idle_fbi_nonop(100000u);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s | SST_FBIINIT23_REMAP);
    v2_idle_fbi_nonop(100000u);

    v2_dac_wr(SST_DACREG_ICS_PLLADDR_RD, SST_DACREG_ICS_PLLCTRL);
    uint32_t pll_ctrl = v2_dac_rd(SST_DACREG_ICS_PLLADDR_DATA);

    v2_dac_wr(SST_DACREG_ICS_PLLADDR_WR, SST_DACREG_ICS_VCLK0);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_DATA, m);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_DATA, (p << 5) | n);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_WR, SST_DACREG_ICS_PLLCTRL);
    v2_dac_wr(SST_DACREG_ICS_PLLADDR_DATA, (pll_ctrl & ~SST_DACREG_ICS_CLK0FREQ) | SST_DACREG_ICS_CLK0SEL);
    v2_idle_fbi_nonop(100000u);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, cfg_s);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT1, init1_s);
    v2_wr(V2_REG_FBIINIT2, init2_s);
    v2_idle_fbi_nonop(100000u);
    return 1u;
}

/* ============================================================================
 * Rendering Register Clear & Safe TMU Clock-Delay Setup (Glide3x sst1init.c / video.c)
 * ============================================================================ */
HX_NO_SSE static void v2_init_rendering_registers(void) {
    /* Zero vAx..dwdy (0x008..0x07C) */
    for (uint32_t off = 0x008u; off <= 0x07Cu; off += 4u) v2_wr(off, 0u);
    /* Zero fbzColorPath..clipBottomTop (0x104..0x11C) */
    for (uint32_t off = 0x104u; off <= 0x11Cu; off += 4u) v2_wr(off, 0u);
    /* Zero fogColor..color1 (0x12C..0x148) */
    for (uint32_t off = 0x12Cu; off <= 0x148u; off += 4u) v2_wr(off, 0u);
    /* Zero sSetupMode..sTow1 (0x260..0x29C) */
    for (uint32_t off = 0x260u; off <= 0x29Cu; off += 4u) v2_wr(off, 0u);
    /* Clear fbistat and trianglesOut */
    v2_wr(V2_REG_NOPCMD, 3u);
    /* Zero fogTable[32] (0x160..0x1DC) */
    for (uint32_t off = 0x160u; off <= 0x1DCu; off += 4u) v2_wr(off, 0u);
    /* Zero 2D bltSrcBase..bltClipY (0x2C0..0x2D8), bltSrcXY..bltColor (0x2E0..0x2F0), bltCommand */
    for (uint32_t off = 0x2C0u; off <= 0x2D8u; off += 4u) v2_wr(off, 0u);
    for (uint32_t off = 0x2E0u; off <= 0x2F0u; off += 4u) v2_wr(off, 0u);
    v2_wr(V2_REG_BLTCMD, 0u);
    /* Zero TMU textureMode..texBaseAddr38 (0x300..0x318) */
    for (uint32_t off = 0x300u; off <= 0x318u; off += 4u) v2_wr(off, 0u);
    /* Zero nccTable0[12] (0x324..0x350), nccTable1[12] (0x354..0x380), tchromaKey/Range */
    for (uint32_t off = 0x324u; off <= 0x380u; off += 4u) v2_wr(off, 0u);
    v2_wr(V2_REG_TCHROMAKEY, 0u);
    v2_wr(V2_REG_TCHROMARANGE, 0u);
}

HX_NO_SSE static uint32_t v2_apply_tmu_clkdel(void) {
    /* Safe verified defaults from Glide3x video.c:1372-1442 (never sweep 0..15!) */
    uint32_t ft_del  = 0x4u;
    uint32_t tf0_del = 0x6u;
    uint32_t tf1_del = 0x6u;
    if (g_v2.grx_clk_mhz < 80u) {
        ft_del++;
        tf0_del++;
        tf1_del++;
    }
    ft_del  = v2_parse_env_u32("HX_V2_FTDEL",  ft_del)  & 0xFu;
    tf0_del = v2_parse_env_u32("HX_V2_TF0DEL", tf0_del) & 0xFu;
    tf1_del = v2_parse_env_u32("HX_V2_TF1DEL", tf1_del) & 0xFu;

    v2_wr(V2_REG_FBIINIT3, (v2_rd(V2_REG_FBIINIT3) & ~SST_FT_CLK_DEL_MASK) |
          (ft_del << SST_FT_CLK_DEL_SHIFT));
    v2_idle_fbi_nonop(100000u);

    g_v2.tmu_init1[0] = (g_v2.tmu_init1[0] & ~SST_TEX_TF_CLK_DEL_MASK) |
                        (tf0_del << SST_TEX_TF_CLK_DEL_SHIFT);
    g_v2.tmu_init1[1] = (g_v2.tmu_init1[1] & ~SST_TEX_TF_CLK_DEL_MASK) |
                        (tf1_del << SST_TEX_TF_CLK_DEL_SHIFT);
    return v2_reset_tmus();
}

/* ============================================================================
 * CMDFIFO Ring Transport
 * ============================================================================ */
HX_NO_SSE static uint32_t v2_cmdfifo_enable(void) {
    uint32_t start = (3u * g_v2.mem_offset) << 12;
    uint32_t avail = ((1024u - 3u * g_v2.mem_offset) << 12);
    uint32_t size  = (avail > (256u * 1024u)) ? (256u * 1024u) : avail;
    uint32_t page_start = start >> 12;
    uint32_t page_end   = (start + size - 1u) >> 12;

    v2_idle_direct(200000u);
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~(SST_MEM_FIFO_EN | SST_EN_LFB_MEMFIFO | SST_EN_TEX_MEMFIFO));
    (void)v2_rd(V2_REG_STATUS);

    uint32_t f7 = v2_rd(V2_REG_FBIINIT7);
    f7 &= ~(SST_EN_CMDFIFO | SST_EN_CMDFIFO_OFFSCREEN | SST_CMDFIFO_DISABLE_HOLES |
            SST_CMDFIFO_SYNC_WRITES | SST_CMDFIFO_SYNC_READS |
            SST_CMDFIFO_RDFETCH_MASK | SST_CMDFIFO_TIMEOUT_MASK);
    f7 |= SST_CMDFIFO_SYNC_WRITES | SST_CMDFIFO_SYNC_READS |
          (0x10u << SST_CMDFIFO_RDFETCH_SHIFT) | (127u << SST_CMDFIFO_TIMEOUT_SHIFT);
    v2_wr(V2_REG_FBIINIT7, f7);
    (void)v2_rd(V2_REG_STATUS);

    uint32_t ie = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE);
    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE,
                (ie & ~(SST_INITWR_EN | SST_PCI_FIFOWR_EN)) | SST_INITWR_EN);

    v2_wr(V2_REG_CMDFIFO_BASE, (page_end << 16) | page_start);
    (void)v2_rd(V2_REG_STATUS);
    v2_wr(V2_REG_CMDFIFO_READPTR, start);
    (void)v2_rd(V2_REG_STATUS);
    v2_wr(V2_REG_CMDFIFO_AMIN, start - 4u);
    (void)v2_rd(V2_REG_STATUS);
    v2_wr(V2_REG_CMDFIFO_AMAX, start - 4u);
    (void)v2_rd(V2_REG_STATUS);
    v2_wr(V2_REG_CMDFIFO_DEPTH, 0u);
    (void)v2_rd(V2_REG_STATUS);
    v2_wr(V2_REG_CMDFIFO_HOLES, 0u);
    (void)v2_rd(V2_REG_STATUS);
    v2_idle_direct(200000u);

    v2_wr(V2_REG_FBIINIT7, f7 | SST_EN_CMDFIFO | SST_EN_CMDFIFO_OFFSCREEN);
    (void)v2_rd(V2_REG_STATUS);

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE,
                ie | SST_INITWR_EN | SST_PCI_FIFOWR_EN);

    g_v2.fifo_offset   = start;
    g_v2.fifo_size     = size;
    g_v2.fifo_jmp_hdr  = SSTCP_PKT0_JMP_LOCAL | (start << 4);
    g_v2.fifo_start    = (volatile uint32_t *)(g_v2.mmio + V2_CMDFIFO_OFFSET);
    g_v2.fifo_end      = (volatile uint32_t *)(g_v2.mmio + V2_CMDFIFO_OFFSET + size);
    g_v2.fifo_ptr      = g_v2.fifo_start;
    g_v2.fifo_read_off = 0u;
    g_v2.room_to_end   = (int32_t)(size - V2_FIFO_END_ADJUST);
    g_v2.room_to_read  = g_v2.room_to_end - 4;
    g_v2.cmdfifo_en    = 1u;
    return 1u;
}

HX_NO_SSE static void v2_fifo_make_room(uint32_t nbytes) {
    if (g_v2.faulted) return;
    int32_t need = (int32_t)nbytes + 4;
    for (uint32_t wraps = 0u; wraps < 4u; wraps++) {
        uint32_t spins = 0u;
        while (g_v2.room_to_read < need) {
            uint32_t hw_rp = v2_rd(V2_REG_CMDFIFO_READPTR);
            if (hw_rp < g_v2.fifo_offset || hw_rp >= g_v2.fifo_offset + g_v2.fifo_size) {
                g_v2.faulted = 1u;
                return;
            }
            uint32_t cur_off = hw_rp - g_v2.fifo_offset;
            int32_t dist = (int32_t)cur_off - (int32_t)g_v2.fifo_read_off;
            g_v2.room_to_read += dist;
            if (cur_off < g_v2.fifo_read_off) {
                g_v2.room_to_read += (int32_t)(g_v2.fifo_size - V2_FIFO_END_ADJUST);
            }
            g_v2.fifo_read_off = cur_off;
            if (++spins > 2000000u) {
                g_v2.faulted = 1u;
                return;
            }
        }
        if (g_v2.room_to_end <= need) {
            *g_v2.fifo_ptr = g_v2.fifo_jmp_hdr;
            v2_p6_fence();
            g_v2.room_to_read -= g_v2.room_to_end;
            g_v2.room_to_end   = (int32_t)(g_v2.fifo_size - V2_FIFO_END_ADJUST);
            g_v2.fifo_ptr      = g_v2.fifo_start;
            continue;
        }
        return;
    }
    g_v2.faulted = 1u;
}

HX_NO_SSE static inline void v2_fifo_ensure(uint32_t nwords) {
    if (g_v2.faulted) return;
    int32_t nbytes = (int32_t)(nwords << 2);
    if (g_v2.room_to_end <= nbytes + 4 || g_v2.room_to_read < nbytes + 4) {
        v2_fifo_make_room((uint32_t)nbytes);
    }
}

HX_NO_SSE static inline void v2_fifo_commit(uint32_t nwords) {
    int32_t nbytes = (int32_t)(nwords << 2);
    g_v2.fifo_ptr     += nwords;
    g_v2.room_to_end  -= nbytes;
    g_v2.room_to_read -= nbytes;
}

HX_NO_SSE static void v2_pkt1_reg(uint32_t chip_id, uint32_t reg_byte_off, uint32_t val) {
    if (g_v2.faulted) return;
    v2_fifo_ensure(2u);
    if (g_v2.faulted) return;
    uint32_t hdr = (1u << 16) | ((chip_id & 0xFu) << 11) | ((reg_byte_off << 1) & 0x07F8u) | SSTCP_PKT1;
    g_v2.fifo_ptr[0] = hdr;
    g_v2.fifo_ptr[1] = val;
    v2_fifo_commit(2u);
}

HX_NO_SSE static void v2_pkt5_tex(uint32_t tex_byte_off, uint32_t nwords, const uint32_t *data) {
    if (g_v2.faulted) return;
    uint32_t done = 0u;
    while (done < nwords) {
        uint32_t chunk = nwords - done;
        if (chunk > 512u) chunk = 512u;
        v2_fifo_ensure(chunk + 2u);
        if (g_v2.faulted) return;
        uint32_t hdr1 = SSTCP_PKT5_TEXPORT | (chunk << 3) | SSTCP_PKT5;
        uint32_t hdr2 = (tex_byte_off + (done << 2)) & 0x01FFFFFFu;
        g_v2.fifo_ptr[0] = hdr1;
        g_v2.fifo_ptr[1] = hdr2;
        for (uint32_t i = 0u; i < chunk; i++) {
            g_v2.fifo_ptr[2u + i] = data[done + i];
        }
        v2_fifo_commit(chunk + 2u);
        done += chunk;
    }
}

HX_NO_SSE static uint32_t v2_fifo_idle(uint32_t timeout) {
    if (!g_v2.hw_active) return 1u;
    if (g_v2.faulted) return 0u;
    if (g_v2.cmdfifo_en) {
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_NOPCMD, 0u);
        if (g_v2.faulted) return 0u;
        v2_p6_fence();
        uint32_t ok = 0u;
        for (uint32_t i = 0u; i < timeout; i++) {
            uint32_t st = v2_rd(V2_REG_STATUS);
            uint32_t dp = v2_rd(V2_REG_CMDFIFO_DEPTH);
            if ((st & SST_BUSY) == 0u && dp == 0u) {
                if (++ok >= 3u) return 1u;
            } else {
                ok = 0u;
            }
        }
        return 0u;
    }
    return v2_idle_direct(timeout);
}

/* ============================================================================
 * Flip Hook (called by DDDRAW.DLL SURFACE.ASM Flip())
 * ============================================================================ */
HX_NO_SSE static uint32_t HX_STDCALL v2_flip_hook(void *pPrimarySurf, uint32_t dwFlags) {
    (void)pPrimarySurf;
    if (!g_v2.hw_active || !g_v2.cmdfifo_en || g_v2.faulted || g_v2.in_flip_hook) return 0u;
    g_v2.in_flip_hook = 1u;

    /* Avoid overflowing the 2-deep swap queue while yielding to DSOUND mixer */
    uint32_t spins = 0u;
    while (((v2_rd(V2_REG_STATUS) & SST_SWAPBUFPENDING_MASK) >> SST_SWAPBUFPENDING_SHIFT) >= 2u) {
        if ((spins & 0x3FFu) == 0u) {
            (void)SwitchToThread();
        }
        if (++spins > 2000000u) break;
    }

    uint32_t sync = (dwFlags & HX_DDFLIP_NOVSYNC) ? 0u : 1u;
    /* Per Glide3x gglide.c:1013-1028: naked write keeps status[30:28] in sync with CMDFIFO */
    v2_wr(V2_REG_SWAPBUFCMD, sync);
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_SWAPBUFCMD, sync);
    v2_p6_fence();
    g_v2.swaps++;
    g_v2.state_dirty = 1u;
    g_v2.in_flip_hook = 0u;
    if (sync != 0u) {
        (void)SwitchToThread();
    }
    return 1u;
}

/* ============================================================================
 * Hardware Initialization & Safe Shutdown
 * ============================================================================ */
HX_NO_SSE static void v2_load_linear_gamma(void) {
    /* Must run while SST_VIDEO_RESET == 0 (Spec r1.16) */
    for (uint32_t x = 0u; x < 32u; x++) {
        uint32_t c = x << 3;
        v2_wr(V2_REG_CLUTDATA, (x << 24) | (c << 16) | (c << 8) | c);
    }
    v2_wr(V2_REG_CLUTDATA, (32u << 24) | 0x00FFFFFFu);
}

HX_NO_SSE static void v2_hw_shutdown(void) {
    if (!g_v2.mmio) return;

    if (g_hx_d3d7_bridge.set_flip_hook) {
        g_hx_d3d7_bridge.set_flip_hook(HX_NULL);
    }

    if (g_v2.cmdfifo_en) {
        if (!g_v2.faulted) v2_fifo_idle(200000u);
        g_v2.cmdfifo_en = 0u;
        v2_wr(V2_REG_FBIINIT7, v2_rd(V2_REG_FBIINIT7) & ~SST_EN_CMDFIFO);
        v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) | SST_GRX_RESET | SST_EN_LFB_MEMFIFO | SST_EN_TEX_MEMFIFO);
        v2_delay_reads(4u);
        v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~SST_GRX_RESET);
    }

    v2_idle_direct(200000u);

    /* Blank DAC & stop video/DRAM refresh before toggling pass-through */
    v2_wr(V2_REG_FBIINIT1, v2_rd(V2_REG_FBIINIT1) | SST_VIDEO_RESET | SST_VIDEO_BLANK_EN);
    v2_wr(V2_REG_FBIINIT2, v2_rd(V2_REG_FBIINIT2) & ~SST_EN_DRAM_REFRESH);
    v2_reset_fbi();

    /* Restore VGA pass-through: fbiInit0[0] = 0 -> GeForce2 MX owns monitor */
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~SST_EN_VGA_PASSTHRU);
    v2_wr(V2_REG_FBIINIT1, v2_rd(V2_REG_FBIINIT1) | SST_VIDEO_BLANK_EN);
    v2_idle_fbi_nonop(100000u);

    if (g_v2.dac_type == HX_D3D7_V2_DAC_ICS5342) {
        v2_set_grx_clk_ics(30.0f, 0u);
    }

    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, g_v2.cold_pci_init_en);
    v2_dpmi_unmap((uint32_t)(uintptr_t)g_v2.mmio);
    g_v2.mmio       = HX_NULL;
    g_v2.hw_active  = 0u;
    g_v2.vga_active = 0u;
    g_v2.faulted    = 0u;
}

void hx_d3d7_v2_emergency_shutdown(void) {
    if (g_v2.hw_active || g_v2.mmio) {
        v2_hw_shutdown();
    }
}

HX_NO_SSE static uint32_t v2_hw_init(uint32_t width, uint32_t height) {
    const V2_VID_TIMING *vt = HX_NULL;
    if (width == 640u && height == 480u)      vt = &g_v2_timings[0];
    else if (width == 800u && height == 600u) vt = &g_v2_timings[1];
    else return HX_D3DERR_INVALID_DEVICE;

    if (!v2_probe_pci()) return HX_D3DERR_INVALID_DEVICE;
    if (g_v2.hw_active) v2_hw_shutdown();

    v2_trace_open();
    g_v2.faulted = 0u;

    /* S01_MAP: Enable PCI memory access & map 16 MB BAR0 */
    uint32_t cmd = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_COMMAND);
    if ((cmd & SST_PCIMEM_ACCESS_EN) == 0u) {
        v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_COMMAND, cmd | SST_PCIMEM_ACCESS_EN);
    }

    uint32_t lin = v2_dpmi_map(g_v2.bar0_phys, V2_MMIO_SIZE);
    if (!lin) {
        v2_trace_step("S01_MAP_FAIL", g_v2.bar0_phys, 0u);
        v2_trace_close();
        return HX_E_FAIL;
    }
    g_v2.mmio = (volatile uint8_t *)(uintptr_t)lin;

    /* Latch cold PCI/clock straps BEFORE resetting init regs */
    g_v2.cold_pci_init_en = v2_pci_rd32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE);
    g_v2.cold_fbi_init7   = v2_rd(V2_REG_FBIINIT7);
    uint32_t clk_mhz = 50u + ((g_v2.cold_fbi_init7 >> 2) & 0x3Fu);
    if (clk_mhz < 50u || clk_mhz > 90u) clk_mhz = 90u;
    clk_mhz = v2_parse_env_u32("HX_V2_CLK", clk_mhz);
    if (clk_mhz < 50u) clk_mhz = 50u;
    if (clk_mhz > 95u) clk_mhz = 95u;
    g_v2.grx_clk_mhz = clk_mhz;
    v2_trace_step("S01_MAP", g_v2.bar0_phys, (g_v2.grx_clk_mhz << 16) | (lin & 0xFFFFu));

    /* S02_RESET: Enable FBIINIT writes (PCI FIFO writes disabled during reset) */
    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, SST_INITWR_EN);
    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_BUS_SNOOP0, 0u);
    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_BUS_SNOOP1, 0u);
    v2_delay_reads(3u);

    v2_wr(V2_REG_FBIINIT3,
          (SST_FBIINIT3_DEFAULT & ~(SST_FT_CLK_DEL_MASK | SST_TF_FIFO_THRESH_MASK)) |
          (0x8u << SST_FT_CLK_DEL_SHIFT) | (0x8u << SST_TF_FIFO_THRESH_SHIFT));
    v2_delay_reads(3u);

    /* Reset video before graphics/PCI FIFO */
    v2_wr(V2_REG_FBIINIT1, v2_rd(V2_REG_FBIINIT1) | SST_VIDEO_RESET);
    v2_delay_reads(3u);
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) | SST_GRX_RESET | SST_PCI_FIFO_RESET);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~SST_PCI_FIFO_RESET);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) & ~SST_GRX_RESET);
    v2_idle_fbi_nonop(100000u);

    /* Reset all FBIINIT0..7 to verified Glide defaults (keeps fbiInit0[0]=0) */
    v2_wr(V2_REG_FBIINIT0, SST_FBIINIT0_DEFAULT);
    v2_wr(V2_REG_FBIINIT1, SST_FBIINIT1_DEFAULT);
    v2_wr(V2_REG_FBIINIT2, SST_FBIINIT2_DEFAULT);
    v2_wr(V2_REG_FBIINIT3,
          (SST_FBIINIT3_DEFAULT & ~(SST_FT_CLK_DEL_MASK | SST_TF_FIFO_THRESH_MASK)) |
          (0x8u << SST_FT_CLK_DEL_SHIFT) | (0x8u << SST_TF_FIFO_THRESH_SHIFT));
    v2_wr(V2_REG_FBIINIT4, SST_FBIINIT4_DEFAULT);
    v2_wr(V2_REG_FBIINIT5, SST_FBIINIT5_DEFAULT);
    v2_wr(V2_REG_FBIINIT6, SST_FBIINIT6_DEFAULT);
    g_v2.fbi_init6 = SST_FBIINIT6_DEFAULT;
    v2_wr(V2_REG_FBIINIT7, SST_FBIINIT7_DEFAULT);
    v2_idle_fbi_nonop(100000u);

    /* Enable PCI FIFO writes */
    v2_pci_wr32(g_v2.bus, g_v2.dev, g_v2.fn, V2_PCI_INIT_ENABLE, SST_INITWR_EN | SST_PCI_FIFOWR_EN);
    v2_trace_step("S02_RESET", v2_rd(V2_REG_STATUS), g_v2.cold_fbi_init7);

    /* S03_DAC: Detect ICS5342 RAMDAC */
    if (!v2_dac_detect_ics()) {
        v2_trace_step("S03_DAC_FAIL", v2_rd(V2_REG_STATUS), 0u);
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }

    g_v2.tmu_init0[0] = SST_TREXINIT0_DEFAULT;
    g_v2.tmu_init0[1] = SST_TREXINIT0_DEFAULT;
    g_v2.tmu_init1[0] = SST_TREXINIT1_DEFAULT;
    g_v2.tmu_init1[1] = SST_TREXINIT1_DEFAULT;

    /* S04_CLK16: 16 MHz startup clock for safe TMU init */
    v2_trace_step("S04_CLK16_BEG", 16u, v2_rd(V2_REG_STATUS));
    if (!v2_set_grx_clk_ics(16.0f, 1u)) {
        v2_trace_step("S04_CLK16_FAIL", v2_rd(V2_REG_STATUS), 0u);
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }
    v2_trace_step("S04_CLK16_OK", v2_rd(V2_REG_STATUS), v2_rd(V2_REG_FBIINIT3));

    /* S05_DRAM_KICK: Memory & PCI tuning + 50x50 DRAM precharge kick + zero render regs */
    v2_wr(V2_REG_FBIINIT1, (v2_rd(V2_REG_FBIINIT1) & ~SST_PCI_WRWS_1) | SST_LFB_READ_EN);
    v2_wr(V2_REG_FBIINIT2, (v2_rd(V2_REG_FBIINIT2) & ~SST_SWAP_ALGORITHM_MASK) | SST_SWAP_VSYNC);
    v2_wr(V2_REG_FBIINIT4, v2_rd(V2_REG_FBIINIT4) | SST_EN_LFB_RDAHEAD);
    v2_wr(V2_REG_FBIINIT3, v2_rd(V2_REG_FBIINIT3) | SST_ALT_REGMAPPING);
    v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) | SST_EN_ENDIAN_SWAPPING);
    v2_wr(V2_REG_FBIINIT2, (v2_rd(V2_REG_FBIINIT2) & ~SST_DRAM_REFRESH_CNTR_MASK) |
          SST_DRAM_REFRESH_16MS | SST_EN_DRAM_REFRESH);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT2, v2_rd(V2_REG_FBIINIT2) | SST_EN_DRAM_RD_AHEAD_FIFO | SST_EN_FAST_RD_AHEAD_WR);
    v2_delay_reads(2u);

    /* 50x50 DRAM precharge kick (Glide3x sst1init.c:695) */
    v2_wr(V2_REG_C1, 0u);
    v2_wr(V2_REG_C0, 0u);
    v2_wr(V2_REG_ZACOLOR, 0u);
    v2_wr(V2_REG_CLIP_LR, 100u);
    v2_wr(V2_REG_CLIP_BT, 100u);
    v2_wr(V2_REG_FBZMODE, SST_RGBWRMASK | SST_ZAWRMASK);
    v2_wr(V2_REG_FASTFILLCMD, 0u);
    v2_wr(V2_REG_NOPCMD, 1u);
    v2_idle_fbi_nonop(200000u);
    v2_init_rendering_registers();
    uint32_t kick_ok = v2_idle_fbi_nonop(200000u);
    v2_trace_step("S05_DRAM_KICK", kick_ok, v2_rd(V2_REG_STATUS));
    if (!kick_ok) {
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }

    /* S06_VID_REGS: Video timing setup (keeps SST_VIDEO_RESET=1) */
    g_v2.width      = vt->width;
    g_v2.height     = vt->height;
    g_v2.mem_offset = vt->mem_offset;

    v2_wr(V2_REG_FBIINIT1, v2_rd(V2_REG_FBIINIT1) | SST_VIDEO_RESET);
    v2_wr(V2_REG_HSYNC,     (vt->hsync_off << 16) | vt->hsync_on);
    v2_wr(V2_REG_VSYNC,     (vt->vsync_off << 16) | vt->vsync_on);
    v2_wr(V2_REG_BACKPORCH, (vt->vbp << 16) | vt->hbp);
    v2_wr(V2_REG_VIDEODIM,  (vt->height << 16) | (vt->width - 1u));

    /* 4 MB FBI banked memory map & tilesInX */
    v2_wr(V2_REG_FBIINIT2, (v2_rd(V2_REG_FBIINIT2) & ~SST_VIDEO_BUF_OFF_MASK) |
          (vt->mem_offset << SST_VIDEO_BUF_OFF_SHIFT) | SST_DRAM_BANKING_CONFIG | SST_EN_DRAM_BANKED);
    v2_wr(V2_REG_FBIINIT1, (v2_rd(V2_REG_FBIINIT1) & ~SST_VIDEO_TILES_MASK) |
          (((vt->tiles_in_x >> 1) & 0xFu) << SST_VIDEO_TILES_X_SHIFT) |
          (((vt->tiles_in_x >> 5) & 0x1u) << SST_VIDEO_TILES_X_MSB_SHIFT));
    g_v2.fbi_init6 = (g_v2.fbi_init6 & ~SST_VIDEO_TILES_X_LSB) |
                     ((vt->tiles_in_x & 0x1u) << SST_VIDEO_TILES_X_LSB_SHIFT);
    v2_wr(V2_REG_FBIINIT6, g_v2.fbi_init6);

    v2_wr(V2_REG_FBIINIT3, (v2_rd(V2_REG_FBIINIT3) & ~(SST_VIDEO_FIFO_THRESH_MASK | SST_YORIGIN_TOP_MASK)) |
          (vt->vfifo_thresh << SST_VIDEO_FIFO_THRESH_SHIFT) |
          ((vt->height - 1u) << SST_YORIGIN_TOP_SHIFT));
    v2_idle_fbi_nonop(100000u);

    /* Configure 2 color + 1 aux buffer, reserve tail for CMDFIFO */
    v2_wr(V2_REG_FBIINIT4, (v2_rd(V2_REG_FBIINIT4) &
          ~(SST_MEM_FIFO_ROW_BASE_MASK | SST_MEM_FIFO_ROW_ROLL_MASK | SST_MEM_FIFO_LWM_MASK)) |
          (0x3FFu << SST_MEM_FIFO_ROW_ROLL_SHIFT) |
          ((3u * vt->mem_offset) << SST_MEM_FIFO_ROW_BASE_SHIFT) |
          (23u << SST_MEM_FIFO_LWM_SHIFT));
    v2_wr(V2_REG_FBIINIT5, (v2_rd(V2_REG_FBIINIT5) & ~SST_BUFFER_ALLOC_MASK) | SST_BUFFER_ALLOC_2C1Z |
          SST_VIDEO_CLK_SLAVE_OE_EN | SST_VID_CLK_2X_OUT_OE_EN | SST_VID_CLK_DAC_DATA16_SEL);
    v2_wr(V2_REG_FBIINIT0, (v2_rd(V2_REG_FBIINIT0) & ~SST_PCI_FIFO_LWM_MASK) | (13u << SST_PCI_FIFO_LWM_SHIFT));
    v2_idle_fbi_nonop(100000u);

    /* 24bpp DAC video output (standard Glide 3x CVG path) */
    v2_wr(V2_REG_FBIINIT1, (v2_rd(V2_REG_FBIINIT1) & ~SST_VIDEO_MASK) |
          SST_VIDEO_DATA_OE_EN | SST_VIDEO_BLANK_OE_EN |
          SST_VIDEO_HVSYNC_OE_EN | SST_VIDEO_DCLK_OE_EN |
          (1u << SST_VIDEO_VCLK_DEL_SHIFT) | SST_VIDEO_24BPP_EN | SST_VIDEO_FILTER_EN);
    v2_wr(V2_REG_VIDFILTER_THRESH, 0x080408u);
    v2_idle_fbi_nonop(100000u);

    /* Preliminary FT/TF clock delays */
    uint32_t prel_ok = v2_apply_tmu_clkdel();
    v2_trace_step("S06_VID_REGS", prel_ok, (vt->width << 16) | vt->height);
    if (!prel_ok) {
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }

    /* S07_CLK90: Ramp to operational graphics clock */
    v2_trace_step("S07_CLK90_BEG", g_v2.grx_clk_mhz, v2_rd(V2_REG_STATUS));
    if (!v2_set_grx_clk_ics((float)g_v2.grx_clk_mhz, 1u)) {
        v2_trace_step("S07_CLK90_FAIL", v2_rd(V2_REG_STATUS), 0u);
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }
    v2_trace_step("S07_CLK90_OK", v2_rd(V2_REG_STATUS), g_v2.grx_clk_mhz);

    /* S08_VID_CLK: Program DAC video mode & video clock, release video reset, apply final clkdel */
    if (!v2_set_vid_mode_ics(0u) || !v2_set_vid_clk_ics(vt->clk24_mhz)) {
        v2_trace_step("S08_VID_CLK_FAIL", v2_rd(V2_REG_STATUS), 0u);
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }
    v2_delay_reads(200000u);
    v2_wr(V2_REG_FBIINIT1, v2_rd(V2_REG_FBIINIT1) & ~SST_VIDEO_RESET);
    v2_idle_fbi_nonop(100000u);
    v2_wr(V2_REG_FBIINIT2, v2_rd(V2_REG_FBIINIT2) | SST_EN_DRAM_REFRESH);
    v2_idle_fbi_nonop(100000u);
    uint32_t clkdel_ok = v2_apply_tmu_clkdel();
    v2_trace_step("S08_VID_CLK", clkdel_ok, v2_rd(V2_REG_STATUS));
    if (!clkdel_ok) {
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }

    /* S09_FRECTFILL: Clear rendering regs cleanly, then clear 4 MB FBI DRAM via 2D fast fill */
    v2_init_rendering_registers();
    v2_idle_fbi_nonop(200000u);
    v2_wr(V2_REG_BLTCOLOR, 0u);
    v2_wr(V2_REG_BLTDSTXY, 0u);
    v2_wr(V2_REG_BLTSIZE, (1023u << 16) | 511u);
    v2_wr(V2_REG_BLTCMD, SSTG_FRECTFILL | SSTG_GO);
    uint32_t clr_ok = v2_idle_direct(200000u);
    v2_wr(V2_REG_NOPCMD, 3u);
    v2_trace_step("S09_FRECTFILL", clr_ok, v2_rd(V2_REG_STATUS));
    if (!clr_ok) {
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }

    /* S10_GAMMA: Load linear gamma LUT while video timing is running & drain pending swaps */
    v2_load_linear_gamma();
    uint32_t pend = (v2_rd(V2_REG_STATUS) & SST_SWAPBUFPENDING_MASK) >> SST_SWAPBUFPENDING_SHIFT;
    if (pend > 0u) {
        uint32_t sw_s = v2_rd(V2_REG_FBIINIT2);
        v2_wr(V2_REG_FBIINIT2, (sw_s & ~SST_SWAP_ALGORITHM_MASK) | (2u << 9));
        v2_idle_direct(200000u);
        v2_wr(V2_REG_FBIINIT2, sw_s);
    }
    v2_trace_step("S10_GAMMA", pend, v2_rd(V2_REG_STATUS));

    /* S11_CMDFIFO: Enable CMDFIFO ring transport BEFORE switching VGA pass-through */
    if (!v2_cmdfifo_enable()) {
        v2_trace_step("S11_CMDFIFO_FAIL", v2_rd(V2_REG_STATUS), v2_rd(V2_REG_FBIINIT7));
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }
    v2_trace_step("S11_CMDFIFO", g_v2.fifo_offset, g_v2.fifo_size);

    /* Reset texture cache & stats */
    hx_d3d_memset(g_v2.tex_cache, 0u, sizeof(g_v2.tex_cache));
    g_v2.tex_alloc[0] = 0x00040000u; /* Leave headroom for virtual LOD 0 underflow */
    g_v2.tex_alloc[1] = 0x00040000u;
    g_v2.tex_gen      = 1u;
    g_v2.swaps        = 0u;
    g_v2.state_dirty  = 1u;
    g_v2.faulted      = 0u;
    g_v2.last_tex_en  = 0u;
    g_v2.hw_active    = 1u;

    /* S12_FIFO_NOP: Prove CMDFIFO executes NOP cleanly with 0 holes BEFORE taking over monitor */
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_NOPCMD, 3u);
    uint32_t fifo_ok = v2_fifo_idle(200000u);
    uint32_t holes   = v2_rd(V2_REG_CMDFIFO_HOLES);
    uint32_t depth   = v2_rd(V2_REG_CMDFIFO_DEPTH);
    uint32_t rptr    = v2_rd(V2_REG_CMDFIFO_READPTR);
    v2_trace_step("S12_FIFO_NOP", (fifo_ok << 16) | (holes & 0xFFFFu), (depth << 16) | (rptr & 0xFFFFu));
    if (!fifo_ok || holes != 0u) {
        v2_trace_step("S12_FIFO_FAIL", v2_rd(V2_REG_STATUS), rptr);
        v2_hw_shutdown();
        v2_trace_close();
        return HX_D3DERR_INITFAILED;
    }

    /* S13_VGAPASS: ONLY switch monitor to Voodoo2 after CMDFIFO self-test PASSES */
    uint32_t novga = v2_parse_env_u32("HX_V2_NOVGA", 0u);
    if (novga == 0u) {
        v2_wr(V2_REG_FBIINIT0, v2_rd(V2_REG_FBIINIT0) | SST_EN_VGA_PASSTHRU);
        v2_wr(V2_REG_FBIINIT1, v2_rd(V2_REG_FBIINIT1) & ~SST_VIDEO_BLANK_EN);
        g_v2.vga_active = 1u;
    }
    v2_trace_step("S13_VGAPASS", g_v2.vga_active, v2_rd(V2_REG_FBIINIT0));

    /* S14_OK */
    if (g_hx_d3d7_bridge.set_flip_hook) {
        g_hx_d3d7_bridge.set_flip_hook(v2_flip_hook);
    }
    v2_trace_step("S14_OK", v2_rd(V2_REG_STATUS), g_v2.grx_clk_mhz);
    v2_trace_close();
    return HX_D3D_OK;
}

/* ============================================================================
 * Texture Conversion & Dual-TMU Cache Upload
 * ============================================================================ */
static uint32_t v2_log2_pow2(uint32_t v) {
    uint32_t l = 0u;
    while ((1u << l) < v && l < 8u) l++;
    return l;
}

static uint32_t v2_nearest_pow2_clamped(uint32_t v) {
    if (v >= 256u) return 256u;
    uint32_t p = 1u;
    while (p < v && p < 256u) p <<= 1;
    return p;
}

static const uint32_t g_v2_lod_sizes[4][9] = {
    { 0x10000u, 0x04000u, 0x01000u, 0x00400u, 0x00100u, 0x00040u, 0x00010u, 0x00004u, 0x00004u }, /* 1:1 */
    { 0x08000u, 0x02000u, 0x00800u, 0x00200u, 0x00080u, 0x00020u, 0x00008u, 0x00004u, 0x00004u }, /* 2:1 */
    { 0x04000u, 0x01000u, 0x00400u, 0x00100u, 0x00040u, 0x00010u, 0x00008u, 0x00004u, 0x00004u }, /* 4:1 */
    { 0x02000u, 0x00800u, 0x00200u, 0x00080u, 0x00020u, 0x00010u, 0x00008u, 0x00004u, 0x00004u }  /* 8:1 */
};

static uint32_t v2_tex_lod0_offset(uint32_t aspect_idx, uint32_t large_lod) {
    uint32_t sum = 0u;
    for (uint32_t l = 0u; l < large_lod; l++) sum += g_v2_lod_sizes[aspect_idx][l];
    return sum << 1; /* 16-bit texels = 2 B */
}

static uint32_t v2_tex_lod_bytes(uint32_t aspect_idx, uint32_t lod) {
    return g_v2_lod_sizes[aspect_idx][lod] << 1;
}

static uint16_t v2_convert_mip_texel(const HX_D3D7_TEX_VIEW *tv,
                                     const HX_D3D7_MIP_LEVEL *ml,
                                     uint32_t sx, uint32_t sy, uint32_t tmu_fmt) {
    uint32_t a = 255u, r = 0u, g = 0u, b = 0u;
    if (ml->s3tc_argb) {
        uint32_t p = ml->s3tc_argb[sy * ml->width + sx];
        a = (p >> 24) & 0xFFu;
        r = (p >> 16) & 0xFFu;
        g = (p >>  8) & 0xFFu;
        b =  p        & 0xFFu;
    } else {
        const uint8_t *row = ml->bits + (int32_t)sy * ml->pitch;
        if (tv->bpp == 16u) {
            uint16_t p = ((const uint16_t *)row)[sx];
            if (tv->amask == 0xF000u) {
                a = ((p >> 12) & 0xFu) * 17u;
                r = ((p >> 8)  & 0xFu) * 17u;
                g = ((p >> 4)  & 0xFu) * 17u;
                b = (p & 0xFu) * 17u;
            } else if (tv->amask == 0x8000u) {
                a = (p & 0x8000u) ? 255u : 0u;
                r = ((p >> 10) & 0x1Fu) * 255u / 31u;
                g = ((p >> 5)  & 0x1Fu) * 255u / 31u;
                b = (p & 0x1Fu) * 255u / 31u;
            } else if (tv->gmask == 0x03E0u) {
                r = ((p >> 10) & 0x1Fu) * 255u / 31u;
                g = ((p >> 5)  & 0x1Fu) * 255u / 31u;
                b = (p & 0x1Fu) * 255u / 31u;
            } else {
                return p; /* Native RGB565 fast path */
            }
        } else if (tv->bpp == 32u) {
            uint32_t p = ((const uint32_t *)row)[sx];
            a = tv->amask ? ((p >> 24) & 0xFFu) : 255u;
            r = (p >> 16) & 0xFFu;
            g = (p >> 8)  & 0xFFu;
            b = p & 0xFFu;
        }
    }

    if (tmu_fmt == SST_TFMT_ARGB4444) {
        return (uint16_t)(((a >> 4) << 12) | ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
    }
    if (tmu_fmt == SST_TFMT_ARGB1555) {
        return (uint16_t)(((a >= 128u) ? 0x8000u : 0u) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    }
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static const V2_TEX_SLOT *v2_bind_texture(uint32_t tmu, const HX_D3D7_TEX_VIEW *tv) {
    if (!tv || !tv->locked || !tv->bits || tv->width == 0u || tv->height == 0u) return HX_NULL;
    uint32_t mip_cnt = (tv->mip_count > 0u) ? tv->mip_count : 1u;

    V2_TEX_SLOT *cache = g_v2.tex_cache[tmu];
    for (uint32_t i = 0u; i < V2_TEX_CACHE_SLOTS; i++) {
        if (cache[i].surf == tv->surf && cache[i].src_bits == tv->bits &&
            cache[i].fourcc == tv->fourcc && cache[i].mip_count == mip_cnt) {
            cache[i].last_use = g_v2.tex_gen++;
            return &cache[i];
        }
    }

    /* Choose cache slot (LRU) */
    uint32_t slot_idx = 0u, min_use = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < V2_TEX_CACHE_SLOTS; i++) {
        if (!cache[i].surf) { slot_idx = i; break; }
        if (cache[i].last_use < min_use) { min_use = cache[i].last_use; slot_idx = i; }
    }

    /* Skip oversized mip levels (>256) when a mip chain is present */
    uint32_t base_mip = 0u;
    while (base_mip + 1u < mip_cnt &&
           (tv->mips[base_mip].width > 256u || tv->mips[base_mip].height > 256u)) {
        base_mip++;
    }
    const HX_D3D7_MIP_LEVEL *bm = &tv->mips[base_mip];

    uint32_t hw_w = v2_nearest_pow2_clamped(bm->width);
    uint32_t hw_h = v2_nearest_pow2_clamped(bm->height);
    if (hw_w > hw_h * 8u) hw_h = hw_w >> 3;
    if (hw_h > hw_w * 8u) hw_w = hw_h >> 3;

    uint32_t lw = v2_log2_pow2(hw_w);
    uint32_t lh = v2_log2_pow2(hw_h);
    uint32_t lmax = (lw > lh) ? lw : lh;
    uint32_t large_lod = 8u - lmax;
    uint32_t aspect_idx = (lw >= lh) ? (lw - lh) : (lh - lw);
    uint32_t aspect_bits = (aspect_idx << SST_LOD_ASPECT_SHIFT) | ((lw > lh) ? SST_LOD_S_IS_WIDER : 0u);

    uint32_t avail_mips = mip_cnt - base_mip;
    uint32_t small_lod = large_lod + avail_mips - 1u;
    if (small_lod > 8u) small_lod = 8u;

    uint32_t tmu_fmt = SST_TFMT_RGB565;
    if (tv->fourcc == HX_FOURCC_DXT1) {
        tmu_fmt = SST_TFMT_ARGB1555;
    } else if (tv->fourcc == HX_FOURCC_DXT3 || tv->fourcc == HX_FOURCC_DXT5) {
        tmu_fmt = SST_TFMT_ARGB4444;
    } else if (tv->bpp == 16u && tv->amask == 0xF000u) {
        tmu_fmt = SST_TFMT_ARGB4444;
    } else if (tv->bpp == 16u && tv->amask == 0x8000u) {
        tmu_fmt = SST_TFMT_ARGB1555;
    } else if (tv->bpp == 32u && tv->amask != 0u) {
        tmu_fmt = SST_TFMT_ARGB4444;
    }

    uint32_t byte_sz = 0u;
    for (uint32_t lod = large_lod; lod <= small_lod; lod++) {
        byte_sz += v2_tex_lod_bytes(aspect_idx, lod);
    }
    byte_sz = (byte_sz + 7u) & ~7u;
    if (byte_sz < 8u) byte_sz = 8u;

    uint32_t lod0_off = v2_tex_lod0_offset(aspect_idx, large_lod);
    uint32_t addr = (g_v2.tex_alloc[tmu] + 7u) & ~7u;

    /* Respect Voodoo2 4 MB 2-bank boundary & avoid virtual LOD 0 underflow */
    if (addr < V2_TMU_BANK_SIZE && (addr + byte_sz) > V2_TMU_BANK_SIZE) {
        addr = V2_TMU_BANK_SIZE + lod0_off;
    }
    if (addr < V2_TMU_BANK_SIZE && addr < lod0_off) {
        addr = lod0_off;
    } else if (addr >= V2_TMU_BANK_SIZE && (addr - V2_TMU_BANK_SIZE) < lod0_off) {
        addr = V2_TMU_BANK_SIZE + lod0_off;
    }
    if (addr + byte_sz > V2_TMU_TOTAL_MEM) {
        hx_d3d_memset(g_v2.tex_cache[tmu], 0u, sizeof(g_v2.tex_cache[tmu]));
        addr = lod0_off;
        if (addr + byte_sz > V2_TMU_TOTAL_MEM) return HX_NULL;
    }
    g_v2.tex_alloc[tmu] = addr + byte_sz;

    uint32_t chip_id   = (tmu == 0u) ? V2_CHIP_TMU0 : V2_CHIP_TMU1;
    uint32_t base_addr = (addr - lod0_off) >> 3;
    uint32_t tlod_dl   = ((large_lod << 2) << 0) | ((small_lod << 2) << 6) | aspect_bits;

    v2_pkt1_reg(chip_id, V2_REG_TEXTUREMODE, tmu_fmt);
    v2_pkt1_reg(chip_id, V2_REG_TLOD, tlod_dl);
    v2_pkt1_reg(chip_id, V2_REG_TEXBASEADDR, base_addr);

    for (uint32_t k = 0u; k <= (small_lod - large_lod); k++) {
        uint32_t lod = large_lod + k;
        uint32_t lw_k = hw_w >> k; if (lw_k < 1u) lw_k = 1u;
        uint32_t lh_k = hw_h >> k; if (lh_k < 1u) lh_k = 1u;
        uint32_t row_stride_u16 = (lw_k + 1u) & ~1u;
        const HX_D3D7_MIP_LEVEL *ml = &tv->mips[base_mip + k];
        if (!ml->bits && !ml->s3tc_argb) continue;

        for (uint32_t y = 0u; y < lh_k; y++) {
            uint32_t sy = (y * ml->height) / lh_k;
            uint16_t *dst_row = g_v2_tex_tmp + y * row_stride_u16;
            for (uint32_t x = 0u; x < lw_k; x++) {
                uint32_t sx = (x * ml->width) / lw_k;
                dst_row[x] = v2_convert_mip_texel(tv, ml, sx, sy, tmu_fmt);
            }
            if (lw_k == 1u) {
                dst_row[1] = dst_row[0];
            }
        }

        uint32_t nwords = row_stride_u16 >> 1;
        if (nwords < 1u) nwords = 1u;
        for (uint32_t row = 0u; row < lh_k; row++) {
            uint32_t tex_off = (tmu << 21) | (lod << 17) | (row << 9);
            const uint32_t *src = (const uint32_t *)(g_v2_tex_tmp + row * row_stride_u16);
            v2_pkt5_tex(tex_off, nwords, src);
        }
    }

    V2_TEX_SLOT *sl = &cache[slot_idx];
    sl->surf          = tv->surf;
    sl->src_bits      = tv->bits;
    sl->fourcc        = tv->fourcc;
    sl->mip_count     = mip_cnt;
    sl->tmu_addr      = addr;
    sl->tex_base_addr = base_addr;
    sl->tmu_fmt       = tmu_fmt;
    sl->aspect_bits   = aspect_bits;
    sl->lod_bits      = ((large_lod << 2) << 0) | ((small_lod << 2) << 6) | aspect_bits;
    sl->large_lod     = large_lod;
    sl->small_lod     = small_lod;
    sl->hw_w          = hw_w;
    sl->hw_h          = hw_h;
    sl->s_scale       = (hw_w >= hw_h) ? 256.0f : (256.0f * (float)hw_w / (float)hw_h);
    sl->t_scale       = (hw_h >= hw_w) ? 256.0f : (256.0f * (float)hw_h / (float)hw_w);
    sl->last_use      = g_v2.tex_gen++;
    return sl;
}

/* ============================================================================
 * DX7 State -> Voodoo2 Register Translation
 * ============================================================================ */
static uint32_t v2_map_blend(uint32_t d3d_b) {
    switch (d3d_b) {
        case HX_D3DBLEND_ZERO:         return SST_A_ZERO;
        case HX_D3DBLEND_ONE:          return SST_A_ONE;
        case HX_D3DBLEND_SRCALPHA:     return SST_A_SRCALPHA;
        case HX_D3DBLEND_INVSRCALPHA:  return SST_AOM_SRCALPHA;
        case HX_D3DBLEND_DESTALPHA:    return SST_A_DSTALPHA;
        case HX_D3DBLEND_INVDESTALPHA: return SST_AOM_DSTALPHA;
        case HX_D3DBLEND_SRCCOLOR:
        case HX_D3DBLEND_DESTCOLOR:    return SST_A_COLOR;
        case HX_D3DBLEND_INVSRCCOLOR:
        case HX_D3DBLEND_INVDESTCOLOR: return SST_AOM_COLOR;
        default:                       return SST_A_ONE;
    }
}

static uint32_t v2_addr_bits(uint32_t u_addr, uint32_t v_addr, uint32_t *out_tlod_extra) {
    uint32_t m = 0u, le = 0u;
    if (u_addr == HX_D3DTADDRESS_CLAMP)  m |= SST_TCLAMPS;
    if (v_addr == HX_D3DTADDRESS_CLAMP)  m |= SST_TCLAMPT;
    if (u_addr == HX_D3DTADDRESS_MIRROR) le |= SST_TMIRRORS;
    if (v_addr == HX_D3DTADDRESS_MIRROR) le |= SST_TMIRRORT;
    *out_tlod_extra = le;
    return m;
}

static uint32_t v2_filter_bits(const HX_D3D7_DEVICE *dev, uint32_t stage, const V2_TEX_SLOT *ts) {
    uint32_t f = 0u;
    if (dev->tss[stage][HX_D3DTSS_MINFILTER] == HX_D3DTFN_LINEAR) f |= SST_TMINFILTER;
    if (dev->tss[stage][HX_D3DTSS_MAGFILTER] == HX_D3DTFG_LINEAR) f |= SST_TMAGFILTER;
    if (dev->tss[stage][HX_D3DTSS_MIPFILTER] == HX_D3DTFP_LINEAR &&
        ts && ts->small_lod > ts->large_lod) {
        f |= SST_TLODDITHER;
    }
    return f;
}

static uint32_t v2_build_tlod(const HX_D3D7_DEVICE *dev, uint32_t stage,
                              const V2_TEX_SLOT *ts, uint32_t le) {
    uint32_t mip_f   = dev->tss[stage][HX_D3DTSS_MIPFILTER];
    uint32_t max_mip = dev->tss[stage][HX_D3DTSS_MAXMIPLEVEL];
    uint32_t lod_min = ts->large_lod + max_mip;
    if (lod_min > ts->small_lod) lod_min = ts->small_lod;
    uint32_t lod_max = (mip_f == HX_D3DTFP_NONE) ? lod_min : ts->small_lod;
    float bias_f = hx_d3d_u32_to_f(dev->tss[stage][HX_D3DTSS_MIPMAPLODBIAS]);
    int32_t lb = (int32_t)(bias_f * 4.0f);
    lb = hx_d3d_clampi(lb, -32, 31);
    return ((lod_min << 2) << 0) | ((lod_max << 2) << 6) |
           (((uint32_t)lb & 0x3Fu) << SST_LODBIAS_SHIFT) |
           ts->aspect_bits | le;
}

HX_NO_SSE static void v2_flush_state(HX_D3D7_DEVICE *dev) {
    uint32_t op0 = dev->tss[0][HX_D3DTSS_COLOROP];
    uint32_t op1 = dev->tss[1][HX_D3DTSS_COLOROP];
    uint32_t s0_on = (op0 != HX_D3DTOP_DISABLE && dev->tex_view[0].locked && dev->tex_view[0].bits) ? 1u : 0u;
    uint32_t s1_on = (s0_on && op1 != HX_D3DTOP_DISABLE && dev->tex_view[1].locked && dev->tex_view[1].bits) ? 1u : 0u;

    const V2_TEX_SLOT *ts0 = s0_on ? v2_bind_texture(0u, &dev->tex_view[0]) : HX_NULL;
    const V2_TEX_SLOT *ts1 = s1_on ? v2_bind_texture(1u, &dev->tex_view[1]) : HX_NULL;
    if (!ts0) { s0_on = 0u; s1_on = 0u; ts1 = HX_NULL; }
    if (!ts1) s1_on = 0u;

    g_v2.stage_active[0] = s0_on;
    g_v2.stage_active[1] = s1_on;
    g_v2.cur_s_scale[0]  = ts0 ? ts0->s_scale : 256.0f;
    g_v2.cur_t_scale[0]  = ts0 ? ts0->t_scale : 256.0f;
    g_v2.cur_s_scale[1]  = ts1 ? ts1->s_scale : 256.0f;
    g_v2.cur_t_scale[1]  = ts1 ? ts1->t_scale : 256.0f;

    /* Viewport scissor clip */
    uint32_t cx0 = dev->vp.dwX;
    uint32_t cy0 = dev->vp.dwY;
    uint32_t cx1 = cx0 + dev->vp.dwWidth;
    uint32_t cy1 = cy0 + dev->vp.dwHeight;
    if (cx1 > g_v2.width)  cx1 = g_v2.width;
    if (cy1 > g_v2.height) cy1 = g_v2.height;
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CLIP_LR, (cx0 << 16) | cx1);
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CLIP_BT, (cy0 << 16) | cy1);

    /* fbzMode (Z-buffer, write mask, dithering) */
    uint32_t fbz = SST_ENRECTCLIP | SST_RGBWRMASK | SST_DRAWBUFFER_BACK | SST_ENDITHER;
    uint32_t z_en = dev->rs[HX_D3DRS_ZENABLE] ? 1u : 0u;
    g_v2.z_enable = z_en;
    if (z_en) {
        uint32_t zf = dev->rs[HX_D3DRS_ZFUNC];
        if (zf < 1u || zf > 8u) zf = HX_D3DCMP_LESSEQUAL;
        fbz |= SST_ENDEPTHBUFFER | ((zf - 1u) << SST_ZFUNC_SHIFT);
        if (dev->rs[HX_D3DRS_ZWRITEENABLE]) fbz |= SST_ZAWRMASK;
    }
    if (dev->rs[HX_D3DRS_COLORKEYENABLE] && ts0 && dev->tex_view[0].ck_enable) {
        fbz |= SST_ENCHROMAKEY;
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CHROMAKEY, dev->tex_view[0].ck_low & 0xFFFFFFu);
    }
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FBZMODE, fbz);

    /* alphaMode */
    uint32_t am = 0u;
    if (dev->rs[HX_D3DRS_ALPHATESTENABLE]) {
        uint32_t af = dev->rs[HX_D3DRS_ALPHAFUNC];
        if (af < 1u || af > 8u) af = HX_D3DCMP_ALWAYS;
        am |= SST_ENALPHAFUNC | ((af - 1u) << SST_ALPHAFUNC_SHIFT) | ((dev->rs[HX_D3DRS_ALPHAREF] & 0xFFu) << SST_ALPHAREF_SHIFT);
    }
    if (dev->rs[HX_D3DRS_ALPHABLENDENABLE]) {
        uint32_t sf = v2_map_blend(dev->rs[HX_D3DRS_SRCBLEND]);
        uint32_t df = v2_map_blend(dev->rs[HX_D3DRS_DESTBLEND]);
        am |= SST_ENALPHABLEND | (sf << SST_RGBSRCFACT_SHIFT) | (df << SST_RGBDSTFACT_SHIFT) |
              (sf << SST_ASRCFACT_SHIFT) | (df << SST_ADSTFACT_SHIFT);
    }
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_ALPHAMODE, am);

    /* fogMode: SST_FOG_ALPHA uses iterated vertex alpha (0=clear, 255=full fog),
     * so enable HW fog only when alpha blending and alpha test are disabled. */
    uint32_t hw_fog = (dev->rs[HX_D3DRS_FOGENABLE] &&
                       !dev->rs[HX_D3DRS_ALPHABLENDENABLE] &&
                       !dev->rs[HX_D3DRS_ALPHATESTENABLE]) ? 1u : 0u;
    g_v2.hw_fog  = hw_fog;
    g_v2.spec_en = dev->rs[HX_D3DRS_SPECULARENABLE] ? 1u : 0u;
    if (hw_fog) {
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FOGCOLOR, dev->rs[HX_D3DRS_FOGCOLOR] & 0xFFFFFFu);
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FOGMODE, SST_ENFOGGING | SST_FOG_ALPHA);
    } else {
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FOGMODE, 0u);
    }

    /* Dual-TMU color/alpha combiner */
    uint32_t fcp = SST_PARMADJUST | SST_RGBAZ_CLAMP;
    if (!s0_on) {
        fcp |= SST_RGBSEL_RGBA | SST_ASEL_RGBA | SST_CC_PASS | SST_CCA_PASS;
    } else {
        /* TMU1 (stage 1 upstream) */
        if (s1_on) {
            uint32_t le1 = 0u;
            uint32_t tm1 = SST_TPERSP_ST | ts1->tmu_fmt | v2_filter_bits(dev, 1u, ts1) |
                           v2_addr_bits(dev->tss[1][HX_D3DTSS_ADDRESSU], dev->tss[1][HX_D3DTSS_ADDRESSV], &le1) |
                           SST_TC_REPLACE | SST_TCA_REPLACE;
            v2_pkt1_reg(V2_CHIP_TMU1, V2_REG_TEXTUREMODE, tm1);
            v2_pkt1_reg(V2_CHIP_TMU1, V2_REG_TLOD, v2_build_tlod(dev, 1u, ts1, le1));
            v2_pkt1_reg(V2_CHIP_TMU1, V2_REG_TEXBASEADDR, ts1->tex_base_addr);
        } else {
            v2_pkt1_reg(V2_CHIP_TMU1, V2_REG_TEXTUREMODE, SST_TC_PASS | SST_TCA_PASS);
        }

        /* TMU0 (stage 0 local, optionally combining with TMU1 upstream) */
        uint32_t tc0 = SST_TC_REPLACE, tca0 = SST_TCA_REPLACE;
        if (s1_on) {
            if (op1 == HX_D3DTOP_MODULATE || op1 == HX_D3DTOP_MODULATE2X) tc0 = SST_TC_MULT;
            else if (op1 == HX_D3DTOP_ADD || op1 == HX_D3DTOP_ADDSIGNED)  tc0 = SST_TC_ADD;
            else if (op1 == HX_D3DTOP_SELECTARG1)                         tc0 = SST_TC_PASS;
            uint32_t aop1 = dev->tss[1][HX_D3DTSS_ALPHAOP];
            if (aop1 == HX_D3DTOP_MODULATE)     tca0 = SST_TCA_MULT;
            else if (aop1 == HX_D3DTOP_ADD)     tca0 = SST_TCA_ADD;
            else if (aop1 == HX_D3DTOP_DISABLE) tca0 = SST_TCA_REPLACE;
        }
        uint32_t le0 = 0u;
        uint32_t tm0 = SST_TPERSP_ST | ts0->tmu_fmt | v2_filter_bits(dev, 0u, ts0) |
                       v2_addr_bits(dev->tss[0][HX_D3DTSS_ADDRESSU], dev->tss[0][HX_D3DTSS_ADDRESSV], &le0) |
                       tc0 | tca0;
        v2_pkt1_reg(V2_CHIP_TMU0, V2_REG_TEXTUREMODE, tm0);
        v2_pkt1_reg(V2_CHIP_TMU0, V2_REG_TLOD, v2_build_tlod(dev, 0u, ts0, le0));
        v2_pkt1_reg(V2_CHIP_TMU0, V2_REG_TEXBASEADDR, ts0->tex_base_addr);

        /* FBI combine with iterated diffuse RGBA */
        uint32_t cc = SST_CC_MULT;
        if (op0 == HX_D3DTOP_SELECTARG1 && dev->tss[0][HX_D3DTSS_COLORARG1] == HX_D3DTA_TEXTURE) cc = SST_CC_PASS;
        else if (op0 == HX_D3DTOP_ADD || op0 == HX_D3DTOP_ADDSIGNED)                            cc = SST_CC_ADD;
        uint32_t aop0 = dev->tss[0][HX_D3DTSS_ALPHAOP];
        uint32_t cca = SST_CCA_PASS;
        if (aop0 == HX_D3DTOP_MODULATE) cca = SST_CCA_MULT;
        else if (aop0 == HX_D3DTOP_SELECTARG2 && dev->tss[0][HX_D3DTSS_ALPHAARG2] == HX_D3DTA_DIFFUSE) cca = SST_CCA_REPLACE;
        fcp |= SST_ENTEXTUREMAP | SST_RGBSEL_TMUOUT | SST_ASEL_TMUOUT | cc | cca;
    }
    if (s0_on != g_v2.last_tex_en) {
        /* Per Glide3x gglide.c:520: emit nopCMD when toggling SST_ENTEXTUREMAP */
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_NOPCMD, 0u);
        g_v2.last_tex_en = s0_on;
    }
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FBZCOLORPATH, fcp);

    /* Compute Packet 3 parameter mask & vertex dword size */
    uint32_t pmask = SST_SETUP_RGB | SST_SETUP_A;
    uint32_t vsz = 3u; /* sx, sy, packed sARGB */
    if (z_en)  { pmask |= SST_SETUP_Z; vsz += 1u; }
    if (s0_on) { pmask |= SST_SETUP_W0 | SST_SETUP_ST0; vsz += 3u; }
    if (s1_on) { pmask |= SST_SETUP_W1 | SST_SETUP_ST1; vsz += 3u; }
    g_v2.cur_pmask = pmask;
    g_v2.cur_vsize_dwords = vsz;
    g_v2.state_dirty = 0u;
}

/* ============================================================================
 * Backend Operations (CMDFIFO Packet Type 3 HW Triangle Setup)
 * ============================================================================ */
static inline uint32_t v2_f32_clamp_bits(float v) {
    union { float f; uint32_t u; } x;
    x.f = v;
    /* CVG TSU subtractor workaround: clamp tiny subnormals (exp < 0x20) to 0 */
    if (((x.u & 0x7F800000u) >> 23) < 0x20u) return 0u;
    return x.u;
}

static inline uint32_t v2_pack_sargb(const HX_D3D7_SVERT *v) {
    float r = v->r;
    float g = v->g;
    float b = v->b;
    if (g_v2.spec_en) {
        r += v->sr;
        g += v->sg;
        b += v->sb;
    }
    float a = g_v2.hw_fog ? (1.0f - hx_d3d_clampf(v->fog, 0.0f, 1.0f)) : v->a;
    return hx_d3d_pack_argb(a, r, g, b);
}

static uint32_t HX_STDCALL v2_init_op(HX_D3D7_DEVICE *dev) {
    return v2_hw_init(dev->rt.width, dev->rt.height);
}

static uint32_t HX_STDCALL v2_begin_scene(HX_D3D7_DEVICE *dev) {
    (void)dev;
    g_v2.state_dirty = 1u;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL v2_end_scene(HX_D3D7_DEVICE *dev) {
    (void)dev;
    return HX_D3D_OK;
}

static uint32_t HX_STDCALL v2_clear(HX_D3D7_DEVICE *dev, uint32_t count, const HX_D3DRECT *rects,
                                    uint32_t flags, HX_D3DCOLOR color, float z, uint32_t stencil) {
    (void)stencil;
    uint32_t x0 = dev->vp.dwX, y0 = dev->vp.dwY;
    uint32_t x1 = x0 + dev->vp.dwWidth, y1 = y0 + dev->vp.dwHeight;
    if (x1 > g_v2.width)  x1 = g_v2.width;
    if (y1 > g_v2.height) y1 = g_v2.height;

    uint32_t fbz = SST_ENRECTCLIP | SST_DRAWBUFFER_BACK;
    if (flags & HX_D3DCLEAR_TARGET) {
        fbz |= SST_RGBWRMASK;
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_C1, color & 0xFFFFFFu);
    }
    if (flags & HX_D3DCLEAR_ZBUFFER) {
        uint32_t z16 = (uint32_t)(hx_d3d_clampf(z, 0.0f, 1.0f) * 65535.0f + 0.5f);
        fbz |= SST_ENDEPTHBUFFER | SST_ZAWRMASK;
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_ZACOLOR, z16 & 0xFFFFu);
    }
    v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FBZMODE, fbz);

    if (count > 0u && rects) {
        for (uint32_t i = 0u; i < count; i++) {
            uint32_t rx0 = (rects[i].x1 < 0) ? 0u : (uint32_t)rects[i].x1;
            uint32_t ry0 = (rects[i].y1 < 0) ? 0u : (uint32_t)rects[i].y1;
            uint32_t rx1 = (rects[i].x2 > (int32_t)g_v2.width)  ? g_v2.width  : (uint32_t)rects[i].x2;
            uint32_t ry1 = (rects[i].y2 > (int32_t)g_v2.height) ? g_v2.height : (uint32_t)rects[i].y2;
            v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CLIP_LR, (rx0 << 16) | rx1);
            v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CLIP_BT, (ry0 << 16) | ry1);
            v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FASTFILLCMD, 1u);
        }
    } else {
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CLIP_LR, (x0 << 16) | x1);
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_CLIP_BT, (y0 << 16) | y1);
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_FASTFILLCMD, 1u);
    }
    g_v2.state_dirty = 1u;
    return HX_D3D_OK;
}

static void HX_STDCALL v2_draw_tri(HX_D3D7_DEVICE *dev,
                                   const HX_D3D7_SVERT *v0,
                                   const HX_D3D7_SVERT *v1,
                                   const HX_D3D7_SVERT *v2) {
    if (!g_v2.hw_active || !g_v2.cmdfifo_en || g_v2.faulted) return;
    if (g_v2.state_dirty || dev->tex_dirty) v2_flush_state(dev);
    if (g_v2.faulted) return;

    uint32_t vsz = g_v2.cur_vsize_dwords;
    uint32_t nwords = 1u + 3u * vsz;
    v2_fifo_ensure(nwords);
    if (g_v2.faulted) return;

    volatile uint32_t *p = g_v2.fifo_ptr;
    uint32_t hdr = SSTCP_PKT3 | SSTCP_PKT3_BDDBDD | (3u << 6) |
                   (g_v2.cur_pmask << 10) | SSTCP_PKT3_PACKEDCOLOR;
    *p++ = hdr;

    const HX_D3D7_SVERT *vs[3] = { v0, v1, v2 };
    for (uint32_t i = 0u; i < 3u; i++) {
        const HX_D3D7_SVERT *v = vs[i];
        *p++ = v2_f32_clamp_bits(v->sx);
        *p++ = v2_f32_clamp_bits(v->sy);
        *p++ = v2_pack_sargb(v);
        if (g_v2.z_enable) {
            *p++ = v2_f32_clamp_bits(hx_d3d_clampf(v->sz, 0.0f, 1.0f) * 65535.0f);
        }
        if (g_v2.stage_active[0]) {
            float oow = v->rhw;
            *p++ = v2_f32_clamp_bits(oow);
            *p++ = v2_f32_clamp_bits(v->u0 * g_v2.cur_s_scale[0] * oow);
            *p++ = v2_f32_clamp_bits(v->v0 * g_v2.cur_t_scale[0] * oow);
        }
        if (g_v2.stage_active[1]) {
            float oow = v->rhw;
            *p++ = v2_f32_clamp_bits(oow);
            *p++ = v2_f32_clamp_bits(v->u1 * g_v2.cur_s_scale[1] * oow);
            *p++ = v2_f32_clamp_bits(v->v1 * g_v2.cur_t_scale[1] * oow);
        }
    }
    v2_fifo_commit(nwords);
    dev->stats.tris_drawn++;
}

static void HX_STDCALL v2_draw_line(HX_D3D7_DEVICE *dev,
                                    const HX_D3D7_SVERT *v0,
                                    const HX_D3D7_SVERT *v1) {
    float dx = v1->sx - v0->sx, dy = v1->sy - v0->sy;
    float ox = (hx_d3d_fabsf(dy) > hx_d3d_fabsf(dx)) ? 0.5f : 0.0f;
    float oy = (ox == 0.0f) ? 0.5f : 0.0f;
    HX_D3D7_SVERT a = *v0, b = *v0, c = *v1, d = *v1;
    a.sx -= ox; a.sy -= oy; b.sx += ox; b.sy += oy;
    c.sx += ox; c.sy += oy; d.sx -= ox; d.sy -= oy;
    v2_draw_tri(dev, &a, &b, &c);
    v2_draw_tri(dev, &a, &c, &d);
}

static void HX_STDCALL v2_draw_point(HX_D3D7_DEVICE *dev, const HX_D3D7_SVERT *v0) {
    HX_D3D7_SVERT a = *v0, b = *v0, c = *v0, d = *v0;
    a.sx -= 0.5f; a.sy -= 0.5f;
    b.sx += 0.5f; b.sy -= 0.5f;
    c.sx += 0.5f; c.sy += 0.5f;
    d.sx -= 0.5f; d.sy += 0.5f;
    v2_draw_tri(dev, &a, &b, &c);
    v2_draw_tri(dev, &a, &c, &d);
}

static void HX_STDCALL v2_on_state_dirty(HX_D3D7_DEVICE *dev) {
    (void)dev;
    g_v2.state_dirty = 1u;
}

HX_NO_SSE static uint32_t HX_STDCALL v2_get_info(HX_D3D7_DEVICE *dev, uint32_t info_id,
                                                 void *buf, uint32_t size) {
    if (!buf) return HX_E_INVALIDARG;

    if (info_id == HX_D3D7_DEVINFOID_STATS && size == sizeof(HX_D3D7_STATS)) {
        v2_fifo_idle(200000u);
        dev->stats.backend_id      = HX_D3D7_BACKEND_VOODOO2;
        dev->stats.sse1_tnl_active = dev->use_sse1;
        dev->stats.vb_count        = dev->d3d7 ? dev->d3d7->vb_created : 0u;
        dev->stats.pixels_drawn    = v2_rd(V2_REG_PIXELS_OUT);
        dev->stats.pixels_zfail    = v2_rd(V2_REG_ZFUNC_FAIL);
        dev->stats.pixels_afail    = v2_rd(V2_REG_AFUNC_FAIL);
        hx_d3d_memcpy(buf, &dev->stats, sizeof(HX_D3D7_STATS));
        return HX_D3D_OK;
    }

    if (info_id == HX_D3D7_DEVINFOID_V2_HW && size == sizeof(HX_D3D7_V2_HWINFO)) {
        v2_fifo_idle(200000u);
        HX_D3D7_V2_HWINFO hi;
        hi.pci_bdf        = ((uint32_t)g_v2.bus << 16) | ((uint32_t)g_v2.dev << 8) | (uint32_t)g_v2.fn;
        hi.bar0_phys      = g_v2.bar0_phys;
        hi.grx_clk_mhz    = g_v2.grx_clk_mhz;
        hi.dac_type       = g_v2.dac_type;
        hi.width          = g_v2.width;
        hi.height         = g_v2.height;
        hi.cmdfifo_size   = g_v2.fifo_size;
        hi.cmdfifo_depth  = v2_rd(V2_REG_CMDFIFO_DEPTH);
        hi.cmdfifo_holes  = v2_rd(V2_REG_CMDFIFO_HOLES);
        hi.fbi_tris_out   = v2_rd(V2_REG_TRIANGLES_OUT);
        hi.fbi_pixels_in  = v2_rd(V2_REG_PIXELS_IN);
        hi.fbi_zfail      = v2_rd(V2_REG_ZFUNC_FAIL);
        hi.fbi_afail      = v2_rd(V2_REG_AFUNC_FAIL);
        hi.fbi_pixels_out = v2_rd(V2_REG_PIXELS_OUT);
        hi.vga_pass       = v2_rd(V2_REG_FBIINIT0) & 1u;
        hi.swaps          = g_v2.swaps;
        hx_d3d_memcpy(buf, &hi, sizeof(hi));
        return HX_D3D_OK;
    }

    if (info_id == HX_D3D7_DEVINFOID_V2_READBACK && size == sizeof(HX_D3D7_V2_READBACK)) {
        HX_D3D7_V2_READBACK *rb = (HX_D3D7_V2_READBACK *)buf;
        if (!rb->dst_rgb565 || rb->width == 0u || rb->height == 0u) return HX_E_INVALIDARG;
        uint32_t w = (rb->width  > g_v2.width)  ? g_v2.width  : rb->width;
        uint32_t h = (rb->height > g_v2.height) ? g_v2.height : rb->height;

        /* Per Glide3x glfb.c:488-546 & util.c:838:
         * program lfbMode via CMDFIFO and idle BEFORE clearing SST_EN_CMDFIFO_OFFSCREEN,
         * and issue ZERO register writes while locked. */
        v2_pkt1_reg(V2_CHIP_BROADCAST, V2_REG_LFBMODE, SST_LFB_565 | SST_LFB_LANES_ARGB |
                    (rb->src_buf ? SST_LFB_READBACK : SST_LFB_READFRONT));
        v2_fifo_idle(200000u);

        v2_wr(V2_REG_FBIINIT7, v2_rd(V2_REG_FBIINIT7) & ~SST_EN_CMDFIFO_OFFSCREEN);
        v2_delay_reads(3u);

        /* LFB fixed logical stride = 1024 px = 2048 B/row (32-bit reads, 2 px/dword) */
        for (uint32_t y = 0u; y < h; y++) {
            const volatile uint32_t *src = (const volatile uint32_t *)(g_v2.mmio + V2_LFB_OFFSET + y * 2048u);
            uint32_t *dst = (uint32_t *)(rb->dst_rgb565 + y * rb->width);
            uint32_t n32 = w >> 1;
            for (uint32_t x = 0u; x < n32; x++) {
                dst[x] = src[x];
            }
        }

        v2_wr(V2_REG_FBIINIT7, v2_rd(V2_REG_FBIINIT7) | SST_EN_CMDFIFO_OFFSCREEN);
        v2_delay_reads(3u);
        v2_fifo_idle(200000u);
        return HX_D3D_OK;
    }

    return HX_S_FALSE;
}

static void HX_STDCALL v2_destroy(HX_D3D7_DEVICE *dev) {
    (void)dev;
    v2_hw_shutdown();
}

/* ============================================================================
 * Public Entry Points
 * ============================================================================ */
uint32_t hx_d3d7_v2_is_present(void) {
    return v2_probe_pci();
}

void hx_d3d7_v2_fill_devdesc7(HX_D3DDEVICEDESC7 *d) {
    hx_d3d_memset(d, 0u, sizeof(*d));
    d->dwDevCaps = HX_D3DDEVCAPS_FLOATTLVERTEX |
                   HX_D3DDEVCAPS_EXECUTESYSTEMMEMORY |
                   HX_D3DDEVCAPS_TLVERTEXSYSTEMMEMORY |
                   HX_D3DDEVCAPS_TEXTURESYSTEMMEMORY |
                   HX_D3DDEVCAPS_TEXTUREVIDEOMEMORY |
                   HX_D3DDEVCAPS_DRAWPRIMTLVERTEX |
                   HX_D3DDEVCAPS_CANRENDERAFTERFLIP |
                   HX_D3DDEVCAPS_DRAWPRIMITIVES2 |
                   HX_D3DDEVCAPS_DRAWPRIMITIVES2EX |
                   HX_D3DDEVCAPS_HWRASTERIZATION;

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

    d->dwDeviceRenderBitDepth   = HX_DDBD_16;
    d->dwDeviceZBufferBitDepth  = HX_DDBD_16;
    d->dwMinTextureWidth        = 1u;
    d->dwMinTextureHeight       = 1u;
    d->dwMaxTextureWidth        = 256u;
    d->dwMaxTextureHeight       = 256u;
    d->dwMaxTextureRepeat       = 256u;
    d->dwMaxTextureAspectRatio  = 8u;
    d->dwMaxAnisotropy          = 1u;
    d->dwFVFCaps                = 2u;
    d->dwTextureOpCaps          = HX_D3DTEXOPCAPS_SELECTARG1 | HX_D3DTEXOPCAPS_SELECTARG2 |
                                  HX_D3DTEXOPCAPS_MODULATE | HX_D3DTEXOPCAPS_MODULATE2X |
                                  HX_D3DTEXOPCAPS_ADD | HX_D3DTEXOPCAPS_ADDSIGNED;
    d->wMaxTextureBlendStages   = 2u;
    d->wMaxSimultaneousTextures = 2u;
    d->dwMaxActiveLights        = HX_D3D7_MAX_LIGHTS;
    d->dvMaxVertexW             = 10000.0f;
    d->deviceGUID               = HX_IID_IDirect3DHALDevice;
    d->dwVertexProcessingCaps   = HX_D3DVTXPCAPS_MATERIALSOURCE7 |
                                  HX_D3DVTXPCAPS_DIRECTIONALLIGHTS |
                                  HX_D3DVTXPCAPS_POSITIONALLIGHTS |
                                  HX_D3DVTXPCAPS_LOCALVIEWER;
}

const HX_D3D7_BACKEND_OPS g_hx_d3d7_v2_backend = {
    HX_D3D7_BACKEND_VOODOO2,
    v2_init_op,
    v2_begin_scene,
    v2_end_scene,
    v2_clear,
    v2_draw_tri,
    v2_draw_line,
    v2_draw_point,
    v2_get_info,
    v2_on_state_dirty,
    v2_destroy
};
