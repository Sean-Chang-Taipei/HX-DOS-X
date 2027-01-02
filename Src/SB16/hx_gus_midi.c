#include "gus_midi.h"

/* GF1 port offsets (matching hx_gus_gf1.c) */
#define GF1_MIDI_CTRL    0x100u
#define GF1_MIDI_DATA    0x101u

#define GF1_GB_RESET     0x4Cu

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

#define GF1_MIN_VOL_REG  0x08u   /* ULTRASND.DRV 1000:0b92 / 1000:0fa8 clamp >= 8 */
#define GF1_MIN_VOL16    0x0800u
#define GF1_MAX_VOL16    0xFC00u /* Safe headroom matching Phase 2A PCM */

/* Exact GF1 sample-rate divisors for active voices 14..32 (vocfreq.c) */
static const uint16_t g_gf1_freq_div[19] = {
    44100u, 41160u, 38587u, 36317u, 34300u, 32494u, 30870u, 29400u, 28063u, 26843u,
    25725u, 24696u, 23746u, 22866u, 22050u, 21289u, 20580u, 19916u, 19293u
};

/* Exact 128-entry equal-temperament MIDI note frequencies in milliHertz (A4=440000) */
static const uint32_t g_midi_note_mhz[128] = {
       8176u,    8662u,    9177u,    9723u,   10301u,   10913u,   11562u,   12250u,
      12978u,   13750u,   14568u,   15434u,   16352u,   17324u,   18354u,   19445u,
      20602u,   21827u,   23125u,   24500u,   25957u,   27500u,   29135u,   30868u,
      32703u,   34648u,   36708u,   38891u,   41203u,   43654u,   46249u,   48999u,
      51913u,   55000u,   58270u,   61735u,   65406u,   69296u,   73416u,   77782u,
      82407u,   87307u,   92499u,   97999u,  103826u,  110000u,  116541u,  123471u,
     130813u,  138591u,  146832u,  155563u,  164814u,  174614u,  184997u,  195998u,
     207652u,  220000u,  233082u,  246942u,  261626u,  277183u,  293665u,  311127u,
     329628u,  349228u,  369994u,  391995u,  415305u,  440000u,  466164u,  493883u,
     523251u,  554365u,  587330u,  622254u,  659255u,  698456u,  739989u,  783991u,
     830609u,  880000u,  932328u,  987767u, 1046502u, 1108731u, 1174659u, 1244508u,
    1318510u, 1396913u, 1479978u, 1567982u, 1661219u, 1760000u, 1864655u, 1975533u,
    2093005u, 2217461u, 2349318u, 2489016u, 2637020u, 2793826u, 2959955u, 3135963u,
    3322438u, 3520000u, 3729310u, 3951066u, 4186009u, 4434922u, 4698636u, 4978032u,
    5274041u, 5587652u, 5919911u, 6271927u, 6644875u, 7040000u, 7458620u, 7902133u,
    8372018u, 8869844u, 9397273u, 9956063u,10548082u,11175303u,11839822u,12543854u
};

/* Q16 pitch-bend multipliers for 0..16 semitones up (2^(s/12) * 65536) */
static const uint32_t g_semi_up_q16[17] = {
     65536u,  69433u,  73562u,  77936u,  82570u,  87480u,  92682u,  98193u,
    104032u, 110218u, 116772u, 123715u, 131072u, 138866u, 147123u, 155872u,
    165140u
};

/* 128-entry GF1 hardware logarithmic volume LUT (0x0800 .. 0xEC00)
 * GF1_VB_VOL_CUR uses 4-bit exponent (bits 15..12) + 8-bit mantissa (bits 11..4):
 *   gain = ((256 + mant) / 512) * 2^(exp - 15)
 * Maps MIDI square-law gain 0.4375 * (v/127)^2 (-6 dB polyphonic per-voice headroom
 * below GF1_PCM_VOLUME=0xFC00 so multi-voice MIDI doesn't clip or drown PCM SFX). */
static const uint16_t g_gf1_vol_lut[128] = {
    0x0800u, 0x0C70u, 0x2C70u, 0x3FF0u, 0x4C70u, 0x5640u, 0x5FF0u, 0x65C0u,
    0x6C70u, 0x7200u, 0x7640u, 0x7AE0u, 0x7FF0u, 0x82C0u, 0x85C0u, 0x8900u,
    0x8C70u, 0x9010u, 0x9200u, 0x9410u, 0x9640u, 0x9880u, 0x9AE0u, 0x9D60u,
    0x9FF0u, 0xA160u, 0xA2C0u, 0xA440u, 0xA5C0u, 0xA760u, 0xA900u, 0xAAB0u,
    0xAC70u, 0xAE40u, 0xB010u, 0xB100u, 0xB200u, 0xB300u, 0xB410u, 0xB520u,
    0xB640u, 0xB760u, 0xB880u, 0xB9B0u, 0xBAE0u, 0xBC20u, 0xBD60u, 0xBEB0u,
    0xBFF0u, 0xC0B0u, 0xC160u, 0xC210u, 0xC2C0u, 0xC380u, 0xC440u, 0xC500u,
    0xC5C0u, 0xC690u, 0xC760u, 0xC830u, 0xC900u, 0xC9D0u, 0xCAB0u, 0xCB90u,
    0xCC70u, 0xCD50u, 0xCE40u, 0xCF30u, 0xD010u, 0xD080u, 0xD100u, 0xD180u,
    0xD200u, 0xD280u, 0xD300u, 0xD380u, 0xD410u, 0xD490u, 0xD520u, 0xD5B0u,
    0xD640u, 0xD6C0u, 0xD760u, 0xD7F0u, 0xD880u, 0xD910u, 0xD9B0u, 0xDA40u,
    0xDAE0u, 0xDB80u, 0xDC20u, 0xDCC0u, 0xDD60u, 0xDE00u, 0xDEB0u, 0xDF50u,
    0xDFF0u, 0xE050u, 0xE0B0u, 0xE100u, 0xE160u, 0xE1B0u, 0xE210u, 0xE270u,
    0xE2C0u, 0xE320u, 0xE380u, 0xE3E0u, 0xE440u, 0xE4A0u, 0xE500u, 0xE560u,
    0xE5C0u, 0xE630u, 0xE690u, 0xE6F0u, 0xE760u, 0xE7C0u, 0xE830u, 0xE890u,
    0xE900u, 0xE970u, 0xE9D0u, 0xEA40u, 0xEAB0u, 0xEB20u, 0xEB90u, 0xEC00u
};

