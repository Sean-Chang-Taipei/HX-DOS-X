#include "dsound_mix.h"

/* 101-entry dB attenuation -> Q15 linear gain table: 10^(-dB / 20) * 32768 */
static const uint16_t g_db_to_q15[101] = {
    32768u, 29205u, 26029u, 23198u, 20675u, 18427u, 16423u, 14637u, 13045u, 11627u, /*   0.. -9 dB */
    10362u,  9235u,  8231u,  7336u,  6538u,  5827u,  5193u,  4629u,  4125u,  3677u, /* -10..-19 dB */
     3277u,  2920u,  2603u,  2320u,  2068u,  1843u,  1642u,  1464u,  1305u,  1163u, /* -20..-29 dB */
     1036u,   924u,   823u,   734u,   654u,   583u,   519u,   463u,   413u,   368u, /* -30..-39 dB */
      328u,   292u,   260u,   232u,   207u,   184u,   164u,   146u,   130u,   116u, /* -40..-49 dB */
      104u,    92u,    82u,    73u,    65u,    58u,    52u,    46u,    41u,    37u, /* -50..-59 dB */
       33u,    29u,    26u,    23u,    21u,    18u,    16u,    15u,    13u,    12u, /* -60..-69 dB */
       10u,     9u,     8u,     7u,     7u,     6u,     5u,     5u,     4u,     4u, /* -70..-79 dB */
        3u,     3u,     3u,     2u,     2u,     2u,     2u,     1u,     1u,     1u, /* -80..-89 dB */
        1u,     1u,     1u,     1u,     1u,     1u,     1u,     0u,     0u,     0u, /* -90..-99 dB */
        0u                                                                           /* -100 dB     */
};

/* Static 8 KB accumulators (16-byte aligned for Katmai SSE1) */
static int32_t g_acc_i32[HX_DS_CHUNK_FRAMES * 2u];
static float   g_acc_f32[HX_DS_CHUNK_FRAMES * 2u] __attribute__((aligned(16)));

HX_NO_SSE static uint32_t ds_parse_dkrnl32_flags(void) {
    char buf[32];
    uint32_t len = GetEnvironmentVariableA("DKRNL32", buf, sizeof(buf));
    if (len == 0u || len >= sizeof(buf)) {
        return 0u;
    }
    buf[len] = '\0';
    uint32_t v = 0u;
    for (uint32_t i = 0u; buf[i] >= '0' && buf[i] <= '9'; i++) {
        v = v * 10u + (uint32_t)(buf[i] - '0');
    }
    return v;
}

HX_NO_SSE uint8_t hx_ds_detect_sse1(void) {
    if (ds_parse_dkrnl32_flags() & 0x0200u) { /* HX_DKF_NOSSE */
        return 0u;
    }
    char opt[16];
    uint32_t olen = GetEnvironmentVariableA("HX_DSOUND_NOSSE", opt, sizeof(opt));
    if (olen > 0u && opt[0] == '1') {
        return 0u;
    }
    if (!hx_has_cpuid()) {
        return 0u;
    }
    uint32_t eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
    hx_cpuid(0u, &eax, &ebx, &ecx, &edx);
    if (eax < 1u) {
        return 0u;
    }
    hx_cpuid(1u, &eax, &ebx, &ecx, &edx);
    /* Require both FXSR (bit 24) and SSE1 (bit 25) */
    return ((edx & (1u << 24)) && (edx & (1u << 25))) ? 1u : 0u;
}

HX_NO_SSE static uint32_t ds_mb_to_q15(int32_t mb) {
    if (mb >= 0) return 32768u;
    if (mb <= -10000) return 0u;
    uint32_t att = (uint32_t)(-mb);
    uint32_t db  = att / 100u;
    uint32_t rem = att - db * 100u;
    uint32_t g0  = g_db_to_q15[db];
    uint32_t g1  = g_db_to_q15[db + 1u];
    return g0 - (((g0 - g1) * rem) / 100u);
}

