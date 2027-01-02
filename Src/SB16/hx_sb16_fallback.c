#include "audio_hal.h"

/* SB DSP ports relative to sb_base */
#define SB_DSPRESET       0x06u
#define SB_DSPREAD        0x0Au
#define SB_DSPWRITE       0x0Cu
#define SB_DSPSTATUS      0x0Eu
#define SB_DSPINTACK      0x0Eu
#define SB16_DSPINTACK    0x0Fu

/* SB DSP commands */
#define DSP_SETTIMECONST  0x40u
#define DSP_SETOUTRATE    0x41u
#define DSP_SETDMABLOCK   0x48u
#define DSP_8BITAOHS      0x90u
#define DSP_AOUT16        0xB6u
#define DSP_AOUT8         0xC6u
#define DSP_PAUSE8        0xD0u
#define DSP_ENABLESPK     0xD1u
#define DSP_CONTINUE8     0xD4u
#define DSP_PAUSE16       0xD5u
#define DSP_CONTINUE16    0xD6u
#define DSP_VERSION       0xE1u

HX_NO_SSE static int32_t hx_sb_wait_write(uint16_t base) {
    uint16_t p = (uint16_t)(base + SB_DSPWRITE);
    for (uint32_t i = 0; i < 65536u; i++) {
        if ((hx_inb(p) & 0x80u) == 0u) return 1;
    }
    return 0;
}

HX_NO_SSE static int32_t hx_sb_wait_read(uint16_t base) {
    uint16_t p = (uint16_t)(base + SB_DSPSTATUS);
    for (uint32_t i = 0; i < 65536u; i++) {
        if (hx_inb(p) & 0x80u) return 1;
    }
    return 0;
}

HX_NO_SSE static void hx_sb_write_dsp(uint16_t base, uint8_t cmd) {
    if (hx_sb_wait_write(base)) {
        hx_outb((uint16_t)(base + SB_DSPWRITE), cmd);
    }
}

HX_NO_SSE static void hx_sb_mix_wr(uint16_t base, uint8_t reg, uint8_t val) {
    hx_outb((uint16_t)(base + 0x04u), reg);
    hx_io_wait();
    hx_outb((uint16_t)(base + 0x05u), val);
    hx_io_wait();
}

HX_NO_SSE static uint8_t hx_sb_mix_rd(uint16_t base, uint8_t reg) {
    hx_outb((uint16_t)(base + 0x04u), reg);
    hx_io_wait();
    return hx_inb((uint16_t)(base + 0x05u));
}

HX_NO_SSE static uint8_t hx_sb_irq_to_mix80(uint8_t irq) {
    if (irq == 2u || irq == 9u) return 0x01u;
    if (irq == 5u)  return 0x02u;
    if (irq == 7u)  return 0x04u;
    if (irq == 10u) return 0x08u;
    return 0x02u;
}

HX_NO_SSE static uint8_t hx_sb_dma_to_mix81(uint8_t dmal, int8_t dmah) {
    uint8_t v = 0u;
    if (dmal == 0u || dmal == 1u || dmal == 3u) v |= (uint8_t)(1u << dmal);
    if (dmah == 5 || dmah == 6 || dmah == 7)    v |= (uint8_t)(1u << (uint8_t)dmah);
    return (v != 0u) ? v : 0x22u;
}

HX_NO_SSE int32_t hx_sb16_reset_dsp(hx_audio_state_t *st, uint16_t base) {
    st->prepared = 0u;
    st->paused   = 0u;
    st->dma_free = st->dma_size;
    st->dma_play = 0u;

    uint32_t eflags = hx_irq_save_cli();
    hx_outb((uint16_t)(base + SB_DSPRESET), 1u);
    (void)hx_inb((uint16_t)(base + SB_DSPRESET));
    (void)hx_inb((uint16_t)(base + SB_DSPRESET));
    (void)hx_inb((uint16_t)(base + SB_DSPRESET));
    (void)hx_inb((uint16_t)(base + SB_DSPRESET));
    hx_outb((uint16_t)(base + SB_DSPRESET), 0u);
    uint8_t val = 0u;
    if (hx_sb_wait_read(base)) {
        val = hx_inb((uint16_t)(base + SB_DSPREAD));
    }
    hx_irq_restore(eflags);
    return (val == 0xAAu) ? 1 : 0;
}

HX_NO_SSE static uint8_t hx_sb_get_dsp_major(uint16_t base) {
    hx_sb_write_dsp(base, DSP_VERSION);
    uint8_t maj = 0u;
    if (hx_sb_wait_read(base)) {
        maj = hx_inb((uint16_t)(base + SB_DSPREAD));
    }
    if (hx_sb_wait_read(base)) {
        (void)hx_inb((uint16_t)(base + SB_DSPREAD));
    }
    return maj;
}

