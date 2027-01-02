#include "audio_hal.h"

/* CS4231A Codec register offsets from codec_base (3XC..3XF) */
#define CS_REGSEL      0u
#define CS_REG         1u
#define CS_STATUS      2u

/* REGSEL bits */
#define CS_INIT        0x80u
#define CS_MCE         0x40u

/* Indirect register indices */
#define CS_LEFT_IN     0x00u
#define CS_RIGHT_IN    0x01u
#define CS_AUX1_L      0x02u /* GF1 Synth Left on GUS MAX! */
#define CS_AUX1_R      0x03u /* GF1 Synth Right on GUS MAX! */
#define CS_AUX2_L      0x04u /* CD-ROM Left */
#define CS_AUX2_R      0x05u /* CD-ROM Right */
#define CS_LEFT_OUT    0x06u
#define CS_RIGHT_OUT   0x07u
#define CS_PLAYBK_FMT  0x08u
#define CS_IFACE_CTRL  0x09u
#define CS_PIN_CTRL    0x0Au
#define CS_TEST_INIT   0x0Bu
#define CS_MISC_INFO   0x0Cu
#define CS_LOOPBACK    0x0Du
#define CS_PLY_UPR_CNT 0x0Eu
#define CS_PLY_LWR_CNT 0x0Fu
#define CS_ALT_FEAT_1  0x10u
#define CS_ALT_FEAT_2  0x11u
#define CS_LINE_L      0x12u /* External Line-In Left (e.g. CT2230 pass-through) */
#define CS_LINE_R      0x13u /* External Line-In Right (e.g. CT2230 pass-through) */
#define CS_IRQ_STATUS  0x18u
#define CS_VERSION     0x19u

/* IFACE_CTRL / ALT_FEAT_1 / IRQ_STATUS bits */
#define CS_PLAY_EN     0x01u
#define CS_SINGLE_DMA  0x04u
#define CS_AUTOCALIB   0x08u
#define CS_IRQ_EN      0x02u
#define CS_CALIB_PROG  0x20u
#define CS_MODE2       0x40u
#define CS_PLAY_IRQ    0x10u
#define CS_TIMER_IRQ   0x40u

/* Verified 14-rate CS4231A table (wss_lib.c:41-61) */
static const uint16_t g_cs_rates[14] = {
    5510u, 6620u, 8000u, 9600u, 11025u, 16000u, 18900u,
    22050u, 27042u, 32000u, 33075u, 37800u, 44100u, 48000u
};
static const uint8_t g_cs_freq_bits[14] = {
    0x01u, 0x0Fu, 0x00u, 0x0Eu, 0x03u, 0x02u, 0x05u,
    0x07u, 0x04u, 0x06u, 0x0Du, 0x09u, 0x0Bu, 0x0Cu
};

HX_NO_SSE static int32_t hx_cs_wait_init(uint16_t cbase, uint32_t loops) {
    while (loops--) {
        if ((hx_inb((uint16_t)(cbase + CS_REGSEL)) & CS_INIT) == 0u) {
            return 1;
        }
        hx_io_wait();
    }
    return 0;
}

HX_NO_SSE static void hx_cs_out(hx_audio_state_t *st, uint8_t reg, uint8_t val) {
    uint16_t cbase = st->codec_base;
    (void)hx_cs_wait_init(cbase, 25000u);
    hx_outb((uint16_t)(cbase + CS_REGSEL), (uint8_t)(st->codec_mce_bit | (reg & 0x1Fu)));
    hx_outb((uint16_t)(cbase + CS_REG), val);
    st->codec_reg_img[reg & 0x1Fu] = val;
}

HX_NO_SSE static uint8_t hx_cs_in(hx_audio_state_t *st, uint8_t reg) {
    uint16_t cbase = st->codec_base;
    (void)hx_cs_wait_init(cbase, 25000u);
    hx_outb((uint16_t)(cbase + CS_REGSEL), (uint8_t)(st->codec_mce_bit | (reg & 0x1Fu)));
    return hx_inb((uint16_t)(cbase + CS_REG));
}

HX_NO_SSE static void hx_cs_mce_up(hx_audio_state_t *st) {
    uint16_t cbase = st->codec_base;
    /* ALSA wss_lib.c: 5x dummy REGSEL read cleanup for CS4231A (GUS MAX) */
    for (int i = 0; i < 5; i++) {
        (void)hx_inb((uint16_t)(cbase + CS_REGSEL));
    }
    (void)hx_cs_wait_init(cbase, 25000u);
    st->codec_mce_bit |= CS_MCE;
    uint8_t cur = hx_inb((uint16_t)(cbase + CS_REGSEL));
    if (!(cur & CS_MCE)) {
        hx_outb((uint16_t)(cbase + CS_REGSEL), (uint8_t)(st->codec_mce_bit | (cur & 0x1Fu)));
    }
}