typedef struct hx_midi_chan {
    uint8_t  program;
    uint8_t  vol_cc7;
    uint8_t  expr_cc11;
    uint8_t  pan_cc10;
    uint8_t  sustain_cc64;
    uint8_t  reverb_cc91;
    uint8_t  bend_range_semi;
    uint8_t  rpn_msb;
    uint8_t  rpn_lsb;
    uint16_t pitch_bend; /* 0..16383, center 8192 */
} hx_midi_chan_t;

typedef struct hx_midi_voice {
    uint8_t              active;
    uint8_t              releasing;
    uint8_t              sustained;
    uint8_t              is_echo;
    uint8_t              channel;
    uint8_t              note;
    uint8_t              velocity;
    uint8_t              level_scale; /* 0..127 (MT-32 part level) */
    uint8_t              is_16bit;
    uint32_t             note_freq_mhz;
    uint32_t             start_tick;
    hx_gus_patch_slot_t *slot;
    const hx_gus_wave_t *wave;
} hx_midi_voice_t;

static hx_midi_chan_t  g_chans[16];
static hx_midi_voice_t g_voices[32];
static uint32_t        g_voice_tick = 1u;
static uint8_t         g_master_vol = 127u;
static uint32_t        g_winmm_midi_vol_dw = 0xFFFFFFFFu;
static uint8_t         g_winmm_midi_vol7   = 127u;

/* Compute bent note frequency in mHz (overflow-free, zero libgcc) */
HX_NO_SSE static uint32_t midi_calc_freq_mhz(uint8_t note, uint16_t bend, uint8_t range_semi) {
    uint32_t base_mhz = g_midi_note_mhz[note & 0x7Fu];
    int32_t  delta = (int32_t)bend - 8192;
    if (delta == 0 || range_semi == 0u) {
        return base_mhz;
    }
    if (range_semi > 16u) range_semi = 16u;

    uint32_t abs_d = (uint32_t)((delta < 0) ? -delta : delta);
    /* Fractional semitone shift scaled by 256: semi_q8 = abs_d * range_semi / 32 */
    uint32_t semi_q8 = (abs_d * (uint32_t)range_semi) >> 5;
    uint32_t whole = semi_q8 >> 8;
    uint32_t frac  = semi_q8 & 0xFFu;
    if (whole >= 16u) {
        whole = 16u;
        frac  = 0u;
    }

    uint32_t ratio_q16 = g_semi_up_q16[whole];
    if (frac != 0u) {
        uint32_t next_q16 = g_semi_up_q16[whole + 1u];
        ratio_q16 += ((next_q16 - ratio_q16) * frac) >> 8;
    }

    if (delta > 0) {
        uint64_t r = ((uint64_t)base_mhz * (uint64_t)ratio_q16) >> 16;
        return (r > 12543854ULL) ? 12543854u : (uint32_t)r;
    }
    uint64_t r = hx_udiv64_32(((uint64_t)base_mhz << 16) + (ratio_q16 >> 1), ratio_q16);
    return (r < 8176ULL) ? 8176u : (uint32_t)r;
}

/* GF1 frequency control word using exact vocfreq.c formula (zero libgcc) */
HX_NO_SSE static uint16_t midi_freq_to_fc(const hx_audio_state_t *st,
                                          const hx_gus_wave_t *w,
                                          uint32_t note_mhz) {
    uint8_t voices = st->gus_voices;
    if (voices < 14u) voices = 14u;
    if (voices > 32u) voices = 32u;
    uint32_t div = (uint32_t)g_gf1_freq_div[voices - 14u];
    uint32_t root_mhz = (w->root_freq_mhz > 0u) ? w->root_freq_mhz : 440000u;

    uint64_t target_hz = hx_udiv64_32(
        (uint64_t)w->sample_rate * (uint64_t)note_mhz + (root_mhz >> 1),
        root_mhz
    );
    if (target_hz > 1000000ULL) target_hz = 1000000ULL;

    uint64_t fc_half = hx_udiv64_32((target_hz << 9) + (div >> 1), div);
    uint32_t fc = (uint32_t)(fc_half << 1);
    if (fc < 2u) fc = 2u;
    if (fc > 0xFFFFu) fc = 0xFFFFu;
    return (uint16_t)fc;
}