HX_NO_SSE static uint32_t hx_sb_parse_num(const char **pp, int32_t is_hex) {
    const char *p = *pp;
    uint32_t val = 0u;
    while (*p && *p != ' ') {
        int32_t c = hx_tolower_ascii((uint8_t)*p);
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (is_hex && c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else break;
        val = is_hex ? ((val << 4) | d) : (val * 10u + d);
        p++;
    }
    *pp = p;
    return val;
}

HX_NO_SSE int32_t hx_sb16_detect_and_init(hx_audio_state_t *st) {
    char buf[128];
    uint32_t len = GetEnvironmentVariableA("BLASTER", buf, sizeof(buf));
    if (len == 0u || len >= sizeof(buf)) {
        return 0;
    }
    buf[len] = '\0';

    uint32_t base = 0u, irq = 0u, dmal = 0xFFu, midi = 0x330u, model = 0u;
    int32_t  dmah = -1;
    const char *p = buf;
    while (*p) {
        int32_t c = hx_tolower_ascii((uint8_t)*p++);
        if (c == 'a')      base  = hx_sb_parse_num(&p, 1);
        else if (c == 'i') irq   = hx_sb_parse_num(&p, 0);
        else if (c == 'd') dmal  = hx_sb_parse_num(&p, 0);
        else if (c == 'h') dmah  = (int32_t)hx_sb_parse_num(&p, 0);
        else if (c == 'p') midi  = hx_sb_parse_num(&p, 1);
        else if (c == 't') model = hx_sb_parse_num(&p, 0);
        else if (c >= 'a' && c <= 'z') (void)hx_sb_parse_num(&p, 0);
    }

    if (base == 0u || irq == 0u || dmal == 0xFFu) {
        return 0;
    }
    if (!hx_sb16_reset_dsp(st, (uint16_t)base)) {
        return 0;
    }
    uint8_t ver = hx_sb_get_dsp_major((uint16_t)base);
    if (ver < 3u) {
        return 0;
    }

    st->sb_base     = (uint16_t)base;
    st->sb_irq      = (uint8_t)irq;
    st->sb_dma_low  = (uint8_t)dmal;
    st->sb_dma_high = (ver >= 4u) ? (int8_t)dmah : (int8_t)-1;
    st->sb_midi     = (uint16_t)midi;
    st->sb_model    = model;
    st->sb_dsp_ver  = ver;
    if (ver >= 4u) {
        /* Configure CT1745 IRQ/DMA routing for non-PnP CT2230 cards */
        uint32_t eflags = hx_irq_save_cli();
        hx_sb_mix_wr(st->sb_base, 0x80u, hx_sb_irq_to_mix80(st->sb_irq));
        hx_sb_mix_wr(st->sb_base, 0x81u, hx_sb_dma_to_mix81(st->sb_dma_low, st->sb_dma_high));
        /* Non-destructive unmute: only raise channels that are muted/uninitialized */
        static const uint8_t ch_regs[8] = { 0x30u, 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x38u, 0x39u };
        for (uint32_t i = 0u; i < 8u; i++) {
            if (hx_sb_mix_rd(st->sb_base, ch_regs[i]) < 0x40u) {
                hx_sb_mix_wr(st->sb_base, ch_regs[i], 0xE0u);
            }
        }
        uint8_t r3c = hx_sb_mix_rd(st->sb_base, 0x3Cu);
        if ((r3c & 0x18u) == 0u) {
            hx_sb_mix_wr(st->sb_base, 0x3Cu, (uint8_t)(r3c | 0x18u));
        }
        hx_irq_restore(eflags);
    }
    hx_sb_write_dsp(st->sb_base, DSP_ENABLESPK);
    return 1;
}

HX_NO_SSE void hx_sb16_parse_blaster_midi(hx_audio_state_t *st) {
    uint32_t base = 0u, midi = 0u, model = 0u;
    char buf[128];
    uint32_t len = GetEnvironmentVariableA("BLASTER", buf, sizeof(buf));
    if (len > 0u && len < sizeof(buf)) {
        buf[len] = '\0';
        const char *p = buf;
        while (*p) {
            int32_t c = hx_tolower_ascii((uint8_t)*p++);
            if (c == 'a')      base  = hx_sb_parse_num(&p, 1);
            else if (c == 'p') midi  = hx_sb_parse_num(&p, 1);
            else if (c == 't') model = hx_sb_parse_num(&p, 0);
            else if (c >= 'a' && c <= 'z') (void)hx_sb_parse_num(&p, 0);
        }
    }
    st->sb_midi = (midi != 0u) ? (uint16_t)midi : 0x330u;
    if (base != 0u && st->sb_base == 0u) {
        st->sb_base    = (uint16_t)base;
        st->sb_dsp_ver = (model >= 6u) ? 4u : 0u;
    }
}

HX_NO_SSE static uint8_t hx_sb_lin16_to_ct1745(uint16_t v16) {
    if (v16 == 0u) {
        return 0x00u; /* -62 dB */
    }
    if (v16 >= 0xFFFFu) {
        return 0xF8u; /* 0 dB */
    }
    uint32_t msb = 15u;
    while (msb > 0u && ((v16 >> msb) & 1u) == 0u) {
        msb--;
    }
    uint32_t frac2 = (msb >= 2u) ? ((v16 >> (msb - 2u)) & 3u) : 0u;
    /* 6 dB per octave = 3 steps of 2 dB */
    uint32_t atten = (15u - msb) * 3u + (((3u - frac2) * 3u + 2u) >> 2);
    uint32_t step  = (atten >= 31u) ? 0u : (31u - atten);
    return (uint8_t)(step << 3);
}

HX_NO_SSE void hx_sb16_apply_vol(hx_audio_state_t *st) {
    if (!st || st->backend != HX_AUDIO_SB16 || st->sb_base == 0u) {
        return;
    }
    uint16_t vl = (uint16_t)(st->wave_vol & 0xFFFFu);
    uint16_t vr = (uint16_t)(st->wave_vol >> 16);
    if (st->swap_lr) {
        uint16_t tmp = vl; vl = vr; vr = tmp;
    }
    uint32_t eflags = hx_irq_save_cli();
    if (st->sb_dsp_ver >= 4u) {
        hx_sb_mix_wr(st->sb_base, 0x32u, hx_sb_lin16_to_ct1745(vl));
        hx_sb_mix_wr(st->sb_base, 0x33u, hx_sb_lin16_to_ct1745(vr));
    } else {
        hx_sb_mix_wr(st->sb_base, 0x04u, (uint8_t)(((vl >> 12) << 4) | (vr >> 12)));
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_sb16_apply_midi_vol(hx_audio_state_t *st) {
    if (!st || st->sb_base == 0u || st->sb_dsp_ver < 4u) {
        return;
    }
    uint16_t vl = (uint16_t)(st->sb_midi_vol & 0xFFFFu);
    uint16_t vr = (uint16_t)(st->sb_midi_vol >> 16);
    if (st->swap_lr) {
        uint16_t tmp = vl; vl = vr; vr = tmp;
    }
    uint32_t eflags = hx_irq_save_cli();
    hx_sb_mix_wr(st->sb_base, 0x34u, hx_sb_lin16_to_ct1745(vl));
    hx_sb_mix_wr(st->sb_base, 0x35u, hx_sb_lin16_to_ct1745(vr));
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_sb16_prepare_and_start(hx_audio_state_t *st) {
    uint8_t ch = (st->bits_per_sample == 16u && st->sb_dma_high >= 0)
        ? (uint8_t)st->sb_dma_high
        : st->sb_dma_low;

    hx_dma_program_8237(ch, st->dma_phys, st->dma_size, 1u, 0u);

    if (st->bits_per_sample == 8u) {
        st->sb_pause_cmd = DSP_PAUSE8;
        st->sb_cont_cmd  = DSP_CONTINUE8;
        st->sb_irq_ack   = (uint16_t)(st->sb_base + SB_DSPINTACK);
    } else {
        st->sb_pause_cmd = DSP_PAUSE16;
        st->sb_cont_cmd  = DSP_CONTINUE16;
        st->sb_irq_ack   = (uint16_t)(st->sb_base + SB16_DSPINTACK);
    }

    if (st->sb_dsp_ver < 4u) {
        hx_outb((uint16_t)(st->sb_base + 4u), 0x0Eu);
        hx_outb((uint16_t)(st->sb_base + 5u), (st->channels == 2u) ? 0x13u : 0x11u);
        uint32_t denom = st->sample_rate * ((st->channels == 2u) ? 2u : 1u);
        uint8_t tc = (uint8_t)(256u - (1000000u / denom));
        hx_sb_write_dsp(st->sb_base, DSP_SETTIMECONST);
        hx_sb_write_dsp(st->sb_base, tc);
        hx_sb_write_dsp(st->sb_base, DSP_SETDMABLOCK);
        uint32_t cnt = st->dma_part - 1u;
        hx_sb_write_dsp(st->sb_base, (uint8_t)(cnt & 0xFFu));
        hx_sb_write_dsp(st->sb_base, (uint8_t)((cnt >> 8) & 0xFFu));
        hx_sb_write_dsp(st->sb_base, DSP_8BITAOHS);
    } else {
        hx_sb_write_dsp(st->sb_base, DSP_SETOUTRATE);
        hx_sb_write_dsp(st->sb_base, (uint8_t)((st->sample_rate >> 8) & 0xFFu));
        hx_sb_write_dsp(st->sb_base, (uint8_t)(st->sample_rate & 0xFFu));
        uint8_t cmd  = (st->bits_per_sample == 8u) ? DSP_AOUT8 : DSP_AOUT16;
        uint8_t mode = (uint8_t)((st->bits_per_sample == 8u ? 0x00u : 0x10u) |
                                 (st->channels == 2u ? 0x20u : 0x00u));
        uint32_t cnt = st->dma_part;
        if (st->bits_per_sample == 16u && st->sb_dma_high >= 0) {
            cnt >>= 1;
        }
        cnt -= 1u;
        hx_sb_write_dsp(st->sb_base, cmd);
        hx_sb_write_dsp(st->sb_base, mode);
        hx_sb_write_dsp(st->sb_base, (uint8_t)(cnt & 0xFFu));
        hx_sb_write_dsp(st->sb_base, (uint8_t)((cnt >> 8) & 0xFFu));
    }
    hx_sb16_apply_vol(st);
    st->prepared = 1u;
}

HX_NO_SSE int32_t hx_sb16_isr_handle(hx_audio_state_t *st) {
    (void)hx_inb(st->sb_irq_ack);
    if (!st->paused) {
        hx_audio_advance_and_refill(st);
    }
    return 1;
}

HX_NO_SSE void hx_sb16_pause(hx_audio_state_t *st) {
    hx_sb_write_dsp(st->sb_base, st->sb_pause_cmd);
}

HX_NO_SSE void hx_sb16_continue(hx_audio_state_t *st) {
    hx_sb_write_dsp(st->sb_base, st->sb_cont_cmd);
}

HX_NO_SSE uint32_t hx_sb16_play_delta(hx_audio_state_t *st) {
    uint8_t ch = (st->bits_per_sample == 16u && st->sb_dma_high >= 0)
        ? (uint8_t)st->sb_dma_high
        : st->sb_dma_low;
    uint32_t off = hx_dma_current_offset(ch, st->dma_phys, st->dma_size);
    return (off >= st->dma_play) ? (off - st->dma_play) : 0u;
}

/* MPU-401 UART helpers (called via register-ABI wrappers in hx_irq_stub.asm) */
HX_NO_SSE static void hx_sb_mpu_drain_rx(uint16_t port, int32_t *got_fe) {
    uint16_t stat = (uint16_t)(port + 1u);
    for (uint32_t i = 0u; i < 32768u; i++) {
        if ((hx_inb(stat) & 0x80u) == 0u) {
            uint8_t b = hx_inb(port);
            if (b == 0xFEu && got_fe) {
                *got_fe = 1;
            }
        } else if (got_fe && *got_fe) {
            break;
        }
    }
}

HX_NO_SSE static int32_t hx_sb_mpu_wait_tx(uint16_t port) {
    uint16_t stat = (uint16_t)(port + 1u);
    for (uint32_t i = 0u; i < 65536u; i++) {
        uint8_t s = hx_inb(stat);
        if ((s & 0x80u) == 0u) {
            (void)hx_inb(port); /* drain stray RX byte to avoid stalling */
        }
        if ((s & 0x40u) == 0u) {
            return 1;
        }
    }
    return 0;
}

HX_NO_SSE void HX_CDECL hx_sb_mpu_write_cmd_c(uint8_t cmd) {
    uint16_t port = g_hx_audio.sb_midi;
    if (port == 0u) {
        return;
    }
    uint16_t stat = (uint16_t)(port + 1u);
    if (!hx_sb_mpu_wait_tx(port)) {
        return;
    }
    hx_outb(stat, cmd);
    if (cmd == 0x3Fu) {
        int32_t ack = 0;
        hx_sb_mpu_drain_rx(port, &ack);
        g_hx_audio.sb_mpu_uart = 1u;
    } else if (cmd == 0xFFu) {
        int32_t ack = 0;
        hx_sb_mpu_drain_rx(port, &ack);
        g_hx_audio.sb_mpu_uart = 0u;
    }
}

HX_NO_SSE void HX_CDECL hx_sb_mpu_write_data_c(uint8_t data) {
    uint16_t port = g_hx_audio.sb_midi;
    if (port == 0u) {
        return;
    }
    if (!hx_sb_mpu_wait_tx(port)) {
        return;
    }
    hx_outb(port, data);
}

HX_NO_SSE uint8_t HX_CDECL hx_sb_mpu_read_data_c(void) {
    uint16_t port = g_hx_audio.sb_midi;
    if (port == 0u) {
        return 0xFFu;
    }
    uint16_t stat = (uint16_t)(port + 1u);
    for (uint32_t i = 0u; i < 65536u; i++) {
        if ((hx_inb(stat) & 0x80u) == 0u) {
            return hx_inb(port);
        }
    }
    return 0xFFu;
}

HX_NO_SSE void hx_sb_mpu_silence_all(void) {
    uint16_t port = g_hx_audio.sb_midi;
    if (port == 0u || !g_hx_audio.sb_mpu_uart) {
        return;
    }
    for (uint8_t ch = 0u; ch < 16u; ch++) {
        uint8_t st = (uint8_t)(0xB0u | ch);
        hx_sb_mpu_write_data_c(st); hx_sb_mpu_write_data_c(64u);  hx_sb_mpu_write_data_c(0u); /* Sustain Off */
        hx_sb_mpu_write_data_c(st); hx_sb_mpu_write_data_c(120u); hx_sb_mpu_write_data_c(0u); /* All Sound Off */
        hx_sb_mpu_write_data_c(st); hx_sb_mpu_write_data_c(123u); hx_sb_mpu_write_data_c(0u); /* All Notes Off */
        hx_sb_mpu_write_data_c(st); hx_sb_mpu_write_data_c(121u); hx_sb_mpu_write_data_c(0u); /* Reset All Controllers */
    }
}

HX_NO_SSE void HX_CDECL hx_sb_mpu_write_short_c(uint32_t msg) {
    uint8_t st = (uint8_t)(msg & 0xFFu);
    uint8_t d1 = (uint8_t)((msg >> 8) & 0x7Fu);
    uint8_t d2 = (uint8_t)((msg >> 16) & 0x7Fu);
    if ((st & 0x80u) == 0u) {
        return;
    }
    uint8_t hi = (uint8_t)(st & 0xF0u);
    if (hi == 0xC0u || hi == 0xD0u || st == 0xF1u || st == 0xF3u) {
        hx_sb_mpu_write_data_c(st);
        hx_sb_mpu_write_data_c(d1);
    } else if (hi == 0x80u || hi == 0x90u || hi == 0xA0u || hi == 0xB0u || hi == 0xE0u || st == 0xF2u) {
        hx_sb_mpu_write_data_c(st);
        hx_sb_mpu_write_data_c(d1);
        hx_sb_mpu_write_data_c(d2);
    } else if (st == 0xF6u || st >= 0xF8u) {
        hx_sb_mpu_write_data_c(st);
    }
}

HX_NO_SSE uint32_t HX_CDECL hx_sb_mpu_reset_c(void) {
    uint16_t port = g_hx_audio.sb_midi;
    if (port == 0u) {
        return 0u;
    }
    uint16_t stat = (uint16_t)(port + 1u);
    if (hx_inb(stat) == 0xFFu) {
        return 0u; /* Floating bus: no MPU-401 hardware present */
    }
    if (g_hx_audio.sb_mpu_uart) {
        hx_sb_mpu_silence_all();
    }
    int32_t ack = 0;
    if (hx_sb_mpu_wait_tx(port)) {
        hx_outb(stat, 0xFFu);
        hx_sb_mpu_drain_rx(port, &ack);
    }
    if (!ack && hx_sb_mpu_wait_tx(port)) {
        /* Leaving UART mode may drop the first ACK; retry reset once */
        hx_outb(stat, 0xFFu);
        hx_sb_mpu_drain_rx(port, &ack);
    }
    g_hx_audio.sb_mpu_uart = 0u;
    if (ack) {
        return 1u;
    }
    /* Fallback for dumb UART-only clones */
    if (hx_sb_mpu_wait_tx(port)) {
        hx_outb(stat, 0x3Fu);
        hx_sb_mpu_drain_rx(port, &ack);
        if (ack && hx_sb_mpu_wait_tx(port)) {
            int32_t ack2 = 0;
            hx_outb(stat, 0xFFu);
            hx_sb_mpu_drain_rx(port, &ack2);
            return 1u;
        }
    }
    return 0u;
}
