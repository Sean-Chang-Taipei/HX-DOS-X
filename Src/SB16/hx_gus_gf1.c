#include "audio_hal.h"
#include "gus_midi.h"

/* GF1 port offsets relative to base (2X0) */
#define GF1_MIX_CTRL     0x000u
#define GF1_IRQ_STAT     0x006u
#define GF1_TIMER_CTRL   0x008u
#define GF1_TIMER_DATA   0x009u
#define GF1_IRQ_CTRL     0x00Bu
#define GF1_REG_CTRLS    0x00Fu
#define GF1_MIDI_CTRL    0x100u
#define GF1_MIDI_DATA    0x101u
#define GF1_PAGE         0x102u
#define GF1_REG_SELECT   0x103u
#define GF1_DATA_LOW     0x104u
#define GF1_DATA_HI      0x105u
#define GF1_MAX_CTRL     0x106u
#define GF1_DRAM         0x107u
#define GF1_BOARD_VER    0x506u

/* GF1 global registers */
#define GF1_GB_DMA_CTRL  0x41u
#define GF1_GB_DMA_ADDR  0x42u
#define GF1_GB_DRAM_LOW  0x43u
#define GF1_GB_DRAM_HIGH 0x44u
#define GF1_GB_TIM_CTRL  0x45u
#define GF1_GB_TIM1      0x46u
#define GF1_GB_TIM2      0x47u
#define GF1_GB_REC_CTRL  0x49u
#define GF1_GB_RESET     0x4Cu
#define GF1_GB_VOICES    0x0Eu
#define GF1_GB_IRQV      0x8Fu

/* GF1 voice registers */
#define GF1_VB_CTRL      0x00u
#define GF1_VB_FREQ      0x01u
#define GF1_VB_START_HI  0x02u
#define GF1_VB_START_LO  0x03u
#define GF1_VB_END_HI    0x04u
#define GF1_VB_END_LO    0x05u
#define GF1_VB_VOL_RATE  0x06u
#define GF1_VB_VOL_START 0x07u
#define GF1_VB_VOL_END   0x08u
#define GF1_VB_VOL_CUR   0x09u
#define GF1_VB_ACC_HI    0x0Au
#define GF1_VB_ACC_LO    0x0Bu
#define GF1_VB_PAN       0x0Cu
#define GF1_VB_VOL_CTRL  0x0Du

/* Exact IRQ/DMA latch tables (Annotated-GUSDK init.c & ULTRASND.DRV 1008:18b0) */
static const uint8_t g_irq_latch[16] = {
    0, 0, 1, 3, 0, 2, 0, 4, 0, 1, 0, 5, 6, 0, 0, 7
};

static const uint8_t g_dma_latch[8] = {
    0, 1, 0, 2, 0, 3, 4, 5
};

/* ULTRASND.DRV (1000:6488): 10x inb(base + 0x103) for safe ISA / 440BX timing margin */
HX_NO_SSE void hx_gf1_delay(uint16_t base) {
    uint16_t p = (uint16_t)(base + GF1_REG_SELECT);
    for (int i = 0; i < 10; i++) {
        (void)hx_inb(p);
    }
}

HX_NO_SSE void hx_gf1_select_voice(uint16_t base, uint8_t voice) {
    hx_outb((uint16_t)(base + GF1_PAGE), voice);
}

HX_NO_SSE void hx_gf1_write8(uint16_t base, uint8_t reg, uint8_t val) {
    hx_outb((uint16_t)(base + GF1_REG_SELECT), reg);
    hx_outb((uint16_t)(base + GF1_DATA_HI), val);
}

HX_NO_SSE void hx_gf1_write16(uint16_t base, uint8_t reg, uint16_t val) {
    hx_outb((uint16_t)(base + GF1_REG_SELECT), reg);
    hx_outw((uint16_t)(base + GF1_DATA_LOW), val);
}

HX_NO_SSE uint8_t hx_gf1_read8(uint16_t base, uint8_t reg) {
    hx_outb((uint16_t)(base + GF1_REG_SELECT), reg);
    return hx_inb((uint16_t)(base + GF1_DATA_HI));
}

HX_NO_SSE uint16_t hx_gf1_read16(uint16_t base, uint8_t reg) {
    hx_outb((uint16_t)(base + GF1_REG_SELECT), reg);
    return hx_inw((uint16_t)(base + GF1_DATA_LOW));
}

HX_NO_SSE void hx_gf1_poke(uint16_t base, uint32_t addr20, uint8_t val) {
    hx_outb((uint16_t)(base + GF1_REG_SELECT), GF1_GB_DRAM_LOW);
    hx_outw((uint16_t)(base + GF1_DATA_LOW), (uint16_t)(addr20 & 0xFFFFu));
    hx_outb((uint16_t)(base + GF1_REG_SELECT), GF1_GB_DRAM_HIGH);
    hx_outb((uint16_t)(base + GF1_DATA_HI), (uint8_t)((addr20 >> 16) & 0x0Fu));
    hx_outb((uint16_t)(base + GF1_DRAM), val);
}

HX_NO_SSE uint8_t hx_gf1_peek(uint16_t base, uint32_t addr20) {
    hx_outb((uint16_t)(base + GF1_REG_SELECT), GF1_GB_DRAM_LOW);
    hx_outw((uint16_t)(base + GF1_DATA_LOW), (uint16_t)(addr20 & 0xFFFFu));
    hx_outb((uint16_t)(base + GF1_REG_SELECT), GF1_GB_DRAM_HIGH);
    hx_outb((uint16_t)(base + GF1_DATA_HI), (uint8_t)((addr20 >> 16) & 0x0Fu));
    return hx_inb((uint16_t)(base + GF1_DRAM));
}

/* UltraClick-safe voice/volume stop (gus_io.c:30-38) */
HX_NO_SSE void hx_gf1_ctrl_stop(uint16_t base, uint8_t reg) {
    uint8_t val = hx_gf1_read8(base, (uint8_t)(reg | 0x80u));
    val = (uint8_t)((val | 0x03u) & (uint8_t)~(0x80u | 0x20u));
    hx_gf1_write8(base, reg, val);
    hx_gf1_delay(base);
    hx_gf1_write8(base, reg, val);
}

/* Classic GF1 20-bit byte address -> (high16, low16) 20.9 register pair */
HX_NO_SSE void hx_gf1_addr_to_reg(uint32_t byte_addr, uint8_t is_16bit,
                                  uint16_t *hi_out, uint16_t *lo_out) {
    uint32_t a = is_16bit
        ? ((byte_addr & 0x000C0000u) | ((byte_addr & 0x0003FFFEu) >> 1))
        : (byte_addr & 0x000FFFFFu);
    *hi_out = (uint16_t)((a >> 7) & 0x1FFFu);
    *lo_out = (uint16_t)((a & 0x7Fu) << 9);
}

HX_NO_SSE static uint32_t hx_gf1_reg_to_addr(uint16_t hi, uint16_t lo, uint8_t is_16bit) {
    uint32_t a = (((uint32_t)hi & 0x1FFFu) << 7) | (((uint32_t)lo >> 9) & 0x7Fu);
    if (is_16bit) {
        return (a & 0x000C0000u) | ((a & 0x0001FFFFu) << 1);
    }
    return a & 0x000FFFFFu;
}