HX_NO_SSE void hx_ds_recalc_gains(hx_dsb_t *b) {
    int32_t att_l = b->volume_mb;
    int32_t att_r = b->volume_mb;
    if (b->pan_mb < 0) {
        att_r += b->pan_mb; /* attenuate right */
    } else if (b->pan_mb > 0) {
        att_l -= b->pan_mb; /* attenuate left */
    }
    b->gain_l_q15 = ds_mb_to_q15(att_l);
    b->gain_r_q15 = ds_mb_to_q15(att_r);
}

HX_NO_SSE static void ds_check_notifies(hx_dsb_t *b,
                                        uint32_t old_byte_pos,
                                        uint32_t new_byte_pos,
                                        uint8_t  wrapped) {
    if (b->notify_count == 0u || !b->notifies) {
        return;
    }
    for (uint32_t i = 0u; i < b->notify_count; i++) {
        uint32_t off = b->notifies[i].dwOffset;
        void    *hev = b->notifies[i].hEventNotify;
        if (off == HX_DSBPN_OFFSETSTOP || !hev) {
            continue;
        }
        uint8_t hit = 0u;
        if (!wrapped) {
            hit = (off >= old_byte_pos && off < new_byte_pos) ? 1u : 0u;
        } else {
            hit = (off >= old_byte_pos || off < new_byte_pos) ? 1u : 0u;
        }
        if (hit) {
            (void)SetEvent(hev);
        }
    }
}

HX_NO_SSE static void ds_read_frame_i32(const uint8_t *pcm,
                                        uint32_t idx,
                                        uint16_t ch,
                                        uint16_t bits,
                                        int32_t *out_l,
                                        int32_t *out_r) {
    if (bits == 16u) {
        const int16_t *s16 = (const int16_t *)pcm;
        if (ch == 2u) {
            *out_l = (int32_t)s16[idx * 2u];
            *out_r = (int32_t)s16[idx * 2u + 1u];
        } else {
            int32_t v = (int32_t)s16[idx];
            *out_l = v;
            *out_r = v;
        }
    } else {
        if (ch == 2u) {
            *out_l = ((int32_t)pcm[idx * 2u] - 128) << 8;
            *out_r = ((int32_t)pcm[idx * 2u + 1u] - 128) << 8;
        } else {
            int32_t v = ((int32_t)pcm[idx] - 128) << 8;
            *out_l = v;
            *out_r = v;
        }
    }
}

/* ============================================================================
 * 386 Integer Fallback Path (HX_NO_SSE — used when NOSSE or non-16b-stereo)
 * ============================================================================ */

HX_NO_SSE static void ds_mix_buffer_i32(hx_dsb_t *b,
                                        int32_t *acc,
                                        uint32_t out_frames,
                                        uint32_t out_rate) {
    if (!b->playing || !b->pcm || !b->pcm->data || b->pcm->size == 0u || out_rate == 0u) {
        return;
    }
    uint16_t ch   = b->wfx.nChannels;
    uint16_t bits = b->wfx.wBitsPerSample;
    uint32_t fb   = (uint32_t)b->wfx.nBlockAlign;
    if (fb == 0u) {
        fb = (uint32_t)ch * (uint32_t)(bits >> 3);
    }
    if (fb == 0u) return;

    uint32_t total_frames = b->pcm->size / fb;
    if (total_frames == 0u) return;

    uint32_t step_fp16 = (uint32_t)hx_udiv64_32(
        ((uint64_t)b->freq_hz << 16) + (out_rate >> 1),
        out_rate
    );
    uint64_t pos_fp16   = b->pos_fp16;
    uint64_t total_fp16 = (uint64_t)total_frames << 16;
    uint32_t old_byte   = (uint32_t)(pos_fp16 >> 16) * fb;
    uint8_t  wrapped    = 0u;
    uint8_t  stopped    = 0u;
    uint32_t gl = b->gain_l_q15;
    uint32_t gr = b->gain_r_q15;
    const uint8_t *data = b->pcm->data;

    for (uint32_t i = 0u; i < out_frames; i++) {
        if (pos_fp16 >= total_fp16) {
            if (b->looping) {
                while (pos_fp16 >= total_fp16) {
                    pos_fp16 -= total_fp16;
                }
                wrapped = 1u;
            } else {
                stopped = 1u;
                break;
            }
        }
        uint32_t idx  = (uint32_t)(pos_fp16 >> 16);
        uint32_t frac = (uint32_t)(pos_fp16 & 0xFFFFu);
        uint32_t nxt  = idx + 1u;
        if (nxt >= total_frames) {
            nxt = b->looping ? 0u : (total_frames - 1u);
        }

        int32_t l0, r0, l1, r1;
        ds_read_frame_i32(data, idx, ch, bits, &l0, &r0);
        if (frac != 0u) {
            ds_read_frame_i32(data, nxt, ch, bits, &l1, &r1);
            l0 += (int32_t)(((int64_t)(l1 - l0) * (int32_t)frac) >> 16);
            r0 += (int32_t)(((int64_t)(r1 - r0) * (int32_t)frac) >> 16);
        }

        acc[i * 2u]      += (int32_t)(((int64_t)l0 * (int32_t)gl) >> 15);
        acc[i * 2u + 1u] += (int32_t)(((int64_t)r0 * (int32_t)gr) >> 15);
        pos_fp16 += step_fp16;
    }

    if (stopped) {
        b->pos_fp16 = 0u;
        b->playing  = 0u;
        ds_check_notifies(b, old_byte, b->pcm->size, 0u);
        hx_dsb_fire_stop_notifies(b);
    } else {
        if (pos_fp16 >= total_fp16 && b->looping) {
            while (pos_fp16 >= total_fp16) pos_fp16 -= total_fp16;
            wrapped = 1u;
        }
        uint32_t new_byte = (uint32_t)(pos_fp16 >> 16) * fb;
        b->pos_fp16 = pos_fp16;
        ds_check_notifies(b, old_byte, new_byte, wrapped);
    }
}