HX_NO_SSE static void hx_cs_mce_down(hx_audio_state_t *st) {
    uint16_t cbase = st->codec_base;
    (void)hx_cs_wait_init(cbase, 25000u);
    st->codec_mce_bit &= (uint8_t)~CS_MCE;
    uint8_t cur = hx_inb((uint16_t)(cbase + CS_REGSEL));
    hx_outb((uint16_t)(cbase + CS_REGSEL), (uint8_t)(st->codec_mce_bit | (cur & 0x1Fu)));
    hx_udelay_io(1500u); /* >= 1-2 ms for auto-calibration start */

    /* Bounded wait for CALIB_IN_PROGRESS (I11.0x20) rise then fall (ULTRASND.DRV 1000:6dc4) */
    if (st->codec_reg_img[CS_IFACE_CTRL] & CS_AUTOCALIB) {
        uint32_t t;
        for (t = 0; t < 2000u; t++) {
            if (hx_cs_in(st, CS_TEST_INIT) & CS_CALIB_PROG) break;
            hx_io_wait();
        }
        for (t = 0; t < 250000u; t++) {
            if ((hx_cs_in(st, CS_TEST_INIT) & CS_CALIB_PROG) == 0u) break;
            hx_io_wait();
        }
    }
    (void)hx_cs_wait_init(cbase, 100000u);
}

HX_NO_SSE static uint8_t hx_cs_rate_bits(uint32_t rate) {
    for (uint32_t i = 0; i < 14u; i++) {
        if (rate <= g_cs_rates[i]) {
            return g_cs_freq_bits[i];
        }
    }
    return g_cs_freq_bits[13]; /* 48000 Hz */
}

HX_NO_SSE int32_t hx_cs4231_probe_and_init(hx_audio_state_t *st) {
    uint16_t cbase = st->codec_base;
    if (!hx_cs_wait_init(cbase, 100000u)) {
        return 0;
    }

    st->codec_mce_bit = 0u;
    /* Probe MODE 1 R/W */
    hx_cs_out(st, CS_MISC_INFO, 0x00u);
    hx_cs_out(st, CS_RIGHT_IN, 0x45u);
    if (hx_cs_in(st, CS_RIGHT_IN) != 0x45u) {
        return 0;
    }
    hx_cs_out(st, CS_LEFT_IN, 0xAAu);
    if (hx_cs_in(st, CS_LEFT_IN) != 0xAAu) {
        return 0;
    }

    /* Switch to MODE 2 and verify ID (0x0A) */
    hx_cs_out(st, CS_MISC_INFO, CS_MODE2);
    if ((hx_cs_in(st, CS_MISC_INFO) & 0x0Fu) != 0x0Au) {
        return 0;
    }

    uint8_t ver = (uint8_t)(hx_cs_in(st, CS_VERSION) & 0xE7u);
    if (ver != 0xA0u && ver != 0x80u) {
        return 0;
    }
    st->codec_is_4231a = (ver == 0xA0u) ? 1u : 0u;

    /* Clear any pending IRQ */
    hx_outb((uint16_t)(cbase + CS_STATUS), 0x00u);
    hx_cs_out(st, CS_IRQ_STATUS, 0x00u);

    /* ULTRASND.DRV (1000:6f7a): I16 = 0x81 (OLB | DACZ: zero DAC on underrun) */
    hx_cs_out(st, CS_ALT_FEAT_1, 0x81u);
    hx_cs_out(st, CS_ALT_FEAT_2, 0x01u);

    /* Mute DAC outputs during calibration */
    hx_cs_out(st, CS_LEFT_OUT, 0x80u);
    hx_cs_out(st, CS_RIGHT_OUT, 0x80u);

    /* Auto-calibration pass + SINGLE_DMA if dram_dma == adc_dma */
    uint8_t ic = CS_AUTOCALIB;
    if (st->codec_single_dma) {
        ic |= CS_SINGLE_DMA;
    }
    hx_cs_mce_up(st);
    hx_cs_out(st, CS_IFACE_CTRL, ic);
    hx_cs_mce_down(st);

    /* CRITICAL GUS MAX ROUTING: Unmute AUX1 (I02/I03 = GF1 Synth) at 0 dB! */
    hx_cs_out(st, CS_AUX1_L, 0x08u);
    hx_cs_out(st, CS_AUX1_R, 0x08u);
    /* Unmute external Line-In (I18/I19 = e.g. CT2230 pass-through) at 0 dB */
    hx_cs_out(st, CS_LINE_L, 0x08u);
    hx_cs_out(st, CS_LINE_R, 0x08u);
    /* Keep CD-ROM AUX2 muted to avoid noise floor */
    hx_cs_out(st, CS_AUX2_L, 0x9Fu);
    hx_cs_out(st, CS_AUX2_R, 0x9Fu);
    /* Disable digital loopback */
    hx_cs_out(st, CS_LOOPBACK, 0x00u);

    hx_outb((uint16_t)(cbase + CS_STATUS), 0x00u);
    st->codec_pdfr_valid = 0u;
    return 1;
}