HX_NO_SSE static uint16_t midi_calc_vol16(uint8_t ch, uint8_t vel, uint8_t level_scale) {
    uint32_t v = (uint32_t)vel;
    v = (v * (uint32_t)g_chans[ch].vol_cc7) / 127u;
    v = (v * (uint32_t)g_chans[ch].expr_cc11) / 127u;
    v = (v * (uint32_t)level_scale) / 127u;
    v = (v * (uint32_t)g_master_vol) / 127u;
    v = (v * (uint32_t)g_winmm_midi_vol7) / 127u;
    if (v > 127u) v = 127u;
    uint16_t gf = g_gf1_vol_lut[v];
    if (gf < GF1_MIN_VOL16) gf = GF1_MIN_VOL16;
    if (gf > GF1_MAX_VOL16) gf = GF1_MAX_VOL16;
    return gf;
}

HX_NO_SSE static uint8_t midi_pan_to_gf1(uint8_t pan_0_127) {
    uint32_t p = ((uint32_t)(pan_0_127 & 0x7Fu) * 15u + 63u) / 127u;
    if (p > 15u) p = 15u;
    if (g_hx_audio.swap_lr) p = 15u - p;
    return (uint8_t)p;
}

HX_NO_SSE static uint8_t midi_voice_release_rate(const hx_midi_voice_t *mv) {
    uint8_t r = (mv->wave && mv->wave->env_rate[3] != 0u) ? mv->wave->env_rate[3] : 0x48u;
    uint32_t pre  = (uint32_t)((r >> 6) & 3u);
    uint32_t mant = (uint32_t)(r & 0x3Fu);
    if (mant == 0u) mant = 1u;
    if (mv->is_echo || g_chans[mv->channel].reverb_cc91 >= 40u) {
        if (pre < 2u && mant <= 16u) {
            pre++;
            mant *= 4u;
            if (mant > 63u) mant = 63u;
        } else {
            mant = (mant + 1u) >> 1;
        }
    }
    if (pre > 2u) pre = 2u;
    if (pre == 2u && mant < 5u) mant = 5u; /* ~0.9s max tail, never hangs voices */
    return (uint8_t)((pre << 6) | (mant & 0x3Fu));
}

HX_NO_SSE static void midi_voice_range(const hx_audio_state_t *st,
                                       uint8_t *first_v, uint8_t *last_v) {
    *first_v = (st->backend == HX_AUDIO_GUS_MAX) ? 0u : 2u;
    uint8_t nv = st->gus_voices;
    if (nv < 14u) nv = 14u;
    if (nv > 32u) nv = 32u;
    *last_v = (uint8_t)(nv - 1u);
}

HX_NO_SSE static void midi_release_voice_hw(hx_audio_state_t *st, uint8_t v) {
    uint16_t base = st->gus_base;
    hx_gf1_select_voice(base, v);
    hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    hx_gf1_ctrl_stop(base, GF1_VB_VOL_CTRL);
    hx_gf1_write16(base, GF1_VB_VOL_CUR, 0u);
    if (g_voices[v].slot) {
        hx_gus_pat_release_slot(g_voices[v].slot);
        g_voices[v].slot = HX_NULL;
    }
    g_voices[v].wave      = HX_NULL;
    g_voices[v].active    = 0u;
    g_voices[v].releasing = 0u;
    g_voices[v].sustained = 0u;
    g_voices[v].is_echo   = 0u;
}

HX_NO_SSE static uint8_t midi_alloc_voice(hx_audio_state_t *st) {
    uint8_t first_v = 0u, last_v = 13u;
    midi_voice_range(st, &first_v, &last_v);

    /* 1. First free voice */
    for (uint8_t v = first_v; v <= last_v; v++) {
        if (!g_voices[v].active) {
            return v;
        }
    }
    /* 2. Oldest releasing voice */
    int32_t  victim = -1;
    uint32_t oldest = 0xFFFFFFFFu;
    for (uint8_t v = first_v; v <= last_v; v++) {
        if (g_voices[v].releasing && g_voices[v].start_tick < oldest) {
            oldest = g_voices[v].start_tick;
            victim = (int32_t)v;
        }
    }
    if (victim >= 0) {
        midi_release_voice_hw(st, (uint8_t)victim);
        return (uint8_t)victim;
    }
    /* 3. Oldest active voice */
    victim = (int32_t)first_v;
    oldest = g_voices[first_v].start_tick;
    for (uint8_t v = (uint8_t)(first_v + 1u); v <= last_v; v++) {
        if (g_voices[v].start_tick < oldest) {
            oldest = g_voices[v].start_tick;
            victim = (int32_t)v;
        }
    }
    midi_release_voice_hw(st, (uint8_t)victim);
    return (uint8_t)victim;
}