HX_NO_SSE static void ds_finalize_i32(const int32_t *acc,
                                      uint8_t *out,
                                      uint32_t frames,
                                      const HX_WAVEFORMATEX *wfx) {
    if (wfx->wBitsPerSample == 16u) {
        int16_t *dst = (int16_t *)out;
        if (wfx->nChannels == 2u) {
            for (uint32_t i = 0u; i < frames * 2u; i++) {
                int32_t v = acc[i];
                if (v > 32767) v = 32767;
                else if (v < -32768) v = -32768;
                dst[i] = (int16_t)v;
            }
        } else {
            for (uint32_t i = 0u; i < frames; i++) {
                int32_t v = (acc[i * 2u] + acc[i * 2u + 1u]) >> 1;
                if (v > 32767) v = 32767;
                else if (v < -32768) v = -32768;
                dst[i] = (int16_t)v;
            }
        }
    } else {
        if (wfx->nChannels == 2u) {
            for (uint32_t i = 0u; i < frames * 2u; i++) {
                int32_t v = (acc[i] >> 8) + 128;
                if (v > 255) v = 255;
                else if (v < 0) v = 0;
                out[i] = (uint8_t)v;
            }
        } else {
            for (uint32_t i = 0u; i < frames; i++) {
                int32_t v = (((acc[i * 2u] + acc[i * 2u + 1u]) >> 1) >> 8) + 128;
                if (v > 255) v = 255;
                else if (v < 0) v = 0;
                out[i] = (uint8_t)v;
            }
        }
    }
}

HX_NO_SSE static void ds_mix_chunk_i32(hx_dsobj_t *ds, uint8_t *out, uint32_t chunk_bytes) {
    uint32_t fb = (uint32_t)ds->primary_wfx.nBlockAlign;
    if (fb == 0u) fb = 4u;
    uint32_t frames = chunk_bytes / fb;
    if (frames > HX_DS_CHUNK_FRAMES) frames = HX_DS_CHUNK_FRAMES;

    for (uint32_t i = 0u; i < frames * 2u; i++) {
        g_acc_i32[i] = 0;
    }
    for (uint32_t s = 0u; s < HX_DS_MAX_BUFFERS; s++) {
        hx_dsb_t *b = ds->buffers[s];
        if (b && !b->is_primary && b->playing) {
            ds_mix_buffer_i32(b, g_acc_i32, frames, ds->primary_wfx.nSamplesPerSec);
        }
    }
    ds_finalize_i32(g_acc_i32, out, frames, &ds->primary_wfx);
}

