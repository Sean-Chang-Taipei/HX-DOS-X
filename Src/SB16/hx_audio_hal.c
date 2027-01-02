#include "audio_hal.h"
#include "gus_midi.h"

hx_audio_state_t g_hx_audio;

/* Called by SB16.ASM on DLL_PROCESS_DETACH */
HX_NO_SSE void HX_STDCALL DeinitIrq(void) {
    hx_audio_state_t *st = &g_hx_audio;
    uint32_t eflags = hx_irq_save_cli();
    if (st->midi_use_mpu && st->sb_mpu_uart) {
        hx_sb_mpu_silence_all();
        st->sb_mpu_uart = 0u;
    }
    if (st->backend == HX_AUDIO_GUS_GF1 || st->backend == HX_AUDIO_GUS_MAX) {
        hx_gus_midi_all_off(st);
        if (st->backend == HX_AUDIO_GUS_GF1) {
            hx_gf1_pcm_stop(st);
        } else {
            hx_cs4231_deinit(st);
        }
        /* Keep reset released + DAC enabled, clear GF1_MASTER_IRQ (bit 2) */
        hx_gf1_write8(st->gus_base, 0x4Cu, 0x03u);
        for (int guard = 0; guard < 32; guard++) {
            uint8_t vs = hx_gf1_read8(st->gus_base, 0x8Fu);
            if ((vs & 0xC0u) == 0xC0u) {
                break;
            }
        }
        hx_gf1_write8(st->gus_base, 0x41u, 0x00u);
        (void)hx_gf1_read8(st->gus_base, 0x41u);
        (void)hx_gf1_read8(st->gus_base, 0x49u);
        (void)hx_inb((uint16_t)(st->gus_base + 0x006u));
    }
    hx_irq_uninstall(st);
    hx_irq_restore(eflags);
}

HX_NO_SSE void HX_STDCALL SndClearBuffer(HX_DMABUFFER *pBuffer, uint32_t dwSize) {
    uint32_t start = pBuffer->pStart;
    uint32_t end   = pBuffer->pEnd;
    uint32_t csr   = pBuffer->pCsr;
    uint32_t rem   = (end > csr) ? (end - csr) : 0u;
    uint32_t val   = g_hx_audio.clr_value;
    uint32_t count = dwSize;

    if (rem < count) {
        uint32_t n1 = rem >> 2;
        uint32_t *d1 = (uint32_t *)csr;
        for (uint32_t i = 0; i < n1; i++) {
            d1[i] = val;
        }
        count -= rem;
        csr = start;
    }
    uint32_t n2 = count >> 2;
    uint32_t *d2 = (uint32_t *)csr;
    for (uint32_t i = 0; i < n2; i++) {
        d2[i] = val;
    }
}

HX_NO_SSE void hx_audio_advance_and_refill(hx_audio_state_t *st) {
    uint32_t part = st->dma_part;
    uint32_t play = st->dma_play + part;
    if (play >= st->dma_size) {
        play = 0u;
    }
    st->dma_play = play;

    uint32_t free_b = st->dma_free + part;
    if (free_b > st->dma_size) {
        free_b = st->dma_size;
    }
    st->dma_free = free_b;

    if (st->event_proc) {
        st->dma_buf.dwSize = part;
        st->event_proc(&st->dma_buf, HX_SND_FILLBUFFER | HX_SND_BUFFERPLAYED);
        uint32_t left = st->dma_buf.dwSize;
        uint32_t filled = part - left;
        if (filled <= st->dma_free) {
            st->dma_free -= filled;
        } else {
            st->dma_free = 0u;
        }
        if (left != 0u) {
            SndClearBuffer(&st->dma_buf, left);
        }
    }
}

/* Central IRQ dispatcher invoked from hx_irq_stub.asm */
HX_NO_SSE void HX_CDECL hx_audio_isr_dispatch(void) {
    hx_audio_state_t *st = &g_hx_audio;
    switch (st->backend) {
        case HX_AUDIO_GUS_MAX:
            /* Shared IRQ: poll BOTH CS4231A Codec and GF1 */
            (void)hx_cs4231_isr_handle(st);
            (void)hx_gf1_isr_drain_non_pcm(st);
            break;
        case HX_AUDIO_GUS_GF1:
            (void)hx_gf1_pcm_isr_handle(st);
            break;
        case HX_AUDIO_SB16:
            (void)hx_sb16_isr_handle(st);
            break;
        default:
            break;
    }
    hx_pic_eoi(st->irq);
}

