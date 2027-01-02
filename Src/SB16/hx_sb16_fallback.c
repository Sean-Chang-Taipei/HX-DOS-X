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
    hx_sb_write_dsp(st->sb_base, DSP_ENABLESPK);
    return 1;
}

HX_NO_SSE void hx_sb16_apply_vol(hx_audio_state_t *st) {
    if (!st || st->backend != HX_AUDIO_SB16 || st->sb_base == 0u) {
        return;
    }
    uint16_t vl = (uint16_t)(st->wave_vol & 0xFFFFu);
    uint16_t vr = (uint16_t)(st->wave_vol >> 16);
    uint32_t eflags = hx_irq_save_cli();
    if (st->sb_dsp_ver >= 4u) {
        hx_outb((uint16_t)(st->sb_base + 4u), 0x32u);
        hx_outb((uint16_t)(st->sb_base + 5u), (uint8_t)((vl >> 11) << 3));
        hx_outb((uint16_t)(st->sb_base + 4u), 0x33u);
        hx_outb((uint16_t)(st->sb_base + 5u), (uint8_t)((vr >> 11) << 3));
    } else {
        hx_outb((uint16_t)(st->sb_base + 4u), 0x04u);
        hx_outb((uint16_t)(st->sb_base + 5u), (uint8_t)(((vl >> 12) << 4) | (vr >> 12)));
    }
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
    if (!st->paused) {
        hx_audio_advance_and_refill(st);
    }
    (void)hx_inb(st->sb_irq_ack);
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

/* MPU-401 fallback helpers (called via register-ABI wrappers in hx_irq_stub.asm) */
HX_NO_SSE void HX_CDECL hx_sb_mpu_write_cmd_c(uint8_t cmd) {
    uint16_t p = (uint16_t)(g_hx_audio.sb_midi + 1u);
    for (uint32_t i = 0; i < 65536u; i++) {
        if ((hx_inb(p) & 0x40u) == 0u) break;
    }
    hx_outb(p, cmd);
}

HX_NO_SSE void HX_CDECL hx_sb_mpu_write_data_c(uint8_t data) {
    uint16_t p = (uint16_t)(g_hx_audio.sb_midi + 1u);
    for (uint32_t i = 0; i < 65536u; i++) {
        if ((hx_inb(p) & 0x40u) == 0u) break;
    }
    hx_outb(g_hx_audio.sb_midi, data);
}

HX_NO_SSE uint8_t HX_CDECL hx_sb_mpu_read_data_c(void) {
    uint16_t p = (uint16_t)(g_hx_audio.sb_midi + 1u);
    for (uint32_t i = 0; i < 65536u; i++) {
        if ((hx_inb(p) & 0x80u) == 0u) break;
    }
    return hx_inb(g_hx_audio.sb_midi);
}

HX_NO_SSE void HX_CDECL hx_sb_mpu_write_short_c(uint32_t msg) {
    hx_sb_mpu_write_data_c((uint8_t)(msg & 0xFFu));
    hx_sb_mpu_write_data_c((uint8_t)((msg >> 8) & 0xFFu));
    if (msg & 0x80u) {
        hx_sb_mpu_write_data_c((uint8_t)((msg >> 16) & 0xFFu));
    }
}

HX_NO_SSE uint32_t HX_CDECL hx_sb_mpu_reset_c(void) {
    if (g_hx_audio.sb_midi != 0u) {
        hx_sb_mpu_write_cmd_c(0x04u);
        (void)hx_sb_mpu_read_data_c();
        hx_sb_mpu_write_cmd_c(0xFFu);
        if (hx_sb_mpu_read_data_c() == 0xFEu) {
            return 1u;
        }
    }
    return 0u;
}