/* ============================================================================
 * Katmai SSE1 + MMX Hot Path (HX_TARGET_SSE1, STRICTLY ZERO SSE2)
 * Only entered when FXSR + SSE1 verified and NOSSE is NOT set.
 * ============================================================================ */

HX_TARGET_SSE1 static void ds_zero_f32_sse1(float *acc, uint32_t nfloats) {
    uint32_t vecs = nfloats >> 2;
    __asm__ volatile(
        "xorps %%xmm0, %%xmm0\n\t"
        "1:\n\t"
        "movaps %%xmm0, (%0)\n\t"
        "addl $16, %0\n\t"
        "decl %1\n\t"
        "jnz 1b\n\t"
        : "+r"(acc), "+r"(vecs)
        :
        : "xmm0", "cc", "memory"
    );
}

/* Pure Katmai SSE1+MMX 1:1 16-bit stereo accumulate: 2 stereo frames / iter */
HX_TARGET_SSE1 static void ds_acc_1to1_s16_stereo_sse1(float *acc,
                                                       const int16_t *src,
                                                       uint32_t pairs,
                                                       const float gain4[4]) {
    if (pairs == 0u) return;
    __asm__ volatile(
        "movups (%3), %%xmm7\n\t"
        "pxor %%mm3, %%mm3\n\t"
        "1:\n\t"
        "movq (%1), %%mm0\n\t"
        "movq %%mm0, %%mm1\n\t"
        "movq %%mm3, %%mm2\n\t"
        "pcmpgtw %%mm0, %%mm2\n\t"
        "punpcklwd %%mm2, %%mm0\n\t"
        "punpckhwd %%mm2, %%mm1\n\t"
        "cvtpi2ps %%mm1, %%xmm0\n\t"
        "movlhps %%xmm0, %%xmm0\n\t"
        "cvtpi2ps %%mm0, %%xmm0\n\t"
        "mulps %%xmm7, %%xmm0\n\t"
        "addps (%0), %%xmm0\n\t"
        "movaps %%xmm0, (%0)\n\t"
        "addl $8, %1\n\t"
        "addl $16, %0\n\t"
        "decl %2\n\t"
        "jnz 1b\n\t"
        "emms\n\t"
        : "+r"(acc), "+r"(src), "+r"(pairs)
        : "r"(gain4)
        : "xmm0", "xmm7", "mm0", "mm1", "mm2", "mm3", "cc", "memory"
    );
}

/* Pure Katmai SSE1+MMX clamp & pack float stereo -> int16 stereo: 2 frames / iter */
HX_TARGET_SSE1 static void ds_finalize_s16_stereo_sse1(const float *acc,
                                                       int16_t *out,
                                                       uint32_t frames) {
    static const float kMin4[4] __attribute__((aligned(16))) = { -32768.0f, -32768.0f, -32768.0f, -32768.0f };
    static const float kMax4[4] __attribute__((aligned(16))) = {  32767.0f,  32767.0f,  32767.0f,  32767.0f };
    uint32_t pairs = frames >> 1;
    if (pairs == 0u) return;

    __asm__ volatile(
        "movaps (%3), %%xmm6\n\t"
        "movaps (%4), %%xmm7\n\t"
        "1:\n\t"
        "movaps (%0), %%xmm0\n\t"
        "maxps %%xmm6, %%xmm0\n\t"
        "minps %%xmm7, %%xmm0\n\t"
        "cvtps2pi %%xmm0, %%mm0\n\t"
        "movhlps %%xmm0, %%xmm1\n\t"
        "cvtps2pi %%xmm1, %%mm1\n\t"
        "packssdw %%mm1, %%mm0\n\t"
        "movq %%mm0, (%1)\n\t"
        "addl $16, %0\n\t"
        "addl $8, %1\n\t"
        "decl %2\n\t"
        "jnz 1b\n\t"
        "emms\n\t"
        : "+r"(acc), "+r"(out), "+r"(pairs)
        : "r"(kMin4), "r"(kMax4)
        : "xmm0", "xmm1", "xmm6", "xmm7", "mm0", "mm1", "cc", "memory"
    );
}