/* Non-destructive GF1 presence check (avoids QEMU 0x4C write-only trap!) */
HX_NO_SSE static int32_t hx_gf1_probe(uint16_t base) {
    hx_gf1_write8(base, GF1_GB_RESET, 0x00u);
    hx_gf1_delay(base);
    hx_gf1_delay(base);
    hx_gf1_write8(base, GF1_GB_RESET, 0x01u);
    hx_gf1_delay(base);
    hx_gf1_delay(base);

    uint8_t save0 = hx_gf1_peek(base, 0u);
    uint8_t save1 = hx_gf1_peek(base, 1u);

    hx_gf1_poke(base, 0u, 0xAAu);
    hx_gf1_poke(base, 1u, 0x55u);
    uint8_t v0 = hx_gf1_peek(base, 0u);
    uint8_t v1 = hx_gf1_peek(base, 1u);

    hx_gf1_poke(base, 0u, save0);
    hx_gf1_poke(base, 1u, save1);

    return (v0 == 0xAAu && v1 == 0x55u) ? 1 : 0;
}

HX_NO_SSE static uint16_t hx_gf1_size_dram(uint16_t base) {
    uint8_t save0 = hx_gf1_peek(base, 0u);
    hx_gf1_poke(base, 0u, 0xAAu);
    if (hx_gf1_peek(base, 0u) != 0xAAu) {
        hx_gf1_poke(base, 0u, save0);
        return 0u;
    }
    hx_gf1_poke(base, 0u, 0x00u);

    uint16_t kb = 256u;
    for (uint32_t mb_step = 1u; mb_step < 4u; mb_step++) {
        uint32_t addr = mb_step * 0x40000u; /* 256KB step */
        if (hx_gf1_peek(base, 0u) != 0x00u) {
            break;
        }
        uint8_t save_k = hx_gf1_peek(base, addr);
        hx_gf1_poke(base, addr, 0xAAu);
        uint8_t check = hx_gf1_peek(base, addr);
        hx_gf1_poke(base, addr, save_k);
        if (check != 0xAAu || hx_gf1_peek(base, 0u) != 0x00u) {
            break;
        }
        kb = (uint16_t)((mb_step + 1u) * 256u);
    }

    hx_gf1_poke(base, 0u, save0);
    return kb;
}

HX_NO_SSE static uint8_t hx_gf1_read_revision(uint16_t base) {
    hx_outb((uint16_t)(base + GF1_REG_CTRLS), 0x20u);
    return hx_inb((uint16_t)(base + GF1_BOARD_VER));
}

/* 2-pass GF1 reset sequence (ULTRASND.DRV 1008:1592) */
HX_NO_SSE void hx_gf1_reset(uint16_t base, uint8_t voices) {
    if (voices < 14u) voices = 14u;
    if (voices > 32u) voices = 32u;

    /* Reset MIDI UART */
    hx_outb((uint16_t)(base + GF1_MIDI_CTRL), 0x03u);
    hx_udelay_io(160u);
    hx_outb((uint16_t)(base + GF1_MIDI_CTRL), 0x00u);

    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) {
            hx_gf1_write8(base, GF1_GB_RESET, 0x00u);
            hx_udelay_io(200u);
            hx_gf1_write8(base, GF1_GB_RESET, 0x01u);
            hx_udelay_io(200u);
            hx_gf1_write8(base, GF1_GB_VOICES, 0xDFu); /* 32 voices during init */
        } else {
            hx_gf1_write8(base, GF1_GB_RESET, 0x07u); /* release + DAC + IRQ enable */
            hx_udelay_io(200u);
            hx_gf1_write8(base, GF1_GB_VOICES, (uint8_t)(0xC0u | (voices - 1u)));
        }

        hx_gf1_write8(base, GF1_GB_DMA_CTRL, 0x00u);
        hx_gf1_write8(base, GF1_GB_TIM_CTRL, 0x00u);
        hx_gf1_write8(base, GF1_GB_REC_CTRL, 0x00u);
        (void)hx_inb((uint16_t)(base + GF1_IRQ_STAT));
        (void)hx_gf1_read8(base, GF1_GB_DMA_CTRL);
        (void)hx_gf1_read8(base, GF1_GB_REC_CTRL);
        (void)hx_gf1_read8(base, GF1_GB_IRQV);

        for (uint8_t v = 0; v < 32u; v++) {
            hx_gf1_select_voice(base, v);
            hx_gf1_write8(base, GF1_VB_CTRL, 0x03u);
            hx_gf1_write8(base, GF1_VB_VOL_CTRL, 0x03u);
            hx_gf1_delay(base);
            hx_gf1_write16(base, GF1_VB_START_HI, 0u);
            hx_gf1_write16(base, GF1_VB_START_LO, 0u);
            hx_gf1_write16(base, GF1_VB_END_HI, 0u);
            hx_gf1_write16(base, GF1_VB_END_LO, 0u);
            hx_gf1_write8(base, GF1_VB_VOL_RATE, 0x3Fu);
            hx_gf1_write8(base, GF1_VB_VOL_START, 0x08u); /* ULTRASND.DRV clamp >= 8 */
            hx_gf1_write8(base, GF1_VB_VOL_END, 0xEAu);
            hx_gf1_write16(base, GF1_VB_VOL_CUR, 0u);
            hx_gf1_write8(base, GF1_VB_VOL_CTRL, 0x40u);
            hx_gf1_delay(base);
            hx_gf1_write16(base, GF1_VB_ACC_HI, 0u);
            hx_gf1_write16(base, GF1_VB_ACC_LO, 0u);
            hx_gf1_write8(base, GF1_VB_PAN, 0x07u);
            hx_gf1_delay(base);
        }

        (void)hx_inb((uint16_t)(base + GF1_IRQ_STAT));
        (void)hx_gf1_read8(base, GF1_GB_DMA_CTRL);
        (void)hx_gf1_read8(base, GF1_GB_REC_CTRL);
        (void)hx_gf1_read8(base, GF1_GB_IRQV);
        hx_gf1_write8(base, GF1_GB_DMA_CTRL, 0x00u);
        hx_gf1_write8(base, GF1_GB_TIM_CTRL, 0x00u);
        hx_gf1_write8(base, GF1_GB_REC_CTRL, 0x00u);
    }
}