HX_NO_SSE uint32_t HX_STDCALL SndInit(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->initialized) {
        return (st->backend != HX_AUDIO_NONE) ? 1u : 0u;
    }
    st->initialized  = 1u;
    st->wave_vol     = 0xFFFFFFFFu;
    st->sb_midi_vol  = 0xFFFFFFFFu;
    st->midi_use_mpu = 0u;
    st->sb_mpu_uart  = 0u;
    st->swap_lr      = 0u;
    {
        char sw[16];
        uint32_t sl = GetEnvironmentVariableA("HX_AUDIO_SWAP_LR", sw, sizeof(sw));
        if (sl > 0u && sl < sizeof(sw)) {
            sw[sl] = '\0';
            if (hx_strieq_ascii(sw, "1") || hx_strieq_ascii(sw, "on") || hx_strieq_ascii(sw, "true")) {
                st->swap_lr = 1u;
            }
        }
    }

    char mode[32];
    uint32_t mlen = GetEnvironmentVariableA("HX_AUDIO", mode, sizeof(mode));
    if (mlen > 0u && mlen < sizeof(mode)) {
        mode[mlen] = '\0';
    } else {
        mode[0] = 'a'; mode[1] = 'u'; mode[2] = 't'; mode[3] = 'o'; mode[4] = '\0';
    }

    if (hx_strieq_ascii(mode, "none")) {
        st->backend = HX_AUDIO_NONE;
        return 0u;
    }

    int32_t try_gusmax = (hx_strieq_ascii(mode, "auto") || hx_strieq_ascii(mode, "gusmax"));
    int32_t try_gus    = (hx_strieq_ascii(mode, "auto") || hx_strieq_ascii(mode, "gus"));
    int32_t try_sb16   = (hx_strieq_ascii(mode, "auto") || hx_strieq_ascii(mode, "sb16"));

    if (try_gusmax || try_gus) {
        int32_t gr = hx_gus_detect(st, (uint8_t)(try_gusmax && !try_gus));
        if (gr == 2 && try_gusmax) {
            if (hx_cs4231_probe_and_init(st)) {
                st->backend = HX_AUDIO_GUS_MAX;
            } else if (try_gus) {
                st->backend = HX_AUDIO_GUS_GF1;
            }
        } else if (gr >= 1 && try_gus) {
            st->backend = HX_AUDIO_GUS_GF1;
        }
    }

    if (st->backend == HX_AUDIO_NONE && try_sb16) {
        if (hx_sb16_detect_and_init(st)) {
            st->backend = HX_AUDIO_SB16;
        }
    }

    if (st->backend == HX_AUDIO_NONE) {
        return 0u;
    }

    if (st->backend == HX_AUDIO_SB16) {
        st->midi_use_mpu = (st->sb_midi != 0u) ? 1u : 0u;
    } else {
        char mmode[32];
        uint32_t mmlen = GetEnvironmentVariableA("HX_MIDI", mmode, sizeof(mmode));
        if (mmlen > 0u && mmlen < sizeof(mmode)) {
            mmode[mmlen] = '\0';
            if (hx_strieq_ascii(mmode, "mpu") ||
                hx_strieq_ascii(mmode, "scb55") ||
                hx_strieq_ascii(mmode, "sb16")) {
                hx_sb16_parse_blaster_midi(st);
                st->midi_use_mpu = (st->sb_midi != 0u) ? 1u : 0u;
            }
        }
    }

    if (!hx_dpmi_alloc_dma(st)) {
        st->backend = HX_AUDIO_NONE;
        return 0u;
    }
    return 1u;
}

HX_NO_SSE void HX_STDCALL SndDeinit(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->midi_use_mpu && st->sb_mpu_uart) {
        hx_sb_mpu_silence_all();
        st->sb_mpu_uart = 0u;
    }
    if (st->backend == HX_AUDIO_GUS_MAX) {
        hx_gus_midi_all_off(st);
        hx_cs4231_deinit(st);
    } else if (st->backend == HX_AUDIO_GUS_GF1) {
        hx_gus_midi_all_off(st);
        hx_gf1_pcm_stop(st);
    } else if (st->backend == HX_AUDIO_SB16) {
        (void)hx_sb16_reset_dsp(st, st->sb_base);
    }
    hx_irq_uninstall(st);
    hx_dpmi_free_dma(st);
    st->prepared = 0u;
    st->paused   = 0u;
}