HX_NO_SSE static void midi_start_release_hw(hx_audio_state_t *st, uint8_t v) {
    if (!g_voices[v].active || g_voices[v].releasing) return;
    g_voices[v].releasing = 1u;
    g_voices[v].sustained = 0u;

    uint16_t base = st->gus_base;
    hx_gf1_select_voice(base, v);
    uint16_t cur_vol = hx_gf1_read16(base, (uint8_t)(GF1_VB_VOL_CUR | 0x80u));
    uint8_t  cur_hi  = (uint8_t)(cur_vol >> 8);
    if (cur_hi <= GF1_MIN_VOL_REG) {
        midi_release_voice_hw(st, v);
        return;
    }
    /* Ramp down to clamped minimum (0x08) using per-patch/CC91 release rate */
    hx_gf1_write8(base, GF1_VB_VOL_START, GF1_MIN_VOL_REG);
    hx_gf1_write8(base, GF1_VB_VOL_END, cur_hi);
    hx_gf1_write8(base, GF1_VB_VOL_RATE, midi_voice_release_rate(&g_voices[v]));
    hx_gf1_write8(base, GF1_VB_VOL_CTRL, 0x60u); /* DIR_DOWN | IRQ_ENABLE */
}

HX_NO_SSE static void midi_note_on(hx_audio_state_t *st,
                                   uint8_t ch, uint8_t note, uint8_t vel,
                                   uint8_t is_mt32,
                                   int8_t  mt32_builtin_override,
                                   uint8_t mt32_bend_range,
                                   uint8_t mt32_level_scale,
                                   int8_t  mt32_pan_override) {
    uint8_t is_drum = (ch == 9u) ? 1u : 0u;
    uint8_t prog = is_drum ? 0u : g_chans[ch].program;
    uint8_t b_ov = (mt32_builtin_override >= 0) ? (uint8_t)mt32_builtin_override : 0xFFu;

    hx_gus_patch_slot_t *slot = hx_gus_pat_acquire(st, prog, note, is_drum, is_mt32, b_ov);
    if (!slot) {
        return;
    }

    uint8_t bend_semi = (mt32_bend_range > 0u) ? mt32_bend_range : g_chans[ch].bend_range_semi;
    uint32_t note_mhz = is_drum ? g_midi_note_mhz[69u]
                                : midi_calc_freq_mhz(note, g_chans[ch].pitch_bend, bend_semi);
    const hx_gus_wave_t *w = hx_gus_pat_pick_wave(slot, note_mhz);
    if (!w) {
        hx_gus_pat_release_slot(slot);
        return;
    }

    uint32_t eflags = hx_irq_save_cli();
    uint8_t v = midi_alloc_voice(st);
    uint16_t base = st->gus_base;

    uint16_t s_hi, s_lo, e_hi, e_lo;
    uint8_t  looped = (w->modes & 0x04u) ? 1u : 0u;
    uint8_t  bidir  = (w->modes & 0x08u) ? 1u : 0u;
    hx_gf1_addr_to_reg(looped ? w->loop_start : w->dram_start, w->is_16bit, &s_hi, &s_lo);
    hx_gf1_addr_to_reg(looped ? w->loop_end   : w->dram_end,   w->is_16bit, &e_hi, &e_lo);

    uint16_t a_hi, a_lo;
    hx_gf1_addr_to_reg(w->dram_start, w->is_16bit, &a_hi, &a_lo);

    uint16_t fc = midi_freq_to_fc(st, w, note_mhz);
    uint16_t vol16 = midi_calc_vol16(ch, vel, mt32_level_scale);
    uint8_t  vol_hi = (uint8_t)(vol16 >> 8);
    if (vol_hi < GF1_MIN_VOL_REG) vol_hi = GF1_MIN_VOL_REG;

    uint8_t pan_cc = (mt32_pan_override >= 0) ? (uint8_t)mt32_pan_override : g_chans[ch].pan_cc10;
    uint8_t gf1_pan = midi_pan_to_gf1(pan_cc);

    uint8_t ctrl = 0x00u;
    if (w->is_16bit) ctrl |= 0x04u;
    if (looped) {
        ctrl |= 0x08u;
        if (bidir) ctrl |= 0x10u;
    } else {
        ctrl |= 0x20u; /* Wave IRQ when one-shot finishes */
    }

    hx_gf1_select_voice(base, v);
    hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
    hx_gf1_ctrl_stop(base, GF1_VB_VOL_CTRL);
    hx_gf1_write16(base, GF1_VB_FREQ, fc);
    hx_gf1_write8(base, GF1_VB_PAN, gf1_pan);
    hx_gf1_write8(base, GF1_VB_VOL_RATE, 0x3Fu);
    hx_gf1_write8(base, GF1_VB_VOL_START, GF1_MIN_VOL_REG);
    hx_gf1_write8(base, GF1_VB_VOL_END, vol_hi);
    hx_gf1_write16(base, GF1_VB_VOL_CUR, vol16);
    hx_gf1_write8(base, GF1_VB_VOL_CTRL, 0x03u); /* hold steady at target volume */
    hx_gf1_write16(base, GF1_VB_START_HI, s_hi);
    hx_gf1_write16(base, GF1_VB_START_LO, s_lo);
    hx_gf1_write16(base, GF1_VB_END_HI, e_hi);
    hx_gf1_write16(base, GF1_VB_END_LO, e_lo);
    hx_gf1_write16(base, GF1_VB_ACC_HI, a_hi);
    hx_gf1_write16(base, GF1_VB_ACC_LO, a_lo);
    hx_gf1_write8(base, GF1_VB_CTRL, ctrl);
    hx_gf1_delay(base);

    g_voices[v].active        = 1u;
    g_voices[v].releasing     = 0u;
    g_voices[v].sustained     = 0u;
    g_voices[v].is_echo       = 0u;
    g_voices[v].channel       = ch;
    g_voices[v].note          = note;
    g_voices[v].velocity      = vel;
    g_voices[v].level_scale   = mt32_level_scale;
    g_voices[v].is_16bit      = w->is_16bit;
    g_voices[v].note_freq_mhz = note_mhz;
    g_voices[v].start_tick    = ++g_voice_tick;
    g_voices[v].slot          = slot;
    g_voices[v].wave          = w;

    /* Hardware CC 91 stereo reverb bloom: zero-timer opposite-pan swell-in ghost voice */
    uint8_t rev91 = g_chans[ch].reverb_cc91;
    if (!is_drum && rev91 >= 40u) {
        uint8_t first_v = 0u, last_v = 13u;
        midi_voice_range(st, &first_v, &last_v);
        uint32_t free_cnt = 0u;
        int32_t  ev_idx = -1;
        for (uint8_t fv = first_v; fv <= last_v; fv++) {
            if (!g_voices[fv].active) {
                if (ev_idx < 0) ev_idx = (int32_t)fv;
                free_cnt++;
            }
        }
        if (free_cnt >= 4u && ev_idx >= 0) {
            hx_gus_patch_slot_t *eslot = hx_gus_pat_acquire(st, prog, note, 0u, is_mt32, b_ov);
            if (eslot) {
                uint8_t  ev = (uint8_t)ev_idx;
                uint32_t echo_fc32 = (uint32_t)fc + (((uint32_t)fc + 256u) >> 9); /* +3 cents detune */
                uint16_t echo_fc = (echo_fc32 > 0xFFFFu) ? 0xFFFFu : (uint16_t)echo_fc32;
                uint8_t  echo_pan = (uint8_t)(15u - gf1_pan);
                uint32_t e_vel = ((uint32_t)vel * (32u + ((uint32_t)rev91 >> 2))) / 127u;
                if (e_vel < 1u) e_vel = 1u;
                if (e_vel > 127u) e_vel = 127u;
                uint16_t echo_vol16 = midi_calc_vol16(ch, (uint8_t)e_vel, mt32_level_scale);
                uint8_t  echo_vol_hi = (uint8_t)(echo_vol16 >> 8);
                if (echo_vol_hi < GF1_MIN_VOL_REG) echo_vol_hi = GF1_MIN_VOL_REG;

                hx_gf1_select_voice(base, ev);
                hx_gf1_ctrl_stop(base, GF1_VB_CTRL);
                hx_gf1_ctrl_stop(base, GF1_VB_VOL_CTRL);
                hx_gf1_write16(base, GF1_VB_FREQ, echo_fc);
                hx_gf1_write8(base, GF1_VB_PAN, echo_pan);
                hx_gf1_write8(base, GF1_VB_VOL_RATE, 0x46u); /* ~100 ms bloom swell-in */
                hx_gf1_write8(base, GF1_VB_VOL_START, GF1_MIN_VOL_REG);
                hx_gf1_write8(base, GF1_VB_VOL_END, echo_vol_hi);
                hx_gf1_write16(base, GF1_VB_VOL_CUR, GF1_MIN_VOL16);
                hx_gf1_write8(base, GF1_VB_VOL_CTRL, 0x00u); /* DIR_UP, stop at end, no IRQ */
                hx_gf1_write16(base, GF1_VB_START_HI, s_hi);
                hx_gf1_write16(base, GF1_VB_START_LO, s_lo);
                hx_gf1_write16(base, GF1_VB_END_HI, e_hi);
                hx_gf1_write16(base, GF1_VB_END_LO, e_lo);
                hx_gf1_write16(base, GF1_VB_ACC_HI, a_hi);
                hx_gf1_write16(base, GF1_VB_ACC_LO, a_lo);
                hx_gf1_write8(base, GF1_VB_CTRL, ctrl);
                hx_gf1_delay(base);

                g_voices[ev].active        = 1u;
                g_voices[ev].releasing     = 0u;
                g_voices[ev].sustained     = 0u;
                g_voices[ev].is_echo       = 1u;
                g_voices[ev].channel       = ch;
                g_voices[ev].note          = note;
                g_voices[ev].velocity      = (uint8_t)e_vel;
                g_voices[ev].level_scale   = mt32_level_scale;
                g_voices[ev].is_16bit      = w->is_16bit;
                g_voices[ev].note_freq_mhz = note_mhz;
                g_voices[ev].start_tick    = ++g_voice_tick;
                g_voices[ev].slot          = eslot;
                g_voices[ev].wave          = w;
            }
        }
    }

    hx_irq_restore(eflags);
}