/* Dual-write IRQ/DMA latch setup + optional GUS MAX MAXCNTRLPORT (ULTRASND.DRV 1008:18b0) */
HX_NO_SSE void hx_gus_set_interface(hx_audio_state_t *st, uint8_t is_max) {
    uint16_t base = st->gus_base;
    uint32_t eflags = hx_irq_save_cli();

    uint8_t gf1_i  = (st->gus_irq < 16u) ? g_irq_latch[st->gus_irq] : 0u;
    uint8_t midi_i = (st->gus_midi_irq < 16u) ? g_irq_latch[st->gus_midi_irq] : 0u;
    uint8_t dma1_l = (st->gus_dram_dma < 8u) ? g_dma_latch[st->gus_dram_dma] : 0u;
    uint8_t dma2_l = (st->gus_adc_dma < 8u) ? g_dma_latch[st->gus_adc_dma] : 0u;

    uint8_t irq_ctrl = gf1_i;
    if (st->gus_irq == st->gus_midi_irq && st->gus_irq != 0u) {
        irq_ctrl |= 0x40u; /* Combine IRQs on channel 1 latch */
    } else {
        irq_ctrl |= (uint8_t)(midi_i << 3);
    }

    uint8_t dma_ctrl = dma1_l;
    if (st->gus_dram_dma == st->gus_adc_dma && st->gus_dram_dma != 0u) {
        dma_ctrl |= 0x40u; /* Combine DMAs on channel 1 latch */
    } else {
        dma_ctrl |= (uint8_t)(dma2_l << 3);
    }

    uint8_t mix_img = 0x0Bu; /* ULTRASND.DRV initial base: latches + line/mic disabled */
    if (is_max) {
        mix_img = (uint8_t)((mix_img & ~0x01u) | 0x04u); /* codec_flag: enable LINE IN, MIC */
    }

    /* Disable timers and clear power-up IRQ via REGCNTRLS (2XF) */
    hx_gf1_write8(base, GF1_GB_TIM_CTRL, 0x00u);
    (void)hx_inb((uint16_t)(base + GF1_IRQ_STAT));

    hx_outb((uint16_t)(base + GF1_REG_CTRLS), 0x05u);
    hx_outb((uint16_t)(base + GF1_MIX_CTRL), mix_img);
    hx_outb((uint16_t)(base + GF1_IRQ_CTRL), 0x00u);
    hx_outb((uint16_t)(base + GF1_REG_CTRLS), 0x00u);

    /* Pass 1: DMA latch (bit 7 set) then IRQ latch */
    hx_outb((uint16_t)(base + GF1_MIX_CTRL), mix_img);
    hx_outb((uint16_t)(base + GF1_IRQ_CTRL), (uint8_t)(dma_ctrl | 0x80u));
    hx_outb((uint16_t)(base + GF1_MIX_CTRL), (uint8_t)(mix_img | 0x40u));
    hx_outb((uint16_t)(base + GF1_IRQ_CTRL), irq_ctrl);

    /* Pass 2: DMA latch (bit 7 cleared) then IRQ latch */
    hx_outb((uint16_t)(base + GF1_MIX_CTRL), mix_img);
    hx_outb((uint16_t)(base + GF1_IRQ_CTRL), dma_ctrl);
    hx_outb((uint16_t)(base + GF1_MIX_CTRL), (uint8_t)(mix_img | 0x40u));
    hx_outb((uint16_t)(base + GF1_IRQ_CTRL), irq_ctrl);

    /* Enable CS4231A on GUS MAX BEFORE unlocking voice registers */
    if (is_max) {
        uint8_t max_ctrl = (uint8_t)(((st->codec_base >> 4) & 0x0Fu) | 0x40u);
        if (st->gus_dram_dma > 3u) max_ctrl |= 0x10u; /* Capture DMA 16-bit */
        if (st->gus_adc_dma > 3u)  max_ctrl |= 0x20u; /* Playback DMA 16-bit */
        st->gus_max_ctrl = max_ctrl;
        hx_outb((uint16_t)(base + GF1_MAX_CTRL), max_ctrl);
    }

    /* Lock out latch writes and enable DAC output + GF1 IRQ */
    hx_outb((uint16_t)(base + GF1_PAGE), 0x00u);
    mix_img = (uint8_t)((mix_img & ~0x02u) | 0x08u);
    hx_outb((uint16_t)(base + GF1_MIX_CTRL), mix_img);
    hx_outb((uint16_t)(base + GF1_PAGE), 0x00u);
    st->gus_mix_img = mix_img;

    hx_irq_restore(eflags);
}

/* Simple freestanding comma-separated hex/dec parser for ULTRASND / ULTRA16 */
HX_NO_SSE static uint32_t hx_parse_uint(const char **pp, int32_t is_hex) {
    const char *p = *pp;
    uint32_t val = 0u;
    while (*p == ' ' || *p == '\t') p++;
    while (*p && *p != ',' && *p != ' ' && *p != '\t') {
        int32_t c = hx_tolower_ascii((uint8_t)*p);
        uint32_t d;
        if (c >= '0' && c <= '9') {
            d = (uint32_t)(c - '0');
        } else if (is_hex && c >= 'a' && c <= 'f') {
            d = (uint32_t)(c - 'a' + 10);
        } else {
            break;
        }
        val = is_hex ? ((val << 4) | d) : (val * 10u + d);
        p++;
    }
    while (*p && *p != ',') p++;
    if (*p == ',') p++;
    *pp = p;
    return val;
}

HX_NO_SSE static int32_t hx_parse_ultrasnd_env(hx_audio_state_t *st) {
    char buf[96];
    uint32_t len = GetEnvironmentVariableA("ULTRASND", buf, sizeof(buf));
    if (len == 0u || len >= sizeof(buf)) {
        return 0;
    }
    buf[len] = '\0';
    const char *p = buf;
    uint32_t base  = hx_parse_uint(&p, 1);
    uint32_t dma1  = hx_parse_uint(&p, 0);
    uint32_t dma2  = hx_parse_uint(&p, 0);
    uint32_t irq1  = hx_parse_uint(&p, 0);
    uint32_t irq2  = (*p) ? hx_parse_uint(&p, 0) : irq1;
    if (base < 0x200u || base > 0x2F0u || irq1 == 0u) {
        return 0;
    }
    st->gus_base     = (uint16_t)base;
    st->gus_dram_dma = (uint8_t)dma1;
    st->gus_adc_dma  = (uint8_t)dma2;
    st->gus_irq      = (uint8_t)irq1;
    st->gus_midi_irq = (uint8_t)irq2;
    return 1;
}

HX_NO_SSE static int32_t hx_parse_ultra16_env(hx_audio_state_t *st) {
    char buf[96];
    uint32_t len = GetEnvironmentVariableA("ULTRA16", buf, sizeof(buf));
    if (len == 0u || len >= sizeof(buf)) {
        return 0;
    }
    buf[len] = '\0';
    const char *p = buf;
    uint32_t cbase = hx_parse_uint(&p, 1);
    uint32_t pdma  = hx_parse_uint(&p, 0);
    uint32_t cirq  = hx_parse_uint(&p, 0);
    uint32_t ctype = hx_parse_uint(&p, 0);
    (void)pdma;
    (void)cirq;
    if (ctype == 1u) {
        /* UltraMax: codec shares GF1 resources (utility/config16.c) */
        st->codec_base     = (uint16_t)((cbase != 0u) ? cbase : (st->gus_base + 0x10Cu));
        st->codec_play_dma = st->gus_adc_dma;
        return 1;
    }
    return 0;
}