HX_NO_SSE void HX_STDCALL SndReinit(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (!st->initialized || st->backend == HX_AUDIO_NONE) {
        return;
    }
    if (!hx_dpmi_alloc_dma(st)) {
        return;
    }
    if (st->backend == HX_AUDIO_GUS_MAX) {
        hx_cs4231_prepare_and_start(st);
    } else if (st->backend == HX_AUDIO_GUS_GF1) {
        hx_gf1_pcm_prepare_and_start(st);
    } else if (st->backend == HX_AUDIO_SB16) {
        (void)hx_sb16_reset_dsp(st, st->sb_base);
        hx_sb16_prepare_and_start(st);
    }
}

HX_NO_SSE HX_SNDEVENT_PROC HX_STDCALL SndSetEventProc(HX_SNDEVENT_PROC pEventProc) {
    HX_SNDEVENT_PROC old = g_hx_audio.event_proc;
    g_hx_audio.event_proc = pEventProc;
    return old;
}

HX_NO_SSE uint32_t HX_STDCALL SndSetWaveFormat(const HX_WAVEFORMATEX *pwfx, uint32_t fdwOpen) {
    hx_audio_state_t *st = &g_hx_audio;
    if (!pwfx) {
        return 0u;
    }
    uint16_t tag = pwfx->wFormatTag;
    if (tag != HX_WAVE_FORMAT_UNK && tag != HX_WAVE_FORMAT_PCM && tag != HX_WAVE_FORMAT_ADPCM) {
        return 0u;
    }
    if (pwfx->nChannels == 0u || pwfx->nChannels > 2u) {
        return 0u;
    }
    if (pwfx->wBitsPerSample != 8u && pwfx->wBitsPerSample != 16u) {
        return 0u;
    }

    st->channels        = pwfx->nChannels;
    st->bits_per_sample = pwfx->wBitsPerSample;

    if ((fdwOpen & HX_WAVE_FORMAT_QUERY) == 0u) {
        uint8_t is_sbpro = (st->backend == HX_AUDIO_SB16 && st->sb_dsp_ver < 4u) ? 1u : 0u;
        st->clr_value = (st->bits_per_sample <= 8u || is_sbpro) ? 0x80808080u : 0u;
        st->sample_rate = pwfx->nSamplesPerSec;

        uint32_t bytes_per_sec = st->sample_rate * st->channels * (st->bits_per_sample >> 3);
        uint32_t part = st->dma_size;
        while (part > 0x4000u) {
            part >>= 1;
        }
        if (bytes_per_sec > 88200u)      part >>= 1;
        else if (bytes_per_sec > 44100u) part >>= 2;
        else if (bytes_per_sec > 22050u) part >>= 3;
        else                             part >>= 4;

        /* Ensure GF1 Bank 0 ping-pong slot limit (<= 8KB per half) */
        if (st->backend == HX_AUDIO_GUS_GF1 && part > 0x2000u) {
            part = 0x2000u;
        }
        st->dma_part = part;
        st->dma_play = 0u;
        st->dma_free = st->dma_size;
        st->dma_buf.pCsr = st->dma_buf.pStart;
        if (st->dma_buf.pStart != 0u && st->dma_size != 0u) {
            uint32_t *p = (uint32_t *)st->dma_buf.pStart;
            uint32_t n  = st->dma_size >> 2;
            for (uint32_t i = 0; i < n; i++) {
                p[i] = st->clr_value;
            }
        }
    }

    if (st->backend == HX_AUDIO_SB16 && st->sb_dsp_ver < 4u && st->bits_per_sample > 8u) {
        return 2u; /* Downconvert 16-bit -> 8-bit on SB Pro */
    }
    return 1u;
}

HX_NO_SSE void HX_STDCALL SndContinue(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (!st->paused) {
        return;
    }
    st->paused = 0u;
    if (st->backend == HX_AUDIO_GUS_MAX) {
        hx_cs4231_continue(st);
    } else if (st->backend == HX_AUDIO_GUS_GF1) {
        hx_gf1_pcm_continue(st);
    } else if (st->backend == HX_AUDIO_SB16) {
        hx_sb16_continue(st);
    }
}