HX_TARGET_SSE1 static void ds_mix_buffer_f32_sse1(hx_dsb_t *b,
                                                  float *acc,
                                                  uint32_t out_frames,
                                                  uint32_t out_rate) {
    if (!b->playing || !b->pcm || !b->pcm->data || b->pcm->size == 0u || out_rate == 0u) {
        return;
    }
    uint16_t ch   = b->wfx.nChannels;
    uint16_t bits = b->wfx.wBitsPerSample;
    uint32_t fb   = (uint32_t)b->wfx.nBlockAlign;
    if (fb == 0u) fb = (uint32_t)ch * (uint32_t)(bits >> 3);
    if (fb == 0u) return;

    uint32_t total_frames = b->pcm->size / fb;
    if (total_frames == 0u) return;

    float gl = (float)b->gain_l_q15 * (1.0f / 32768.0f);
    float gr = (float)b->gain_r_q15 * (1.0f / 32768.0f);
    uint32_t old_frame = (uint32_t)(b->pos_fp16 >> 16);
    uint32_t old_byte  = old_frame * fb;

    /* Fast path: 1:1 16-bit stereo with zero resampling */
    if (bits == 16u && ch == 2u && b->freq_hz == out_rate) {
        float gain4[4] __attribute__((aligned(16))) = { gl, gr, gl, gr };
        const int16_t *s16 = (const int16_t *)b->pcm->data;
        uint32_t cur = old_frame;
        uint32_t rem = out_frames;
        uint32_t dst_off = 0u;
        uint8_t  wrapped = 0u;
        uint8_t  stopped = 0u;

        while (rem > 0u) {
            if (cur >= total_frames) {
                if (b->looping) {
                    cur = 0u;
                    wrapped = 1u;
                } else {
                    stopped = 1u;
                    break;
                }
            }
            uint32_t run = total_frames - cur;
            if (run > rem) run = rem;
            uint32_t pairs = run >> 1;
            if (pairs > 0u) {
                ds_acc_1to1_s16_stereo_sse1(&acc[dst_off * 2u], &s16[cur * 2u], pairs, gain4);
                uint32_t done = pairs << 1;
                cur += done;
                dst_off += done;
                rem -= done;
            }
            if (rem > 0u && cur < total_frames && (run & 1u)) {
                acc[dst_off * 2u]      += (float)s16[cur * 2u] * gl;
                acc[dst_off * 2u + 1u] += (float)s16[cur * 2u + 1u] * gr;
                cur++;
                dst_off++;
                rem--;
            }
        }
        if (stopped) {
            b->pos_fp16 = 0u;
            b->playing  = 0u;
            ds_check_notifies(b, old_byte, b->pcm->size, 0u);
            hx_dsb_fire_stop_notifies(b);
        } else {
            if (cur >= total_frames && b->looping) {
                cur = 0u;
                wrapped = 1u;
            }
            b->pos_fp16 = (uint64_t)cur << 16;
            ds_check_notifies(b, old_byte, cur * fb, wrapped);
        }
        return;
    }

    /* Resampled / 8-bit / mono SSE1 float linear-interpolation path */
    uint32_t step_fp16 = (uint32_t)hx_udiv64_32(
        ((uint64_t)b->freq_hz << 16) + (out_rate >> 1),
        out_rate
    );
    uint64_t pos_fp16   = b->pos_fp16;
    uint64_t total_fp16 = (uint64_t)total_frames << 16;
    uint8_t  wrapped    = 0u;
    uint8_t  stopped    = 0u;
    const uint8_t *data = b->pcm->data;

    for (uint32_t i = 0u; i < out_frames; i++) {
        if (pos_fp16 >= total_fp16) {
            if (b->looping) {
                while (pos_fp16 >= total_fp16) pos_fp16 -= total_fp16;
                wrapped = 1u;
            } else {
                stopped = 1u;
                break;
            }
        }
        uint32_t idx  = (uint32_t)(pos_fp16 >> 16);
        uint32_t frac = (uint32_t)(pos_fp16 & 0xFFFFu);
        uint32_t nxt  = idx + 1u;
        if (nxt >= total_frames) nxt = b->looping ? 0u : (total_frames - 1u);

        int32_t l0, r0, l1, r1;
        ds_read_frame_i32(data, idx, ch, bits, &l0, &r0);
        float fl = (float)l0;
        float fr = (float)r0;
        if (frac != 0u) {
            ds_read_frame_i32(data, nxt, ch, bits, &l1, &r1);
            float t = (float)frac * (1.0f / 65536.0f);
            fl += ((float)l1 - fl) * t;
            fr += ((float)r1 - fr) * t;
        }
        acc[i * 2u]      += fl * gl;
        acc[i * 2u + 1u] += fr * gr;
        pos_fp16 += step_fp16;
    }

    if (stopped) {
        b->pos_fp16 = 0u;
        b->playing  = 0u;
        ds_check_notifies(b, old_byte, b->pcm->size, 0u);
        hx_dsb_fire_stop_notifies(b);
    } else {
        if (pos_fp16 >= total_fp16 && b->looping) {
            while (pos_fp16 >= total_fp16) pos_fp16 -= total_fp16;
            wrapped = 1u;
        }
        b->pos_fp16 = pos_fp16;
        ds_check_notifies(b, old_byte, (uint32_t)(pos_fp16 >> 16) * fb, wrapped);
    }
}