HX_NO_SSE int32_t hx_gus_detect(hx_audio_state_t *st, uint8_t require_max) {
    int32_t have_env = hx_parse_ultrasnd_env(st);
    uint16_t found_base = 0u;

    if (have_env) {
        if (hx_gf1_probe(st->gus_base)) {
            found_base = st->gus_base;
        }
    } else {
        static const uint16_t candidates[] = { 0x220u, 0x240u, 0x260u, 0x210u, 0x230u, 0x250u };
        for (uint32_t i = 0; i < 6u; i++) {
            if (hx_gf1_probe(candidates[i])) {
                found_base = candidates[i];
                st->gus_base = found_base;
                if (found_base == 0x240u) {
                    /* Match QEMU 11.2.0 -device gus default */
                    st->gus_dram_dma = 3u;
                    st->gus_adc_dma  = 3u;
                    st->gus_irq      = 7u;
                    st->gus_midi_irq = 7u;
                } else {
                    st->gus_dram_dma = 1u;
                    st->gus_adc_dma  = 1u;
                    st->gus_irq      = 11u;
                    st->gus_midi_irq = 5u;
                }
                break;
            }
        }
    }

    if (found_base == 0u) {
        return 0;
    }

    st->gus_dram_kb = hx_gf1_size_dram(found_base);
    if (st->gus_dram_kb == 0u) {
        return 0;
    }

    uint8_t rev = hx_gf1_read_revision(found_base);
    st->gus_rev = rev;
    uint8_t is_max = (rev == 0x0Au || rev == 0x0Bu) ? 1u : 0u;

    if (is_max) {
        if (!hx_parse_ultra16_env(st)) {
            st->codec_base     = (uint16_t)(found_base + 0x10Cu);
            st->codec_play_dma = st->gus_adc_dma;
        }
        st->codec_single_dma = (st->gus_dram_dma == st->gus_adc_dma) ? 1u : 0u;
    } else if (require_max) {
        return 0;
    }

    /* Reset GF1 with 14 active voices (44100 Hz) */
    st->gus_voices = 14u;
    hx_gf1_reset(found_base, st->gus_voices);
    hx_gus_set_interface(st, is_max);

    if (is_max) {
        return 2; /* GUS MAX candidate (caller verifies CS4231A) */
    }
    return 1; /* GUS Classic / QEMU GF1 */
}

/* ============================================================================
 * GF1-Only Seamless Ring PCM Engine (QEMU -device gus / GUS Classic)
 * Bank 0 contiguous ring layout (strictly < 256KB):
 *   Left : 0x00000 .. (ring_chan_bytes - 1) [+ 1-sample interp guard]
 *   Right: 0x04000 .. (0x04000 + ring_chan_bytes - 1) [+ 1-sample interp guard]
 * Voice 0 uses VC_ROLLOVER on intermediate parts and VC_LOOP_ENABLE on the
 * last part so playback never stops between buffer slices.
 * ============================================================================ */

#define GF1_PCM_VOLUME 0xFC00u

HX_NO_SSE static void hx_gf1_dma_abort(hx_audio_state_t *st) {
    uint16_t base = st->gus_base;
    hx_gf1_write8(base, GF1_GB_DMA_CTRL, 0x00u);
    (void)hx_gf1_read8(base, GF1_GB_DMA_CTRL);
    if (st->gus_dram_dma != 0u) {
        hx_dma_mask_channel(st->gus_dram_dma);
    }
    st->gf1_dma_busy   = 0u;
    st->gf1_dma_q_head = 0u;
    st->gf1_dma_q_tail = 0u;
}

HX_NO_SSE static void hx_gf1_dma_kick(hx_audio_state_t *st, uint32_t phys_src,
                                      uint32_t dram_dst, uint32_t byte_len, uint8_t is_16) {
    uint16_t base = st->gus_base;
    hx_gf1_write8(base, GF1_GB_DMA_CTRL, 0x00u);
    (void)hx_gf1_read8(base, GF1_GB_DMA_CTRL);

    uint32_t dma_addr;
    if (st->gus_dram_dma >= 4u) {
        dma_addr = (dram_dst & 0x000C0000u) | ((dram_dst & 0x0003FFFFu) >> 1);
    } else {
        dma_addr = dram_dst;
    }

    hx_dma_program_8237(st->gus_dram_dma, phys_src, byte_len, 0u, 0u);
    hx_gf1_write16(base, GF1_GB_DMA_ADDR, (uint16_t)(dma_addr >> 4));

    /* DMA_ENABLE (0x01) | DMA_R0 (0x00) | DMA_IRQ_ENABLE (0x20); never set DMA_TWOS_COMP (0x80) */
    uint8_t ctrl = 0x21u;
    if (st->gus_dram_dma >= 4u) ctrl |= 0x04u; /* DMA_WIDTH_16 */
    if (is_16)                  ctrl |= 0x40u; /* DMA_DATA_16 */
    hx_gf1_write8(base, GF1_GB_DMA_CTRL, ctrl);
}

HX_NO_SSE static void hx_gf1_dma_advance(hx_audio_state_t *st) {
    if (st->gf1_dma_busy && st->gf1_dma_q_head < st->gf1_dma_q_tail) {
        uint8_t idx = st->gf1_dma_q_head++;
        hx_gf1_dma_job_t *job = &st->gf1_dma_q[idx];
        hx_gf1_dma_kick(st, job->phys_src, job->dram_dst, job->byte_len, st->gf1_dma_is16);
    } else {
        st->gf1_dma_busy   = 0u;
        st->gf1_dma_q_head = 0u;
        st->gf1_dma_q_tail = 0u;
    }
}

HX_NO_SSE static void hx_gf1_deinterleave_seg(const uint8_t *src,
                                              uint8_t *dst_l,
                                              uint8_t *dst_r,
                                              uint32_t frames,
                                              uint32_t is_16,
                                              uint32_t is_st) {
    if (is_16) {
        const uint16_t *s16 = (const uint16_t *)src;
        uint16_t *dl16 = (uint16_t *)dst_l;
        if (is_st) {
            uint16_t *dr16 = (uint16_t *)dst_r;
            for (uint32_t i = 0u; i < frames; i++) {
                dl16[i] = s16[i * 2u];
                dr16[i] = s16[i * 2u + 1u];
            }
        } else {
            for (uint32_t i = 0u; i < frames; i++) {
                dl16[i] = s16[i];
            }
        }
    } else {
        if (is_st) {
            for (uint32_t i = 0u; i < frames; i++) {
                dst_l[i] = (uint8_t)(src[i * 2u] ^ 0x80u);
                dst_r[i] = (uint8_t)(src[i * 2u + 1u] ^ 0x80u);
            }
        } else {
            for (uint32_t i = 0u; i < frames; i++) {
                dst_l[i] = (uint8_t)(src[i] ^ 0x80u);
            }
        }
    }
}