HX_NO_SSE static void midi_note_off(hx_audio_state_t *st, uint8_t ch, uint8_t note) {
    uint8_t first_v = 0u, last_v = 13u;
    midi_voice_range(st, &first_v, &last_v);
    uint32_t eflags = hx_irq_save_cli();
    for (uint8_t v = first_v; v <= last_v; v++) {
        if (g_voices[v].active && !g_voices[v].releasing &&
            g_voices[v].channel == ch && g_voices[v].note == note) {
            if (g_chans[ch].sustain_cc64 >= 64u) {
                g_voices[v].sustained = 1u;
            } else {
                midi_start_release_hw(st, v);
            }
        }
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE static void midi_update_chan_vol(hx_audio_state_t *st, uint8_t ch) {
    uint8_t first_v = 0u, last_v = 13u;
    midi_voice_range(st, &first_v, &last_v);
    uint16_t base = st->gus_base;
    uint32_t eflags = hx_irq_save_cli();
    for (uint8_t v = first_v; v <= last_v; v++) {
        if (g_voices[v].active && !g_voices[v].releasing && g_voices[v].channel == ch) {
            uint16_t vol16 = midi_calc_vol16(ch, g_voices[v].velocity, g_voices[v].level_scale);
            hx_gf1_select_voice(base, v);
            hx_gf1_write16(base, GF1_VB_VOL_CUR, vol16);
        }
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE static void midi_update_chan_pan(hx_audio_state_t *st, uint8_t ch) {
    uint8_t first_v = 0u, last_v = 13u;
    midi_voice_range(st, &first_v, &last_v);
    uint8_t gf1_pan = midi_pan_to_gf1(g_chans[ch].pan_cc10);
    uint16_t base = st->gus_base;
    uint32_t eflags = hx_irq_save_cli();
    for (uint8_t v = first_v; v <= last_v; v++) {
        if (g_voices[v].active && g_voices[v].channel == ch) {
            hx_gf1_select_voice(base, v);
            hx_gf1_write8(base, GF1_VB_PAN, gf1_pan);
        }
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE static void midi_update_chan_bend(hx_audio_state_t *st, uint8_t ch) {
    if (ch == 9u) return;
    uint8_t first_v = 0u, last_v = 13u;
    midi_voice_range(st, &first_v, &last_v);
    uint16_t base = st->gus_base;
    uint32_t eflags = hx_irq_save_cli();
    for (uint8_t v = first_v; v <= last_v; v++) {
        if (g_voices[v].active && g_voices[v].channel == ch && g_voices[v].wave) {
            uint32_t mhz = midi_calc_freq_mhz(g_voices[v].note,
                                              g_chans[ch].pitch_bend,
                                              g_chans[ch].bend_range_semi);
            g_voices[v].note_freq_mhz = mhz;
            uint16_t fc = midi_freq_to_fc(st, g_voices[v].wave, mhz);
            hx_gf1_select_voice(base, v);
            hx_gf1_write16(base, GF1_VB_FREQ, fc);
        }
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_gus_midi_set_chan_pan(uint8_t ch, uint8_t pan_0_127) {
    if (ch >= 16u) return;
    g_chans[ch].pan_cc10 = (uint8_t)(pan_0_127 & 0x7Fu);
    midi_update_chan_pan(&g_hx_audio, ch);
}

HX_NO_SSE void hx_gus_midi_set_chan_bend_range(uint8_t ch, uint8_t semi) {
    if (ch >= 16u) return;
    g_chans[ch].bend_range_semi = (semi <= 16u) ? semi : 16u;
}

HX_NO_SSE void hx_gus_midi_apply_master_vol(uint8_t vol_0_127) {
    g_master_vol = (vol_0_127 > 127u) ? 127u : vol_0_127;
    for (uint8_t ch = 0u; ch < 16u; ch++) {
        midi_update_chan_vol(&g_hx_audio, ch);
    }
}

HX_NO_SSE void hx_gus_midi_set_winmm_vol(uint32_t dwVolume) {
    g_winmm_midi_vol_dw = dwVolume;
    uint32_t avg = ((dwVolume & 0xFFFFu) + (dwVolume >> 16) + 1u) >> 1;
    uint32_t v7 = (avg * 127u + 32767u) / 65535u;
    g_winmm_midi_vol7 = (v7 > 127u) ? 127u : (uint8_t)v7;
    for (uint8_t ch = 0u; ch < 16u; ch++) {
        midi_update_chan_vol(&g_hx_audio, ch);
    }
}

HX_NO_SSE uint32_t hx_gus_midi_get_winmm_vol(void) {
    return g_winmm_midi_vol_dw;
}

HX_NO_SSE void hx_gus_midi_all_off(hx_audio_state_t *st) {
    if (!st || (st->backend != HX_AUDIO_GUS_MAX && st->backend != HX_AUDIO_GUS_GF1)) {
        return;
    }
    uint8_t first_v = 0u, last_v = 13u;
    midi_voice_range(st, &first_v, &last_v);
    uint32_t eflags = hx_irq_save_cli();
    for (uint8_t v = first_v; v <= last_v; v++) {
        midi_release_voice_hw(st, v);
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE void hx_gus_midi_reset_state_only(void) {
    for (uint8_t ch = 0u; ch < 16u; ch++) {
        g_chans[ch].program         = 0u;
        g_chans[ch].vol_cc7         = 100u;
        g_chans[ch].expr_cc11       = 127u;
        g_chans[ch].pan_cc10        = 64u;
        g_chans[ch].sustain_cc64    = 0u;
        g_chans[ch].reverb_cc91     = 0u;
        g_chans[ch].bend_range_semi = 2u;
        g_chans[ch].rpn_msb         = 127u;
        g_chans[ch].rpn_lsb         = 127u;
        g_chans[ch].pitch_bend      = 8192u;
    }
    g_master_vol = 127u;
}

HX_NO_SSE void hx_gus_midi_voice_irq(hx_audio_state_t *st, uint8_t voice,
                                     uint8_t is_wave, uint8_t is_vol) {
    if (voice >= 32u) return;
    if (st->backend != HX_AUDIO_GUS_MAX && voice < 2u) return;

    if (is_wave) {
        hx_gf1_select_voice(st->gus_base, voice);
        hx_gf1_ctrl_stop(st->gus_base, GF1_VB_CTRL);
        if (g_voices[voice].active && g_voices[voice].wave &&
            !(g_voices[voice].wave->modes & 0x04u)) {
            midi_release_voice_hw(st, voice);
            return;
        }
    }
    if (is_vol) {
        hx_gf1_select_voice(st->gus_base, voice);
        hx_gf1_ctrl_stop(st->gus_base, GF1_VB_VOL_CTRL);
        if (g_voices[voice].active && g_voices[voice].releasing) {
            midi_release_voice_hw(st, voice);
        }
    }
}

HX_NO_SSE void hx_gus_midi_synth_short(uint8_t status, uint8_t data1, uint8_t data2,
                                       uint8_t is_mt32,
                                       int8_t  mt32_builtin_override,
                                       uint8_t mt32_bend_range,
                                       uint8_t mt32_level_scale,
                                       int8_t  mt32_pan_override) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->backend != HX_AUDIO_GUS_MAX && st->backend != HX_AUDIO_GUS_GF1) {
        return;
    }

    uint8_t msg = (uint8_t)(status & 0xF0u);
    uint8_t ch  = (uint8_t)(status & 0x0Fu);
    data1 &= 0x7Fu;
    data2 &= 0x7Fu;

    switch (msg) {
        case 0x80u: /* Note Off */
            midi_note_off(st, ch, data1);
            break;
        case 0x90u: /* Note On (vel=0 means Note Off) */
            if (data2 == 0u) {
                midi_note_off(st, ch, data1);
            } else {
                midi_note_on(st, ch, data1, data2, is_mt32,
                             mt32_builtin_override, mt32_bend_range,
                             mt32_level_scale, mt32_pan_override);
            }
            break;
        case 0xA0u: /* Polyphonic Key Pressure (pressure=0 on Ch 10 silently pre-loads drum .PAT) */
            if (ch == 9u && data2 == 0u) {
                hx_gus_pat_preload(st, 0u, data1, 1u, is_mt32);
            }
            break;
        case 0xB0u: /* Control Change */
            switch (data1) {
                case 6u: /* Data Entry MSB (RPN 0,0 = Pitch Bend Sensitivity) */
                    if (g_chans[ch].rpn_msb == 0u && g_chans[ch].rpn_lsb == 0u) {
                        g_chans[ch].bend_range_semi = (data2 <= 16u) ? data2 : 16u;
                    }
                    break;
                case 7u:
                    g_chans[ch].vol_cc7 = data2;
                    midi_update_chan_vol(st, ch);
                    break;
                case 10u:
                    g_chans[ch].pan_cc10 = data2;
                    midi_update_chan_pan(st, ch);
                    break;
                case 11u:
                    g_chans[ch].expr_cc11 = data2;
                    midi_update_chan_vol(st, ch);
                    break;
                case 64u:
                    g_chans[ch].sustain_cc64 = data2;
                    if (data2 < 64u) {
                        uint8_t fv = 0u, lv = 13u;
                        midi_voice_range(st, &fv, &lv);
                        uint32_t ef = hx_irq_save_cli();
                        for (uint8_t v = fv; v <= lv; v++) {
                            if (g_voices[v].active && g_voices[v].channel == ch &&
                                g_voices[v].sustained) {
                                midi_start_release_hw(st, v);
                            }
                        }
                        hx_irq_restore(ef);
                    }
                    break;
                case 91u: /* Reverb / Stereo Bloom Send */
                    g_chans[ch].reverb_cc91 = data2;
                    break;
                case 100u:
                    g_chans[ch].rpn_lsb = data2;
                    break;
                case 101u:
                    g_chans[ch].rpn_msb = data2;
                    break;
                case 120u: /* All Sound Off */
                case 123u: /* All Notes Off */
                    {
                        uint8_t fv = 0u, lv = 13u;
                        midi_voice_range(st, &fv, &lv);
                        uint32_t ef = hx_irq_save_cli();
                        for (uint8_t v = fv; v <= lv; v++) {
                            if (g_voices[v].active && g_voices[v].channel == ch) {
                                if (data1 == 120u) midi_release_voice_hw(st, v);
                                else               midi_start_release_hw(st, v);
                            }
                        }
                        hx_irq_restore(ef);
                    }
                    break;
                case 121u: /* Reset All Controllers */
                    g_chans[ch].expr_cc11 = 127u;
                    g_chans[ch].sustain_cc64 = 0u;
                    g_chans[ch].reverb_cc91 = 0u;
                    g_chans[ch].pitch_bend = 8192u;
                    midi_update_chan_vol(st, ch);
                    midi_update_chan_bend(st, ch);
                    break;
                default:
                    break;
            }
            break;
        case 0xC0u: /* Program Change */
            g_chans[ch].program = data1;
            if (ch != 9u) {
                hx_gus_pat_preload(st, data1, 0u, 0u, is_mt32);
            }
            break;
        case 0xE0u: /* Pitch Bend */
            g_chans[ch].pitch_bend = (uint16_t)(((uint16_t)data2 << 7) | (uint16_t)data1);
            midi_update_chan_bend(st, ch);
            break;
        default:
            break;
    }
}

/* GUS 6850 MIDI UART passthrough for HX_MIDI=ext */
HX_NO_SSE void hx_gus_midi_uart_init(uint16_t base) {
    hx_outb((uint16_t)(base + GF1_MIDI_CTRL), 0x03u); /* Master reset */
    hx_udelay_io(160u);
    hx_outb((uint16_t)(base + GF1_MIDI_CTRL), 0x00u); /* TX ready, no IRQ */
}

HX_NO_SSE void hx_gus_midi_uart_tx(uint16_t base, uint8_t byte) {
    for (uint32_t guard = 0u; guard < 20000u; guard++) {
        if (hx_inb((uint16_t)(base + GF1_MIDI_CTRL)) & 0x02u) { /* TDRE */
            hx_outb((uint16_t)(base + GF1_MIDI_DATA), byte);
            return;
        }
        hx_io_wait();
    }
}

/* --- Exported C entrypoints called by hx_irq_stub.asm --- */

HX_NO_SSE uint32_t HX_CDECL hx_gus_midi_reset_c(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->backend != HX_AUDIO_GUS_MAX && st->backend != HX_AUDIO_GUS_GF1) {
        return 0u;
    }

    /* Ensure GF1 master reset/DAC/IRQ enabled */
    hx_gf1_write8(st->gus_base, GF1_GB_RESET, 0x07u);

    hx_gus_mt32_init();
    if (hx_gus_mt32_get_mode() == HX_MIDI_MODE_EXT) {
        hx_gus_midi_uart_init(st->gus_base);
        return 1u;
    }

    hx_gus_pat_init(st);
    hx_gus_midi_all_off(st);
    hx_gus_midi_reset_state_only();
    hx_gus_mt32_reset();

    if (!st->irq_installed) {
        (void)hx_irq_install(st, st->gus_irq);
    }
    return 1u;
}

HX_NO_SSE uint8_t HX_CDECL hx_gus_midi_read_data_c(void) {
    hx_audio_state_t *st = &g_hx_audio;
    if (hx_gus_mt32_get_mode() == HX_MIDI_MODE_EXT &&
        (st->backend == HX_AUDIO_GUS_MAX || st->backend == HX_AUDIO_GUS_GF1)) {
        if (hx_inb((uint16_t)(st->gus_base + GF1_MIDI_CTRL)) & 0x01u) {
            return hx_inb((uint16_t)(st->gus_base + GF1_MIDI_DATA));
        }
    }
    return 0xFEu;
}

HX_NO_SSE void HX_CDECL hx_gus_midi_write_data_c(uint8_t data) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->backend != HX_AUDIO_GUS_MAX && st->backend != HX_AUDIO_GUS_GF1) {
        return;
    }
    if (hx_gus_mt32_get_mode() == HX_MIDI_MODE_EXT) {
        hx_gus_midi_uart_tx(st->gus_base, data);
        return;
    }
    hx_gus_mt32_process_byte(data);
}

HX_NO_SSE void HX_CDECL hx_gus_midi_write_cmd_c(uint8_t cmd) {
    hx_audio_state_t *st = &g_hx_audio;
    if (cmd == 0xFFu) {
        (void)hx_gus_midi_reset_c();
        return;
    }
    /* WINMM/MIDIOUT.ASM sends 0x3F (UART mode) before every first short/long msg */
    if (cmd == 0x3Fu && hx_gus_mt32_get_mode() == HX_MIDI_MODE_EXT &&
        (st->backend == HX_AUDIO_GUS_MAX || st->backend == HX_AUDIO_GUS_GF1)) {
        hx_gus_midi_uart_init(st->gus_base);
    }
}

HX_NO_SSE void HX_CDECL hx_gus_midi_write_short_c(uint32_t msg) {
    hx_audio_state_t *st = &g_hx_audio;
    if (st->backend != HX_AUDIO_GUS_MAX && st->backend != HX_AUDIO_GUS_GF1) {
        return;
    }
    uint8_t status = (uint8_t)(msg & 0xFFu);
    uint8_t data1  = (uint8_t)((msg >> 8) & 0x7Fu);
    uint8_t data2  = (uint8_t)((msg >> 16) & 0x7Fu);

    if (hx_gus_mt32_get_mode() == HX_MIDI_MODE_EXT) {
        uint8_t hi = (uint8_t)(status & 0xF0u);
        hx_gus_midi_uart_tx(st->gus_base, status);
        if (hi != 0xF0u) {
            hx_gus_midi_uart_tx(st->gus_base, data1);
            if (hi != 0xC0u && hi != 0xD0u) {
                hx_gus_midi_uart_tx(st->gus_base, data2);
            }
        }
        return;
    }

    hx_gus_mt32_process_short(status, data1, data2);
}