HX_NO_SSE uint32_t HX_STDCALL SndPause(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->paused) {
        return 0u;
    }
    st->paused = 1u;
    if (st->backend == HX_AUDIO_GUS_MAX) {
        hx_cs4231_pause(st);
    } else if (st->backend == HX_AUDIO_GUS_GF1) {
        hx_gf1_pcm_pause(st);
    } else if (st->backend == HX_AUDIO_SB16) {
        hx_sb16_pause(st);
    }
    return 1u;
}

HX_NO_SSE void HX_STDCALL SndFillDMABuffer(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->backend == HX_AUDIO_NONE) {
        return;
    }
    if (!hx_dpmi_alloc_dma(st)) {
        return;
    }
    if (st->dma_free != 0u && st->event_proc) {
        if (st->backend == HX_AUDIO_GUS_GF1 && st->prepared && !st->paused) {
            uint32_t rec_eflags = hx_irq_save_cli();
            hx_gf1_pcm_poll_recover(st);
            hx_irq_restore(rec_eflags);
        }
        if (st->backend == HX_AUDIO_GUS_GF1 && st->prepared) {
            for (uint32_t spin = 0u; spin < 10000u; spin++) {
                if (*(volatile uint8_t *)&st->gf1_dma_busy == 0u) {
                    break;
                }
                hx_io_wait();
            }
        }
        uint32_t eflags = hx_irq_save_cli();
        uint32_t old_csr_off = st->dma_buf.pCsr - st->dma_buf.pStart;
        st->dma_buf.dwSize = st->dma_part;
        st->event_proc(&st->dma_buf, HX_SND_FILLBUFFER);
        uint32_t filled = st->dma_part - st->dma_buf.dwSize;
        if (filled <= st->dma_free) {
            st->dma_free -= filled;
        } else {
            st->dma_free = 0u;
        }
        /* Pre-sync newly filled slice into GF1 DRAM immediately when running */
        if (st->backend == HX_AUDIO_GUS_GF1 && st->prepared && filled != 0u) {
            hx_gf1_pcm_sync_slice(st, old_csr_off, filled);
        }
        hx_irq_restore(eflags);
    }

    if (!st->prepared) {
        uint8_t irq = (st->backend == HX_AUDIO_SB16) ? st->sb_irq : st->gus_irq;
        (void)hx_irq_install(st, irq);
        if (st->backend == HX_AUDIO_GUS_MAX) {
            hx_cs4231_prepare_and_start(st);
        } else if (st->backend == HX_AUDIO_GUS_GF1) {
            hx_gf1_pcm_prepare_and_start(st);
        } else if (st->backend == HX_AUDIO_SB16) {
            hx_sb16_prepare_and_start(st);
        }
    } else if (st->paused) {
        SndContinue();
    }
}

/*
 * Two-register stdcall return ABI required by WINMM/WAVEOUT.ASM:699:
 *   EAX = bytes played since last IRQ
 *   EDX = *pPlayCsr (snapshotted atomically under CLI)
 */
HX_NO_SSE uint64_t HX_STDCALL SndGetPlayCsrPos(uint32_t *pPlayCsr) {
    hx_audio_state_t *st = &g_hx_audio;
    uint32_t eflags = hx_irq_save_cli();

    uint32_t delta = 0u;
    if (st->backend == HX_AUDIO_GUS_GF1 && st->prepared && !st->paused) {
        hx_gf1_pcm_poll_recover(st);
    }
    if (st->backend == HX_AUDIO_GUS_MAX) {
        delta = hx_cs4231_play_delta(st);
    } else if (st->backend == HX_AUDIO_GUS_GF1) {
        delta = hx_gf1_pcm_play_delta(st);
    } else if (st->backend == HX_AUDIO_SB16) {
        delta = hx_sb16_play_delta(st);
    }
    uint32_t saved_csr = pPlayCsr ? *pPlayCsr : 0u;

    hx_irq_restore(eflags);
    return ((uint64_t)saved_csr << 32) | (uint64_t)delta;
}

/* Two-register stdcall return ABI: EAX = pStart, EDX = dwDmaSize */
HX_NO_SSE uint64_t HX_STDCALL SndGetDMABuffer(void) {
    if (!SndInit()) {
        return 0u;
    }
    return ((uint64_t)g_hx_audio.dma_size << 32) | (uint64_t)g_hx_audio.dma_buf.pStart;
}