HX_NO_SSE static void hx_gf1_pcm_sync_slice_pio(hx_audio_state_t *st, uint32_t start_off, uint32_t byte_len) {
    if (byte_len == 0u || st->dma_size == 0u) {
        return;
    }

    uint16_t base = st->gus_base;
    uint32_t dma_size = st->dma_size;
    uint32_t is_16 = (st->bits_per_sample == 16u) ? 1u : 0u;
    uint32_t is_st = (st->channels == 2u) ? 1u : 0u;
    uint32_t sample_bytes = is_16 ? 2u : 1u;
    uint32_t frame_bytes  = sample_bytes * (is_st ? 2u : 1u);

    uint32_t off = start_off % dma_size;
    /* Align to whole frame boundary */
    off -= (off % frame_bytes);
    uint32_t frames = byte_len / frame_bytes;
    uint32_t base_l = st->gf1_base_l;
    uint32_t base_r = st->gf1_base_r;

    for (uint32_t i = 0; i < frames; i++) {
        uint32_t ring_frame_off = is_st ? (off >> 1) : off;
        uint32_t dst_l = base_l + ring_frame_off;
        uint32_t dst_r = base_r + ring_frame_off;
        const uint8_t *p = (const uint8_t *)(st->dma_buf.pStart + off);

        if (is_16) {
            if (is_st) {
                hx_gf1_poke(base, dst_l, p[0]);
                hx_gf1_poke(base, dst_l + 1u, p[1]);
                hx_gf1_poke(base, dst_r, p[2]);
                hx_gf1_poke(base, dst_r + 1u, p[3]);
            } else {
                hx_gf1_poke(base, dst_l, p[0]);
                hx_gf1_poke(base, dst_l + 1u, p[1]);
            }
        } else {
            /* GF1 expects signed 8-bit PCM; WAV 8-bit PCM is unsigned (flip MSB) */
            if (is_st) {
                hx_gf1_poke(base, dst_l, (uint8_t)(p[0] ^ 0x80u));
                hx_gf1_poke(base, dst_r, (uint8_t)(p[1] ^ 0x80u));
            } else {
                hx_gf1_poke(base, dst_l, (uint8_t)(p[0] ^ 0x80u));
            }
        }

        /* Keep 1-frame wrap interpolation guard equal to frame 0 */
        if (off == 0u) {
            uint32_t g_l = base_l + st->gf1_ring_chan_bytes;
            uint32_t g_r = base_r + st->gf1_ring_chan_bytes;
            if (is_16) {
                hx_gf1_poke(base, g_l, p[0]);
                hx_gf1_poke(base, g_l + 1u, p[1]);
                if (is_st) {
                    hx_gf1_poke(base, g_r, p[2]);
                    hx_gf1_poke(base, g_r + 1u, p[3]);
                }
            } else {
                hx_gf1_poke(base, g_l, (uint8_t)(p[0] ^ 0x80u));
                if (is_st) {
                    hx_gf1_poke(base, g_r, (uint8_t)(p[1] ^ 0x80u));
                }
            }
        }

        off += frame_bytes;
        if (off >= dma_size) {
            off = 0u;
        }
    }
}

HX_NO_SSE void hx_gf1_pcm_sync_slice(hx_audio_state_t *st, uint32_t start_off, uint32_t byte_len) {
    if (byte_len == 0u || st->dma_size == 0u) {
        return;
    }

    uint32_t dma_size = st->dma_size;
    if (byte_len > dma_size) {
        byte_len = dma_size;
    }

    uint32_t is_16 = (st->bits_per_sample == 16u) ? 1u : 0u;
    uint32_t is_st = (st->channels == 2u) ? 1u : 0u;
    uint32_t sample_bytes = is_16 ? 2u : 1u;
    uint32_t frame_bytes  = sample_bytes * (is_st ? 2u : 1u);

    uint32_t off = start_off % dma_size;
    off -= (off % frame_bytes);
    byte_len -= (byte_len % frame_bytes);
    if (byte_len == 0u) {
        return;
    }

    uint32_t len1 = (off + byte_len <= dma_size) ? byte_len : (dma_size - off);
    uint32_t len2 = byte_len - len1;
    uint32_t frames1   = len1 / frame_bytes;
    uint32_t c1        = frames1 * sample_bytes;
    uint32_t chan_off1 = is_st ? (off >> 1) : off;
    uint32_t frames2   = len2 / frame_bytes;
    uint32_t c2        = frames2 * sample_bytes;

    if (st->prepared && st->gf1_stage_l != 0u && st->gus_dram_dma != 0u &&
        c1 >= 32u && (c1 & 0x1Fu) == 0u && (c1 + c2) <= 8192u &&
        (len2 == 0u || (c2 >= 32u && (c2 & 0x1Fu) == 0u)) &&
        ((st->gf1_base_l + chan_off1) & 0x1Fu) == 0u &&
        (!is_st || (st->gf1_stage_r != 0u && ((st->gf1_base_r + chan_off1) & 0x1Fu) == 0u))) {
        uint8_t *dst_l = (uint8_t *)st->gf1_stage_l;
        uint8_t *dst_r = (uint8_t *)st->gf1_stage_r;

        hx_gf1_deinterleave_seg((const uint8_t *)(st->dma_buf.pStart + off),
                                dst_l, dst_r, frames1, is_16, is_st);
        if (len2 != 0u) {
            hx_gf1_deinterleave_seg((const uint8_t *)st->dma_buf.pStart,
                                    dst_l + c1, dst_r + c1, frames2, is_16, is_st);
        }

        /* Keep 1-frame wrap interpolation guard equal to ring frame 0 */
        if (off == 0u || len2 != 0u) {
            uint16_t base = st->gus_base;
            uint32_t g_l  = st->gf1_base_l + st->gf1_ring_chan_bytes;
            uint32_t g_r  = st->gf1_base_r + st->gf1_ring_chan_bytes;
            const uint8_t *f0_l = (off == 0u) ? dst_l : (dst_l + c1);
            const uint8_t *f0_r = (off == 0u) ? dst_r : (dst_r + c1);
            if (is_16) {
                hx_gf1_poke(base, g_l, f0_l[0]);
                hx_gf1_poke(base, g_l + 1u, f0_l[1]);
                if (is_st) {
                    hx_gf1_poke(base, g_r, f0_r[0]);
                    hx_gf1_poke(base, g_r + 1u, f0_r[1]);
                }
            } else {
                hx_gf1_poke(base, g_l, f0_l[0]);
                if (is_st) {
                    hx_gf1_poke(base, g_r, f0_r[0]);
                }
            }
        }

        if (st->gf1_dma_busy) {
            hx_gf1_dma_abort(st);
        }

        uint8_t qcnt = 0u;
        st->gf1_dma_q[qcnt].phys_src = st->gf1_stage_l;
        st->gf1_dma_q[qcnt].dram_dst = st->gf1_base_l + chan_off1;
        st->gf1_dma_q[qcnt].byte_len = c1;
        qcnt++;
        if (len2 != 0u) {
            st->gf1_dma_q[qcnt].phys_src = st->gf1_stage_l + c1;
            st->gf1_dma_q[qcnt].dram_dst = st->gf1_base_l;
            st->gf1_dma_q[qcnt].byte_len = c2;
            qcnt++;
        }
        if (is_st) {
            st->gf1_dma_q[qcnt].phys_src = st->gf1_stage_r;
            st->gf1_dma_q[qcnt].dram_dst = st->gf1_base_r + chan_off1;
            st->gf1_dma_q[qcnt].byte_len = c1;
            qcnt++;
            if (len2 != 0u) {
                st->gf1_dma_q[qcnt].phys_src = st->gf1_stage_r + c1;
                st->gf1_dma_q[qcnt].dram_dst = st->gf1_base_r;
                st->gf1_dma_q[qcnt].byte_len = c2;
                qcnt++;
            }
        }

        st->gf1_dma_busy   = 1u;
        st->gf1_dma_is16   = (uint8_t)is_16;
        st->gf1_dma_q_head = 1u;
        st->gf1_dma_q_tail = qcnt;
        hx_gf1_dma_kick(st, st->gf1_dma_q[0].phys_src, st->gf1_dma_q[0].dram_dst,
                        st->gf1_dma_q[0].byte_len, (uint8_t)is_16);
        return;
    }

    hx_gf1_pcm_sync_slice_pio(st, start_off, byte_len);
}