HX_NO_SSE void hx_cs4231_set_format(hx_audio_state_t *st) {
    uint8_t pdfr = hx_cs_rate_bits(st->sample_rate);
    if (st->bits_per_sample == 16u) {
        pdfr |= 0x40u; /* 16-bit signed LE */
    }
    if (st->channels == 2u) {
        pdfr |= 0x10u; /* Stereo */
    }

    uint32_t eflags = hx_irq_save_cli();
    /* CS4231A fast format switch when sample rate divisor unchanged (wss_lib.c:612-625) */
    if (st->codec_is_4231a && st->codec_pdfr_valid &&
        ((st->codec_reg_img[CS_PLAYBK_FMT] & 0x0Fu) == (pdfr & 0x0Fu))) {
        uint8_t afei = st->codec_reg_img[CS_ALT_FEAT_1];
        hx_cs_out(st, CS_ALT_FEAT_1, (uint8_t)(afei | 0x10u));
        hx_cs_out(st, CS_PLAYBK_FMT, pdfr);
        hx_cs_out(st, CS_ALT_FEAT_1, (uint8_t)(afei & ~0x10u));
        hx_udelay_io(100u);
    } else {
        hx_cs_out(st, CS_LEFT_OUT, 0x80u);
        hx_cs_out(st, CS_RIGHT_OUT, 0x80u);
        hx_cs_mce_up(st);
        hx_cs_out(st, CS_PLAYBK_FMT, pdfr);
        /* ULTRASND.DRV (1000:6de2): 2x dummy CODEC_DATA reads + poll REGSEL != 0x80 */
        (void)hx_inb((uint16_t)(st->codec_base + CS_REG));
        (void)hx_inb((uint16_t)(st->codec_base + CS_REG));
        for (int t = 0; t < 2000; t++) {
            if (hx_inb((uint16_t)(st->codec_base + CS_REGSEL)) != 0x80u) break;
            hx_io_wait();
        }
        hx_udelay_io(2000u);
        hx_cs_mce_down(st);
    }
    st->codec_pdfr_valid = 1u;
    hx_irq_restore(eflags);
}

HX_NO_SSE static uint8_t hx_cs_lin16_to_atten(uint16_t v16) {
    if (v16 == 0u) {
        return 0x80u; /* Mute */
    }
    if (v16 >= 0xFFFFu) {
        return 0x00u; /* 0 dB */
    }
    uint32_t msb = 15u;
    while (msb > 0u && ((v16 >> msb) & 1u) == 0u) {
        msb--;
    }
    uint32_t frac2 = (msb >= 2u) ? ((v16 >> (msb - 2u)) & 3u) : 0u;
    uint32_t atten = (15u - msb) * 4u + (3u - frac2);
    if (atten > 63u) {
        atten = 63u;
    }
    return (uint8_t)atten;
}