HX_TARGET_SSE1 static void ds_mix_chunk_sse1(hx_dsobj_t *ds, uint8_t *out, uint32_t chunk_bytes) {
    uint32_t frames = chunk_bytes >> 2; /* 16-bit stereo */
    if (frames > HX_DS_CHUNK_FRAMES) frames = HX_DS_CHUNK_FRAMES;
    frames &= ~1u; /* even count for SSE1 2-frame packing */

    ds_zero_f32_sse1(g_acc_f32, frames * 2u);
    for (uint32_t s = 0u; s < HX_DS_MAX_BUFFERS; s++) {
        hx_dsb_t *b = ds->buffers[s];
        if (b && !b->is_primary && b->playing) {
            ds_mix_buffer_f32_sse1(b, g_acc_f32, frames, ds->primary_wfx.nSamplesPerSec);
        }
    }
    ds_finalize_s16_stereo_sse1(g_acc_f32, (int16_t *)out, frames);
}

/* ============================================================================
 * Top-level Chunk Mixer Dispatch (called by Ring-3 mixer thread)
 * ============================================================================ */

HX_NO_SSE void hx_ds_mix_chunk(hx_dsobj_t *ds, uint8_t *out_bytes, uint32_t chunk_bytes) {
    EnterCriticalSection(ds->cs_storage);

    /* Direct write-primary compatibility path */
    if (ds->coop_level == HX_DSSCL_WRITEPRIMARY && ds->primary_buf &&
        ds->primary_buf->playing && ds->primary_buf->pcm && ds->primary_buf->pcm->data) {
        hx_dsb_t *pb = ds->primary_buf;
        uint32_t psize = pb->pcm->size;
        uint32_t pos = (uint32_t)(pb->pos_fp16 >> 16);
        if (psize > 0u) {
            if (pos >= psize) pos %= psize;
            uint32_t rem = chunk_bytes;
            uint8_t *dst = out_bytes;
            while (rem > 0u) {
                uint32_t n = psize - pos;
                if (n > rem) n = rem;
                hx_ds_copy_bytes(dst, pb->pcm->data + pos, n);
                dst += n;
                rem -= n;
                pos += n;
                if (pos >= psize) pos = 0u;
            }
            pb->pos_fp16 = (uint64_t)pos << 16;
            LeaveCriticalSection(ds->cs_storage);
            return;
        }
    }

    if (ds->sse1_enabled && ds->primary_wfx.wBitsPerSample == 16u &&
        ds->primary_wfx.nChannels == 2u) {
        ds_mix_chunk_sse1(ds, out_bytes, chunk_bytes);
    } else {
        ds_mix_chunk_i32(ds, out_bytes, chunk_bytes);
    }

    LeaveCriticalSection(ds->cs_storage);
}