HX_NO_SSE static void hx_gf1_resync_voices_to_part(hx_audio_state_t *st, uint8_t part_idx) {
    uint16_t base     = st->gus_base;
    uint8_t  is_16    = (st->bits_per_sample == 16u) ? 1u : 0u;
    uint32_t part_off = (uint32_t)part_idx * st->gf1_part_chan_bytes;
    uint16_t l_hi, l_lo;

    hx_gf1_addr_to_reg(st->gf1_base_l + part_off, is_16, &l_hi, &l_lo);
    hx_gf1_select_voice(base, 0u);
    hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    hx_gf1_write16(base, GF1_VB_ACC_HI, l_hi);
    hx_gf1_write16(base, GF1_VB_ACC_LO, l_lo);

    if (st->channels == 2u) {
        uint16_t r_hi, r_lo;
        hx_gf1_addr_to_reg(st->gf1_base_r + part_off, is_16, &r_hi, &r_lo);
        hx_gf1_select_voice(base, 1u);
        hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
        hx_gf1_write16(base, GF1_VB_ACC_HI, r_hi);
        hx_gf1_write16(base, GF1_VB_ACC_LO, r_lo);
        hx_gf1_write8(base, GF1_VB_CTRL, (uint8_t)((is_16 ? 0x04u : 0x00u) | 0x08u));
        hx_gf1_delay(base);
    }
}

HX_NO_SSE static void hx_gf1_program_part_end(hx_audio_state_t *st, uint8_t part_idx) {
    uint16_t base       = st->gus_base;
    uint8_t  is_16      = (st->bits_per_sample == 16u) ? 1u : 0u;
    uint8_t  is_last    = ((uint32_t)part_idx + 1u >= (uint32_t)st->gf1_num_parts) ? 1u : 0u;
    uint32_t part_start = st->gf1_base_l + (uint32_t)part_idx * st->gf1_part_chan_bytes;
    uint32_t end_l      = part_start + st->gf1_part_chan_bytes;
    uint32_t ring_end   = st->gf1_base_l + st->gf1_ring_chan_bytes;
    uint16_t e_hi, e_lo, a_hi, a_lo;
    uint32_t cur_addr, near_wrap;

    hx_gf1_select_voice(base, 0u);
    a_hi     = hx_gf1_read16(base, (uint8_t)(GF1_VB_ACC_HI | 0x80u));
    a_lo     = hx_gf1_read16(base, (uint8_t)(GF1_VB_ACC_LO | 0x80u));
    cur_addr = hx_gf1_reg_to_addr(a_hi, a_lo, is_16);
    near_wrap = (part_idx == 0u &&
                 cur_addr >= (ring_end > 64u ? ring_end - 64u : st->gf1_base_l) &&
                 cur_addr <= ring_end) ? 1u : 0u;
    if (!near_wrap && (cur_addr < st->gf1_base_l || cur_addr >= end_l)) {
        hx_gf1_resync_voices_to_part(st, part_idx);
    }

    hx_gf1_addr_to_reg(end_l, is_16, &e_hi, &e_lo);

    uint8_t ctrl_l = (uint8_t)((is_16 ? 0x04u : 0x00u) | 0x20u | (is_last ? 0x08u : 0x00u));
    uint8_t vctrl  = (uint8_t)(0x03u | (is_last ? 0x00u : 0x04u)); /* VC_ROLLOVER on non-last */
    st->gf1_pcm_ctrl = ctrl_l;

    hx_gf1_select_voice(base, 0u);
    hx_gf1_write16(base, GF1_VB_END_HI, e_hi);
    hx_gf1_write16(base, GF1_VB_END_LO, e_lo);
    hx_gf1_write8(base, GF1_VB_VOL_CTRL, vctrl);
    hx_gf1_write8(base, GF1_VB_CTRL, ctrl_l);
}

HX_NO_SSE static uint16_t hx_gf1_lin16_to_vol(uint16_t v16) {
    if (v16 == 0u) {
        return 0x0800u;
    }
    uint32_t x = ((uint32_t)v16 * 57344u + 32767u) / 65535u;
    if (x == 0u) {
        return 0x0800u;
    }
    uint32_t msb = 15u;
    while (msb > 0u && ((x >> msb) & 1u) == 0u) {
        msb--;
    }
    uint32_t mant = (msb >= 8u) ? ((x >> (msb - 8u)) & 0xFFu) : ((x << (8u - msb)) & 0xFFu);
    uint32_t vol = (msb << 12) | (mant << 4);
    if (vol < 0x0800u) vol = 0x0800u;
    if (vol > GF1_PCM_VOLUME) vol = GF1_PCM_VOLUME;
    return (uint16_t)vol;
}