HX_NO_SSE void hx_cs4231_apply_vol(hx_audio_state_t *st) {
    if (!st || st->backend != HX_AUDIO_GUS_MAX || !st->prepared || st->paused) {
        return;
    }
    uint32_t eflags = hx_irq_save_cli();
    hx_cs_out(st, CS_LEFT_OUT, hx_cs_lin16_to_atten((uint16_t)(st->wave_vol & 0xFFFFu)));
    hx_cs_out(st, CS_RIGHT_OUT, hx_cs_lin16_to_atten((uint16_t)(st->wave_vol >> 16)));
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_cs4231_prepare_and_start(hx_audio_state_t *st) {
    uint32_t eflags = hx_irq_save_cli();

    hx_cs4231_set_format(st);

    /*
     * CRITICAL GUS MAX DMA Bridge Reset Toggle (ULTRASND.DRV 1000:71bc):
     * Flush 8<->16-bit DMA bridge flip-flop before programming 8237 DMA.
     */
    hx_outb((uint16_t)(st->gus_base + 0x106u), (uint8_t)(st->gus_max_ctrl & 0xDFu));
    hx_outb((uint16_t)(st->gus_base + 0x106u), st->gus_max_ctrl);

    hx_dma_program_8237(st->codec_play_dma, st->dma_phys, st->dma_size, 1u, 0u);

    uint32_t shift = (st->bits_per_sample == 16u ? 1u : 0u) + (st->channels == 2u ? 1u : 0u);
    uint32_t period_frames = (st->dma_part >> shift);
    if (period_frames > 0u) {
        period_frames -= 1u;
    }
    hx_cs_out(st, CS_PLY_LWR_CNT, (uint8_t)(period_frames & 0xFFu));
    hx_cs_out(st, CS_PLY_UPR_CNT, (uint8_t)((period_frames >> 8) & 0xFFu));

    hx_outb((uint16_t)(st->codec_base + CS_STATUS), 0x00u);
    hx_cs_out(st, CS_PIN_CTRL, (uint8_t)(st->codec_reg_img[CS_PIN_CTRL] | CS_IRQ_EN));
    hx_cs_out(st, CS_IFACE_CTRL, (uint8_t)(st->codec_reg_img[CS_IFACE_CTRL] | CS_PLAY_EN));

    /* Unmute DAC outputs after playback begins (anti-pop) */
    hx_cs_out(st, CS_LEFT_OUT, hx_cs_lin16_to_atten((uint16_t)(st->wave_vol & 0xFFFFu)));
    hx_cs_out(st, CS_RIGHT_OUT, hx_cs_lin16_to_atten((uint16_t)(st->wave_vol >> 16)));

    st->prepared = 1u;
    hx_irq_restore(eflags);
}

HX_NO_SSE int32_t hx_cs4231_isr_handle(hx_audio_state_t *st) {
    uint16_t cbase = st->codec_base;
    uint8_t cst = hx_inb((uint16_t)(cbase + CS_STATUS));
    if ((cst & 0x01u) == 0u) {
        return 0;
    }

    uint8_t i24 = hx_cs_in(st, CS_IRQ_STATUS);
    /* Ack both MODE 2 I24 and legacy CODEC_STATUS (ULTRASND.DRV 1000:7198) */
    hx_cs_out(st, CS_IRQ_STATUS, (uint8_t)(~i24));
    hx_outb((uint16_t)(cbase + CS_STATUS), (uint8_t)(cst & 0xFEu));

    if (((i24 & CS_PLAY_IRQ) || !(i24 & 0x70u)) && !st->paused) {
        hx_audio_advance_and_refill(st);
    }
    return 1;
}

HX_NO_SSE void hx_cs4231_pause(hx_audio_state_t *st) {
    uint32_t eflags = hx_irq_save_cli();
    /* ULTRASND.DRV (1000:710e): mute outputs BEFORE disabling playback */
    hx_cs_out(st, CS_LEFT_OUT, 0x80u);
    hx_cs_out(st, CS_RIGHT_OUT, 0x80u);
    hx_cs_out(st, CS_IFACE_CTRL, (uint8_t)(st->codec_reg_img[CS_IFACE_CTRL] & ~CS_PLAY_EN));
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_cs4231_continue(hx_audio_state_t *st) {
    uint32_t eflags = hx_irq_save_cli();
    hx_cs_out(st, CS_IFACE_CTRL, (uint8_t)(st->codec_reg_img[CS_IFACE_CTRL] | CS_PLAY_EN));
    hx_cs_out(st, CS_LEFT_OUT, 0x00u);
    hx_cs_out(st, CS_RIGHT_OUT, 0x00u);
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_cs4231_deinit(hx_audio_state_t *st) {
    uint32_t eflags = hx_irq_save_cli();
    hx_cs_out(st, CS_LEFT_OUT, 0x80u);
    hx_cs_out(st, CS_RIGHT_OUT, 0x80u);
    hx_cs_out(st, CS_IFACE_CTRL, (uint8_t)(st->codec_reg_img[CS_IFACE_CTRL] & ~CS_PLAY_EN));
    hx_cs_out(st, CS_PIN_CTRL, (uint8_t)(st->codec_reg_img[CS_PIN_CTRL] & ~CS_IRQ_EN));
    hx_cs_out(st, CS_IRQ_STATUS, 0x00u);
    hx_outb((uint16_t)(st->codec_base + CS_STATUS), 0x00u);
    /* ULTRASND.DRV (1008:0cb2): keep AUX1 (GF1) unmuted at 0 dB for DOS compatibility */
    hx_cs_out(st, CS_AUX1_L, 0x08u);
    hx_cs_out(st, CS_AUX1_R, 0x08u);
    hx_dma_mask_channel(st->codec_play_dma);
    st->prepared = 0u;
    hx_irq_restore(eflags);
}

HX_NO_SSE uint32_t hx_cs4231_play_delta(hx_audio_state_t *st) {
    uint32_t off = hx_dma_current_offset(st->codec_play_dma, st->dma_phys, st->dma_size);
    if (off >= st->dma_play) {
        return off - st->dma_play;
    }
    return 0u;
}