/* Two-register stdcall return ABI: EAX = wave_caps, EDX = midi_caps */
HX_NO_SSE uint64_t HX_STDCALL SndGetCaps(void) {
    if (!SndInit()) {
        return 0u;
    }
    uint32_t wave_caps = 0u;
    uint32_t midi_caps = 0u;
    switch (g_hx_audio.backend) {
        case HX_AUDIO_GUS_MAX:
        case HX_AUDIO_GUS_GF1:
            wave_caps = HX_SB16_WAVE_FORMATS;
            midi_caps = 1u;
            break;
        case HX_AUDIO_SB16:
            if (g_hx_audio.sb_dsp_ver >= 4u) {
                wave_caps = HX_SB16_WAVE_FORMATS;
                midi_caps = 1u;
            } else {
                wave_caps = HX_SBPRO_WAVE_FORMATS;
                midi_caps = 0u;
            }
            break;
        default:
            break;
    }
    if (g_hx_audio.midi_use_mpu) {
        midi_caps = (g_hx_audio.sb_midi != 0u) ? 1u : 0u;
    }
    return ((uint64_t)midi_caps << 32) | (uint64_t)wave_caps;
}

HX_NO_SSE uint32_t HX_STDCALL SndGetMidiPort(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->midi_use_mpu) {
        return (st->sb_midi != 0u) ? (uint32_t)st->sb_midi : 0xFFFFFFFFu;
    }
    if (st->backend == HX_AUDIO_GUS_MAX || st->backend == HX_AUDIO_GUS_GF1) {
        return (uint32_t)(st->gus_base + 0x100u);
    }
    if (st->backend == HX_AUDIO_SB16 && st->sb_midi != 0u) {
        return (uint32_t)st->sb_midi;
    }
    return 0xFFFFFFFFu;
}

HX_NO_SSE void HX_STDCALL SndSetMidiDevice(uint32_t uDevice, HX_MIDIPROCS *pProcs) {
    (void)uDevice;
    if (!pProcs) {
        return;
    }
    if (g_hx_audio.midi_use_mpu) {
        pProcs->pReset         = (void *)&hx_sb_mpu_reset_stub;
        pProcs->pReadData      = (void *)&hx_sb_mpu_read_stub;
        pProcs->pWriteData     = (void *)&hx_sb_mpu_write_data_stub;
        pProcs->pWriteCmd      = (void *)&hx_sb_mpu_write_cmd_stub;
        pProcs->pWriteShortMsg = (void *)&hx_sb_mpu_write_short_stub;
    } else {
        pProcs->pReset         = (void *)&hx_gus_midi_reset_stub;
        pProcs->pReadData      = (void *)&hx_gus_midi_read_stub;
        pProcs->pWriteData     = (void *)&hx_gus_midi_write_data_stub;
        pProcs->pWriteCmd      = (void *)&hx_gus_midi_write_cmd_stub;
        pProcs->pWriteShortMsg = (void *)&hx_gus_midi_write_short_stub;
    }
}

HX_NO_SSE uint32_t HX_STDCALL SndSetWaveVolume(uint32_t dwVolume) {
    hx_audio_state_t *st = &g_hx_audio;
    st->wave_vol = dwVolume;
    if (st->backend == HX_AUDIO_GUS_MAX) {
        hx_cs4231_apply_vol(st);
    } else if (st->backend == HX_AUDIO_GUS_GF1) {
        hx_gf1_pcm_apply_vol(st);
    } else if (st->backend == HX_AUDIO_SB16) {
        hx_sb16_apply_vol(st);
    }
    return 1u;
}

HX_NO_SSE uint32_t HX_STDCALL SndGetWaveVolume(void) {
    if (!g_hx_audio.initialized) {
        return 0xFFFFFFFFu;
    }
    return g_hx_audio.wave_vol;
}

HX_NO_SSE uint32_t HX_STDCALL SndSetMidiVolume(uint32_t dwVolume) {
    if (g_hx_audio.midi_use_mpu) {
        g_hx_audio.sb_midi_vol = dwVolume;
        hx_sb16_apply_midi_vol(&g_hx_audio);
        return 1u;
    }
    hx_gus_midi_set_winmm_vol(dwVolume);
    return 1u;
}

HX_NO_SSE uint32_t HX_STDCALL SndGetMidiVolume(void) {
    if (g_hx_audio.midi_use_mpu) {
        return g_hx_audio.sb_midi_vol;
    }
    return hx_gus_midi_get_winmm_vol();
}