HX_NO_SSE void hx_gf1_pcm_apply_vol(hx_audio_state_t *st) {
    if (!st || st->backend != HX_AUDIO_GUS_GF1 || !st->prepared) {
        return;
    }
    uint16_t base = st->gus_base;
    uint16_t vl = (uint16_t)(st->wave_vol & 0xFFFFu);
    uint16_t vr = (uint16_t)(st->wave_vol >> 16);
    uint32_t eflags = hx_irq_save_cli();
    if (st->channels == 2u) {
        hx_gf1_select_voice(base, 0u);
        hx_gf1_write16(base, GF1_VB_VOL_CUR, hx_gf1_lin16_to_vol(vl));
        hx_gf1_select_voice(base, 1u);
        hx_gf1_write16(base, GF1_VB_VOL_CUR, hx_gf1_lin16_to_vol(vr));
    } else {
        uint16_t vm = (uint16_t)(((uint32_t)vl + (uint32_t)vr + 1u) >> 1);
        hx_gf1_select_voice(base, 0u);
        hx_gf1_write16(base, GF1_VB_VOL_CUR, hx_gf1_lin16_to_vol(vm));
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_gf1_pcm_prepare_and_start(hx_audio_state_t *st) {
    uint16_t base  = st->gus_base;
    uint8_t  is_16 = (st->bits_per_sample == 16u) ? 1u : 0u;
    uint8_t  is_st = (st->channels == 2u) ? 1u : 0u;
    uint16_t vl_lin = (uint16_t)(st->wave_vol & 0xFFFFu);
    uint16_t vr_lin = (uint16_t)(st->wave_vol >> 16);
    uint16_t vol_l = is_st ? hx_gf1_lin16_to_vol(vl_lin)
                           : hx_gf1_lin16_to_vol((uint16_t)(((uint32_t)vl_lin + (uint32_t)vr_lin + 1u) >> 1));
    uint16_t vol_r = hx_gf1_lin16_to_vol(vr_lin);
    uint32_t eflags = hx_irq_save_cli();

    uint32_t part = st->dma_part;
    if (part == 0u || part > st->dma_size) {
        part = st->dma_size >> 1;
    }
    st->gf1_num_parts       = (uint8_t)(st->dma_size / part);
    if (st->gf1_num_parts == 0u) st->gf1_num_parts = 1u;
    st->gf1_cur_part        = 0u;
    st->gf1_ring_chan_bytes = is_st ? (st->dma_size >> 1) : st->dma_size;
    st->gf1_part_chan_bytes = is_st ? (part >> 1) : part;
    st->gf1_base_l          = 0x00000u;
    st->gf1_base_r          = 0x04000u;

    /* Ensure GF1 master DAC + IRQ enabled and abort any prior DMA */
    hx_gf1_dma_abort(st);
    hx_gf1_write8(base, GF1_GB_RESET, 0x07u);

    /* One-time pre-start upload of entire ring (filled Part 0 + silent/pre-filled remaining parts) */
    hx_gf1_pcm_sync_slice_pio(st, 0u, st->dma_size);

    /* 14 active voices => GF1 output rate = 44100 Hz (vocfreq.c) */
    uint32_t fc32 = (((st->sample_rate << 9) + 22050u) / 44100u) << 1;
    uint16_t fc   = (uint16_t)(fc32 & 0xFFFFu);

    /* Program Voice 1 (Right, continuous loop over full ring, no IRQ) */
    if (is_st) {
        uint16_t rs_hi, rs_lo, re_hi, re_lo;
        hx_gf1_addr_to_reg(st->gf1_base_r, is_16, &rs_hi, &rs_lo);
        hx_gf1_addr_to_reg(st->gf1_base_r + st->gf1_ring_chan_bytes, is_16, &re_hi, &re_lo);

        hx_gf1_select_voice(base, 1u);
        hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
        hx_gf1_write16(base, GF1_VB_FREQ, fc);
        hx_gf1_write8(base, GF1_VB_PAN, st->swap_lr ? 0x00u : 0x0Fu);
        hx_gf1_write16(base, GF1_VB_VOL_CUR, vol_r);
        hx_gf1_write8(base, GF1_VB_VOL_CTRL, 0x03u);
        hx_gf1_write16(base, GF1_VB_START_HI, rs_hi);
        hx_gf1_write16(base, GF1_VB_START_LO, rs_lo);
        hx_gf1_write16(base, GF1_VB_END_HI, re_hi);
        hx_gf1_write16(base, GF1_VB_END_LO, re_lo);
        hx_gf1_write16(base, GF1_VB_ACC_HI, rs_hi);
        hx_gf1_write16(base, GF1_VB_ACC_LO, rs_lo);
        hx_gf1_write8(base, GF1_VB_CTRL, (uint8_t)((is_16 ? 0x04u : 0x00u) | 0x08u));
        hx_gf1_delay(base);
    }

    /* Program Voice 0 (Left, starts at ring 0, rolls across parts seamlessly) */
    uint16_t s_hi, s_lo;
    hx_gf1_addr_to_reg(st->gf1_base_l, is_16, &s_hi, &s_lo);
    hx_gf1_select_voice(base, 0u);
    hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    hx_gf1_write16(base, GF1_VB_FREQ, fc);
    hx_gf1_write8(base, GF1_VB_PAN, is_st ? (st->swap_lr ? 0x0Fu : 0x00u) : 0x07u);
    hx_gf1_write16(base, GF1_VB_VOL_CUR, vol_l);
    hx_gf1_write16(base, GF1_VB_START_HI, s_hi);
    hx_gf1_write16(base, GF1_VB_START_LO, s_lo);
    hx_gf1_write16(base, GF1_VB_ACC_HI, s_hi);
    hx_gf1_write16(base, GF1_VB_ACC_LO, s_lo);
    hx_gf1_program_part_end(st, 0u);
    hx_gf1_delay(base);

    st->prepared = 1u;
    hx_irq_restore(eflags);
}

HX_NO_SSE int32_t hx_gf1_pcm_isr_handle(hx_audio_state_t *st) {
    uint16_t base = st->gus_base;
    int32_t handled = 0;

    /* Drain all pending GF1 IRQ sources so edge-triggered ISA PIC line drops low before EOI */
    for (int pass = 0; pass < 16; pass++) {
        uint8_t status = hx_inb((uint16_t)(base + GF1_IRQ_STAT));
        if (status == 0u) {
            break;
        }
        handled = 1;

        if (status & 0x80u) {
            hx_gf1_write8(base, GF1_GB_DMA_CTRL, 0x00u);
            (void)hx_gf1_read8(base, GF1_GB_DMA_CTRL);
            (void)hx_gf1_read8(base, GF1_GB_REC_CTRL);
            if (st->gus_dram_dma != 0u) {
                hx_dma_mask_channel(st->gus_dram_dma);
            }
            hx_gf1_dma_advance(st);
        }

        if (status & (0x20u | 0x40u)) {
            uint8_t voice0_done = 0u;
            for (int guard = 0; guard < 32; guard++) {
                uint8_t vs = hx_gf1_read8(base, GF1_GB_IRQV);
                if ((vs & 0xC0u) == 0xC0u) {
                    break;
                }
                uint8_t v = (uint8_t)(vs & 0x1Fu);
                if (v == 0u && !(vs & 0x80u)) {
                    voice0_done = 1u;
                } else if (v >= 2u) {
                    hx_gus_midi_voice_irq(st, v, (uint8_t)!(vs & 0x80u), (uint8_t)!(vs & 0x40u));
                } else {
                    hx_gf1_select_voice(base, v);
                    if (!(vs & 0x80u)) hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
                    if (!(vs & 0x40u)) hx_gf1_ctrl_stop(base, GF1_VB_VOL_CTRL);
                }
            }

            if (voice0_done && !st->paused) {
                /* Advance part end boundary immediately — Voice 0 never stops! */
                uint8_t next_part = (uint8_t)((st->gf1_cur_part + 1u) % st->gf1_num_parts);
                st->gf1_cur_part = next_part;
                hx_gf1_program_part_end(st, next_part);

                uint32_t old_csr_off = st->dma_buf.pCsr - st->dma_buf.pStart;
                hx_audio_advance_and_refill(st);
                hx_gf1_pcm_sync_slice(st, old_csr_off, st->dma_part);
            }
        }

        if (status & (0x04u | 0x08u)) {
            hx_gf1_write8(base, GF1_GB_TIM_CTRL, 0x00u);
        }
    }

    return handled;
}

/* Forward non-PCM GF1 IRQs in GUS MAX shared-IRQ mode to MIDI voice handler */
HX_NO_SSE int32_t hx_gf1_isr_drain_non_pcm(hx_audio_state_t *st) {
    uint16_t base = st->gus_base;
    uint8_t status = hx_inb((uint16_t)(base + GF1_IRQ_STAT));
    if (status == 0u) {
        return 0;
    }
    if (status & (0x20u | 0x40u)) {
        for (int guard = 0; guard < 32; guard++) {
            uint8_t vs = hx_gf1_read8(base, GF1_GB_IRQV);
            if ((vs & 0xC0u) == 0xC0u) {
                break;
            }
            uint8_t v = (uint8_t)(vs & 0x1Fu);
            hx_gus_midi_voice_irq(st, v, (uint8_t)!(vs & 0x80u), (uint8_t)!(vs & 0x40u));
        }
    }
    if (status & 0x80u) {
        (void)hx_gf1_read8(base, GF1_GB_DMA_CTRL);
        (void)hx_gf1_read8(base, GF1_GB_REC_CTRL);
    }
    return 1;
}

HX_NO_SSE void hx_gf1_pcm_pause(hx_audio_state_t *st) {
    uint16_t base = st->gus_base;
    uint32_t eflags = hx_irq_save_cli();
    hx_gf1_select_voice(base, 0u);
    hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    if (st->channels == 2u) {
        hx_gf1_select_voice(base, 1u);
        hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_gf1_pcm_continue(hx_audio_state_t *st) {
    uint16_t base = st->gus_base;
    uint8_t  is_16 = (st->bits_per_sample == 16u) ? 1u : 0u;
    uint32_t eflags = hx_irq_save_cli();
    if (st->channels == 2u) {
        hx_gf1_select_voice(base, 1u);
        hx_gf1_write8(base, GF1_VB_CTRL, (uint8_t)((is_16 ? 0x04u : 0x00u) | 0x08u));
        hx_gf1_delay(base);
    }
    hx_gf1_select_voice(base, 0u);
    hx_gf1_write8(base, GF1_VB_CTRL, st->gf1_pcm_ctrl);
    hx_gf1_delay(base);
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_gf1_pcm_stop(hx_audio_state_t *st) {
    uint16_t base = st->gus_base;
    uint32_t eflags = hx_irq_save_cli();
    hx_gf1_select_voice(base, 0u);
    hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    if (st->channels == 2u) {
        hx_gf1_select_voice(base, 1u);
        hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    }
    hx_gf1_dma_abort(st);
    for (int guard = 0; guard < 32; guard++) {
        uint8_t vs = hx_gf1_read8(base, GF1_GB_IRQV);
        if ((vs & 0xC0u) == 0xC0u) {
            break;
        }
    }
    hx_gf1_write8(base, GF1_GB_TIM_CTRL, 0x00u);
    (void)hx_inb((uint16_t)(base + GF1_IRQ_STAT));
    st->prepared = 0u;
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_gf1_pcm_poll_recover(hx_audio_state_t *st) {
    if (!st->prepared || st->paused || st->backend != HX_AUDIO_GUS_GF1) {
        return;
    }

    uint16_t base  = st->gus_base;
    uint8_t  is_16 = (st->bits_per_sample == 16u) ? 1u : 0u;

    /* Step A: PIC IMR guard (re-unmask if BIOS/mode switch masked IRQ) */
    if (st->irq_installed && st->pic_port != 0u) {
        uint8_t cur_mask = hx_inb(st->pic_port);
        if ((cur_mask & st->pic_mask) != 0u) {
            hx_outb(st->pic_port, (uint8_t)(cur_mask & ~st->pic_mask));
        }
        if (st->irq >= 8u) {
            uint8_t m = hx_inb(0x21u);
            if ((m & 0x04u) != 0u) {
                hx_outb(0x21u, (uint8_t)(m & ~0x04u));
            }
        }
    }

    /* Step B: Drain stuck-high ISA edge-triggered GF1 IRQ (do NOT send PIC EOI) */
    if (hx_inb((uint16_t)(base + GF1_IRQ_STAT)) != 0u) {
        (void)hx_gf1_pcm_isr_handle(st);
    }

    /* Step B2: Advance or clear DMA queue if hardware finished with DMA_ENABLE clear */
    if (st->gf1_dma_busy != 0u && (hx_gf1_read8(base, GF1_GB_DMA_CTRL) & 0x01u) == 0u) {
        if (st->gus_dram_dma != 0u) {
            hx_dma_mask_channel(st->gus_dram_dma);
        }
        hx_gf1_dma_advance(st);
    }

    /* Step C: Recover halted or escaped Voice 0 and keep L/R phase-locked */
    hx_gf1_select_voice(base, 0u);
    {
        uint8_t  ctrl     = hx_gf1_read8(base, (uint8_t)(GF1_VB_CTRL | 0x80u));
        uint16_t hi       = hx_gf1_read16(base, (uint8_t)(GF1_VB_ACC_HI | 0x80u));
        uint16_t lo       = hx_gf1_read16(base, (uint8_t)(GF1_VB_ACC_LO | 0x80u));
        uint32_t cur_addr = hx_gf1_reg_to_addr(hi, lo, is_16);
        uint32_t ring_end = st->gf1_base_l + st->gf1_ring_chan_bytes;

        if ((ctrl & 0x03u) != 0u || (ctrl & 0x20u) == 0u ||
            cur_addr < st->gf1_base_l || cur_addr > ring_end) {
            hx_gf1_resync_voices_to_part(st, st->gf1_cur_part);
            hx_gf1_program_part_end(st, st->gf1_cur_part);
        }
    }
}

HX_NO_SSE uint32_t hx_gf1_pcm_play_delta(hx_audio_state_t *st) {
    if (!st->prepared || st->paused) {
        return 0u;
    }
    uint16_t base = st->gus_base;
    uint8_t is_16 = (st->bits_per_sample == 16u) ? 1u : 0u;
    hx_gf1_select_voice(base, 0u);
    uint16_t hi = hx_gf1_read16(base, (uint8_t)(GF1_VB_ACC_HI | 0x80u));
    uint16_t lo = hx_gf1_read16(base, (uint8_t)(GF1_VB_ACC_LO | 0x80u));
    uint32_t cur_addr = hx_gf1_reg_to_addr(hi, lo, is_16);
    if (cur_addr < st->gf1_base_l) {
        return 0u;
    }
    uint32_t ch_off = cur_addr - st->gf1_base_l;
    if (ch_off >= st->gf1_ring_chan_bytes) {
        ch_off %= st->gf1_ring_chan_bytes;
    }
    uint32_t ring_off = (st->channels == 2u) ? (ch_off << 1) : ch_off;
    uint32_t delta = (ring_off - st->dma_play) & (st->dma_size - 1u);
    return (delta <= st->dma_part) ? delta : st->dma_part;
}
