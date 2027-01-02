#include "gus_midi.h"

/* Built-in fallback waveforms (100 samples @ 44100 Hz -> root 441 Hz, <3 KB total) */
#define HX_WAVE_CYC_SAMPLES   100u
#define HX_WAVE_PERC_SAMPLES  1024u

static const int16_t g_builtin_sine100[HX_WAVE_CYC_SAMPLES] = {
        0,   2057,   4107,   6140,   8149,  10126,  12062,  13952,  15786,  17557,
    19260,  20886,  22431,  23886,  25247,  26509,  27666,  28714,  29648,  30466,
    31163,  31738,  32187,  32509,  32702,  32767,  32702,  32509,  32187,  31738,
    31163,  30466,  29648,  28714,  27666,  26509,  25247,  23886,  22431,  20886,
    19260,  17557,  15786,  13952,  12062,  10126,   8149,   6140,   4107,   2057,
        0,  -2057,  -4107,  -6140,  -8149, -10126, -12062, -13952, -15786, -17557,
   -19260, -20886, -22431, -23886, -25247, -26509, -27666, -28714, -29648, -30466,
   -31163, -31738, -32187, -32509, -32702, -32767, -32702, -32509, -32187, -31738,
   -31163, -30466, -29648, -28714, -27666, -26509, -25247, -23886, -22431, -20886,
   -19260, -17557, -15786, -13952, -12062, -10126,  -8149,  -6140,  -4107,  -2057
};

/* Patch cache & bank allocator state */
static hx_gus_patch_slot_t g_slots[HX_GUS_MAX_PATCH_SLOTS];
static uint32_t g_use_tick = 1u;
static uint8_t  g_num_banks = 1u;
static uint32_t g_bank_base[HX_GUS_MAX_BANKS];
static uint32_t g_bank_limit[HX_GUS_MAX_BANKS];
static uint8_t  g_pat_initialized = 0u;

/* Config tables (up to 32-char relative/base patch names) */
#define HX_PAT_NAME_LEN  32u
#define HX_DRUM_BASE     27u
#define HX_DRUM_COUNT    64u

static char    g_ultra_dir[128];
static char    g_mt32_dir[128];
static char    g_gm_mel[128][HX_PAT_NAME_LEN];
static char    g_gm_drum[HX_DRUM_COUNT][HX_PAT_NAME_LEN];
static char    g_mt32_mel[128][HX_PAT_NAME_LEN];
static char    g_mt32_drum[HX_DRUM_COUNT][HX_PAT_NAME_LEN];
static uint8_t g_has_gm_cfg   = 0u;
static uint8_t g_has_mt32_cfg = 0u;

/* Shared 4 KB static file I/O chunk buffer (zero heap) */
static uint8_t g_io_buf[4096];

/* Minimal freestanding string helpers */
HX_NO_SSE static void pat_strcpy_n(char *dst, const char *src, uint32_t max_len) {
    uint32_t i = 0u;
    if (max_len == 0u) return;
    while (i + 1u < max_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

HX_NO_SSE static void pat_zero(void *ptr, uint32_t bytes) {
    uint8_t *p = (uint8_t *)ptr;
    for (uint32_t i = 0u; i < bytes; i++) p[i] = 0u;
}

HX_NO_SSE static void pat_dirname(const char *path, char *out, uint32_t out_sz) {
    uint32_t last_sep = 0u;
    uint8_t  found = 0u;
    for (uint32_t i = 0u; path[i] != '\0'; i++) {
        if (path[i] == '\\' || path[i] == '/') {
            last_sep = i;
            found = 1u;
        }
    }
    if (!found) {
        out[0] = '\0';
        return;
    }
    if (last_sep + 1u >= out_sz) {
        last_sep = out_sz - 2u;
    }
    for (uint32_t i = 0u; i < last_sep; i++) {
        out[i] = path[i];
    }
    out[last_sep] = '\0';
}

HX_NO_SSE static void pat_join_path(char *out, uint32_t out_sz,
                                    const char *dir, const char *name,
                                    const char *ext) {
    uint32_t pos = 0u;
    if (dir && dir[0] != '\0') {
        while (pos + 1u < out_sz && dir[pos] != '\0') {
            out[pos] = dir[pos];
            pos++;
        }
        if (pos > 0u && out[pos - 1u] != '\\' && out[pos - 1u] != '/' && pos + 1u < out_sz) {
            out[pos++] = '\\';
        }
    }
    uint8_t has_dot = 0u;
    for (uint32_t i = 0u; pos + 1u < out_sz && name[i] != '\0'; i++) {
        if (name[i] == '.') has_dot = 1u;
        out[pos++] = name[i];
    }
    if (ext && !has_dot) {
        for (uint32_t i = 0u; pos + 1u < out_sz && ext[i] != '\0'; i++) {
            out[pos++] = ext[i];
        }
    }
    out[pos] = '\0';
}

HX_NO_SSE static int32_t pat_memeq(const char *a, const char *b, uint32_t n) {
    for (uint32_t i = 0u; i < n; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

/* Parse a simple integer in decimal; returns 0 if no digits */
HX_NO_SSE static int32_t pat_parse_int(const char **pp, int32_t *out_val) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p < '0' || *p > '9') return 0;
    int32_t v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        p++;
    }
    *pp = p;
    *out_val = v;
    return 1;
}

/*
 * Case-insensitive substring helper (freestanding, no CRT)
 */
HX_NO_SSE static int32_t pat_contains_ci(const char *hay, const char *needle) {
    for (uint32_t i = 0u; hay[i] != '\0'; i++) {
        uint32_t j = 0u;
        while (needle[j] != '\0' && hay[i + j] != '\0' &&
               hx_tolower_ascii((uint8_t)hay[i + j]) == hx_tolower_ascii((uint8_t)needle[j])) {
            j++;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

HX_NO_SSE static int32_t pat_starts_ci(const char *s, const char *prefix) {
    uint32_t i = 0u;
    while (prefix[i] != '\0') {
        if (hx_tolower_ascii((uint8_t)s[i]) != hx_tolower_ascii((uint8_t)prefix[i])) {
            return 0;
        }
        i++;
    }
    return 1;
}

HX_NO_SSE static void pat_strip_trailing_sep(char *dir) {
    uint32_t n = 0u;
    while (dir[n] != '\0') n++;
    while (n > 0u && (dir[n - 1u] == ' ' || dir[n - 1u] == '\t')) {
        dir[--n] = '\0';
    }
    while (n > 3u && (dir[n - 1u] == '\\' || dir[n - 1u] == '/')) {
        dir[--n] = '\0';
    }
}

/*
 * Parse Gravis 4.11 ULTRASND.INI, MIDI\DEFAULT.CFG, or Timidity-style MT32.CFG:
 *   - INI sections: [Melodic Bank 0] / [Drum Bank 0] / PatchDir=<dir> / <idx>=<pat>
 *   - Gravis DEFAULT.CFG: 1..128 melodic + begin_multipatch/end_multipatch drums
 *   - Timidity/MT32.CFG: bank 0 / drumset 0 / dir <dir> / <idx> <pat>
 */
HX_NO_SSE static int32_t pat_load_cfg_file(const char *cfg_path,
                                           char mel_tbl[128][HX_PAT_NAME_LEN],
                                           char drum_tbl[HX_DRUM_COUNT][HX_PAT_NAME_LEN],
                                           char *out_dir,
                                           uint32_t out_dir_sz) {
    void *hf = CreateFileA(cfg_path, HX_GENERIC_READ, HX_FILE_SHARE_READ,
                           HX_NULL, HX_OPEN_EXISTING, HX_FILE_ATTRIBUTE_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) {
        return 0;
    }

    char line[160];
    char mel_128[HX_PAT_NAME_LEN];
    mel_128[0] = '\0';
    uint32_t line_len = 0u;
    uint8_t  in_drum = 0u;
    uint8_t  active_bank = 1u;
    uint8_t  is_ini = 0u;
    uint8_t  saw_128 = 0u;
    uint32_t entries = 0u;

    for (;;) {
        uint32_t nread = 0u;
        HX_BOOL ok = ReadFile(hf, g_io_buf, sizeof(g_io_buf), &nread, HX_NULL);
        if (!ok || nread == 0u) {
            break;
        }
        for (uint32_t i = 0u; i <= nread; i++) {
            uint8_t ch = (i < nread) ? g_io_buf[i] : '\n';
            if (ch == '\r') continue;
            if (ch != '\n') {
                if (line_len + 1u < sizeof(line)) {
                    line[line_len++] = (char)ch;
                }
                continue;
            }
            line[line_len] = '\0';
            line_len = 0u;

            /* Strip trailing comment */
            char *cmt = line;
            while (*cmt != '\0') {
                if (*cmt == '#' || *cmt == ';') { *cmt = '\0'; break; }
                cmt++;
            }

            const char *p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '\0') continue;

            /* INI section headers: [Melodic Bank 0], [Drum Bank 0], etc. */
            if (*p == '[') {
                is_ini = 1u;
                if (pat_contains_ci(p, "melodic bank 0") || pat_contains_ci(p, "melodic patches")) {
                    in_drum = 0u;
                    active_bank = 1u;
                } else if (pat_contains_ci(p, "drum bank 0") || pat_contains_ci(p, "drum patches")) {
                    in_drum = 1u;
                    active_bank = 1u;
                } else {
                    active_bank = 0u;
                }
                continue;
            }

            /* INI PatchDir=... */
            if (pat_starts_ci(p, "patchdir=")) {
                is_ini = 1u;
                if (active_bank || out_dir[0] == '\0') {
                    pat_strcpy_n(out_dir, p + 9, out_dir_sz);
                    pat_strip_trailing_sep(out_dir);
                }
                continue;
            }

            /* Gravis DEFAULT.CFG multipatch / override blocks */
            if (pat_contains_ci(p, "begin_multipatch")) {
                in_drum = 1u;
                active_bank = 1u;
                continue;
            }
            if (pat_contains_ci(p, "override_patch")) {
                active_bank = 0u;
                continue;
            }
            if (pat_starts_ci(p, "end_multipatch")) {
                in_drum = 0u;
                active_bank = 1u;
                continue;
            }

            if (pat_starts_ci(p, "bank") && (p[4] == ' ' || p[4] == '\t')) {
                const char *q = p + 5;
                int32_t bn = 0;
                if (pat_parse_int(&q, &bn)) {
                    in_drum = 0u;
                    active_bank = (bn == 0) ? 1u : 0u;
                }
                continue;
            }
            if (pat_starts_ci(p, "drum")) {
                const char *q = p;
                while (*q && *q != ' ' && *q != '\t') q++;
                int32_t dn = 0;
                if (pat_parse_int(&q, &dn)) {
                    in_drum = 1u;
                    active_bank = (dn == 0) ? 1u : 0u;
                }
                continue;
            }
            if (pat_starts_ci(p, "dir") && (p[3] == ' ' || p[3] == '\t')) {
                const char *q = p + 4;
                while (*q == ' ' || *q == '\t') q++;
                if (*q != '\0') {
                    pat_strcpy_n(out_dir, q, out_dir_sz);
                    pat_strip_trailing_sep(out_dir);
                }
                continue;
            }

            if (!active_bank) continue;

            int32_t idx = 0;
            if (!pat_parse_int(&p, &idx)) continue;
            while (*p == ' ' || *p == '\t' || *p == '=') {
                if (*p == '=') is_ini = 1u;
                p++;
            }
            if (*p == '\0') continue;

            /* Extract token up to whitespace or comma */
            char tok[HX_PAT_NAME_LEN];
            uint32_t tl = 0u;
            while (tl + 1u < HX_PAT_NAME_LEN && *p != '\0' &&
                   *p != ' ' && *p != '\t' && *p != ',') {
                tok[tl++] = *p++;
            }
            tok[tl] = '\0';
            if (tl == 0u) continue;

            if (in_drum) {
                if (idx >= (int32_t)HX_DRUM_BASE && idx < (int32_t)(HX_DRUM_BASE + HX_DRUM_COUNT)) {
                    pat_strcpy_n(drum_tbl[idx - (int32_t)HX_DRUM_BASE], tok, HX_PAT_NAME_LEN);
                    entries++;
                }
            } else if (idx >= 0 && idx < 128) {
                pat_strcpy_n(mel_tbl[idx], tok, HX_PAT_NAME_LEN);
                entries++;
            } else if (idx == 128 && !is_ini) {
                pat_strcpy_n(mel_128, tok, HX_PAT_NAME_LEN);
                saw_128 = 1u;
                entries++;
            }
        }
        if (nread < sizeof(g_io_buf)) break;
    }

    CloseHandle(hf);

    /* Gravis 4.11 DEFAULT.CFG uses 1..128 melodic numbering; shift to 0..127 */
    if (!is_ini && saw_128) {
        for (uint32_t k = 0u; k < 127u; k++) {
            pat_strcpy_n(mel_tbl[k], mel_tbl[k + 1u], HX_PAT_NAME_LEN);
        }
        pat_strcpy_n(mel_tbl[127], mel_128, HX_PAT_NAME_LEN);
    }

    if (entries > 0u && out_dir[0] == '\0') {
        pat_dirname(cfg_path, out_dir, out_dir_sz);
    }
    return (entries > 0u) ? 1 : 0;
}

/* Free-gap finder inside a single 256 KB GF1 DRAM bank */
HX_NO_SSE static int32_t pat_find_gap_in_bank(uint8_t bank, uint32_t need_bytes,
                                              uint8_t align2, uint32_t *out_addr) {
    uint32_t cur = g_bank_base[bank];
    uint32_t lim = g_bank_limit[bank];
    if (align2 && (cur & 1u)) cur++;

    for (uint32_t iter = 0u; iter <= HX_GUS_MAX_PATCH_SLOTS; iter++) {
        if (cur + need_bytes > lim) {
            return 0;
        }
        uint32_t end = cur + need_bytes;
        uint8_t  bumped = 0u;
        for (uint32_t s = 0u; s < HX_GUS_MAX_PATCH_SLOTS; s++) {
            if (!g_slots[s].loaded || g_slots[s].bank_idx != bank) continue;
            uint32_t sb = g_slots[s].dram_base;
            uint32_t se = sb + g_slots[s].dram_alloc;
            if (cur < se && end > sb) {
                cur = se;
                if (align2 && (cur & 1u)) cur++;
                bumped = 1u;
                break;
            }
        }
        if (!bumped) {
            *out_addr = cur;
            return 1;
        }
    }
    return 0;
}

/* Evict oldest unused non-builtin slot (optionally restricted to one bank) */
HX_NO_SSE static int32_t pat_evict_lru(int32_t bank_filter) {
    uint32_t eflags = hx_irq_save_cli();
    int32_t  victim = -1;
    uint32_t best_tick = 0xFFFFFFFFu;
    for (uint32_t s = 0u; s < HX_GUS_MAX_PATCH_SLOTS; s++) {
        if (!g_slots[s].loaded || g_slots[s].builtin || g_slots[s].refcount != 0u) continue;
        if (bank_filter >= 0 && (int32_t)g_slots[s].bank_idx != bank_filter) continue;
        if (g_slots[s].last_use < best_tick) {
            best_tick = g_slots[s].last_use;
            victim = (int32_t)s;
        }
    }
    if (victim < 0) {
        hx_irq_restore(eflags);
        return 0;
    }
    g_slots[victim].loaded = 0u;
    g_slots[victim].num_waves = 0u;
    g_slots[victim].dram_alloc = 0u;
    hx_irq_restore(eflags);
    return 1;
}

HX_NO_SSE static int32_t pat_alloc_dram(uint32_t need_bytes, uint8_t align2,
                                        uint8_t *out_bank, uint32_t *out_addr) {
    if (need_bytes == 0u || need_bytes > HX_GUS_BANK_BYTES) {
        return 0;
    }
    /* Prefer higher banks first on GUS MAX / multi-bank to leave Bank 0 roomier */
    for (uint32_t pass = 0u; pass < HX_GUS_MAX_PATCH_SLOTS; pass++) {
        for (int32_t b = (int32_t)g_num_banks - 1; b >= 0; b--) {
            uint32_t addr = 0u;
            if (pat_find_gap_in_bank((uint8_t)b, need_bytes, align2, &addr)) {
                *out_bank = (uint8_t)b;
                *out_addr = addr;
                return 1;
            }
        }
        if (!pat_evict_lru(-1)) {
            break;
        }
    }
    return 0;
}

HX_NO_SSE static int32_t pat_alloc_slot_idx(void) {
    for (uint32_t i = 0u; i < HX_GUS_MAX_PATCH_SLOTS; i++) {
        if (!g_slots[i].loaded) {
            return (int32_t)i;
        }
    }
    if (pat_evict_lru(-1)) {
        for (uint32_t i = 0u; i < HX_GUS_MAX_PATCH_SLOTS; i++) {
            if (!g_slots[i].loaded) {
                return (int32_t)i;
            }
        }
    }
    return -1;
}

#define PAT_PIO_BURST 64u

/*
 * Upload bytes into GF1 DRAM in 64-byte bursts without clobbering GF1_REG_SELECT
 * or colliding with active async GF1 DRAM DMA (IRQ 5/7).
 */
HX_NO_SSE static void pat_gf1_poke_chunk_safe(hx_audio_state_t *st,
                                              uint32_t dram_addr,
                                              const uint8_t *buf,
                                              uint32_t len) {
    uint16_t base = st->gus_base;
    uint32_t off = 0u;

    while (off < len) {
        uint32_t burst = len - off;
        if (burst > PAT_PIO_BURST) burst = PAT_PIO_BURST;

        if (st->backend == HX_AUDIO_GUS_GF1 && st->prepared) {
            uint8_t wrote = 0u;
            for (uint32_t retry = 0u; retry < 8u; retry++) {
                for (uint32_t spin = 0u; spin < 20000u; spin++) {
                    if (*(volatile uint8_t *)&st->gf1_dma_busy == 0u) {
                        break;
                    }
                    hx_io_wait();
                }
                uint32_t eflags = hx_irq_save_cli();
                if (st->gf1_dma_busy == 0u) {
                    for (uint32_t i = 0u; i < burst; i++) {
                        hx_gf1_poke(base, dram_addr + off + i, buf[off + i]);
                    }
                    hx_irq_restore(eflags);
                    wrote = 1u;
                    break;
                }
                hx_irq_restore(eflags);
            }
            if (!wrote) {
                uint32_t eflags = hx_irq_save_cli();
                hx_gf1_pcm_poll_recover(st);
                if (st->gf1_dma_busy == 0u) {
                    for (uint32_t i = 0u; i < burst; i++) {
                        hx_gf1_poke(base, dram_addr + off + i, buf[off + i]);
                    }
                    hx_irq_restore(eflags);
                } else {
                    hx_irq_restore(eflags);
                    for (uint32_t spin = 0u; spin < 20000u; spin++) {
                        if (*(volatile uint8_t *)&st->gf1_dma_busy == 0u) {
                            break;
                        }
                        hx_io_wait();
                    }
                    eflags = hx_irq_save_cli();
                    for (uint32_t i = 0u; i < burst; i++) {
                        hx_gf1_poke(base, dram_addr + off + i, buf[off + i]);
                    }
                    hx_irq_restore(eflags);
                }
            }
        } else {
            uint32_t eflags = hx_irq_save_cli();
            for (uint32_t i = 0u; i < burst; i++) {
                hx_gf1_poke(base, dram_addr + off + i, buf[off + i]);
            }
            hx_irq_restore(eflags);
        }

        off += burst;
    }
}

HX_NO_SSE static void pat_buf_put_s16(uint8_t *dst, uint32_t byte_off, int16_t sample) {
    uint16_t u = (uint16_t)sample;
    dst[byte_off]      = (uint8_t)(u & 0xFFu);
    dst[byte_off + 1u] = (uint8_t)((u >> 8) & 0xFFu);
}

/* Upload 5 compact built-in 16-bit waveforms (<3 KB total, never evicted) */
HX_NO_SSE static void pat_upload_builtins(hx_audio_state_t *st) {
    for (uint8_t id = 0u; id < HX_BUILTIN_COUNT; id++) {
        int32_t idx = pat_alloc_slot_idx();
        if (idx < 0) return;

        uint32_t nsamp = (id == HX_BUILTIN_PERC) ? HX_WAVE_PERC_SAMPLES : HX_WAVE_CYC_SAMPLES;
        uint32_t data_bytes = nsamp * 2u;
        uint32_t alloc_bytes = data_bytes + 4u; /* +1 sample guard, even */
        uint8_t  bank = 0u;
        uint32_t addr = 0u;
        if (!pat_alloc_dram(alloc_bytes, 1u, &bank, &addr)) {
            return;
        }

        int16_t first_s = 0;
        if (id == HX_BUILTIN_PERC) {
            uint16_t lfsr = 0xACE1u;
            for (uint32_t i = 0u; i < nsamp; i++) {
                uint16_t bit = (uint16_t)(((lfsr >> 0) ^ (lfsr >> 2) ^ (lfsr >> 3) ^ (lfsr >> 5)) & 1u);
                lfsr = (uint16_t)((lfsr >> 1) | (bit << 15));
                int32_t amp = (int32_t)((nsamp - i) * 28u); /* linear decay */
                int16_t s = (int16_t)((lfsr & 1u) ? amp : -amp);
                if (i == 0u) first_s = s;
                pat_buf_put_s16(g_io_buf, i * 2u, s);
            }
            pat_buf_put_s16(g_io_buf, data_bytes, 0);
        } else {
            for (uint32_t i = 0u; i < nsamp; i++) {
                int32_t s = 0;
                if (id == HX_BUILTIN_PIANO) {
                    /* Warm harmonic piano/keys */
                    int32_t h1 = g_builtin_sine100[i];
                    int32_t h2 = g_builtin_sine100[(i * 2u) % nsamp];
                    int32_t h3 = g_builtin_sine100[(i * 3u) % nsamp];
                    s = (h1 * 5 + h2 * 2 + h3) / 8;
                } else if (id == HX_BUILTIN_STRING) {
                    /* Rich saw-like strings/brass */
                    int32_t saw = (int32_t)((i * 655u) - 32700);
                    s = (saw * 3 + g_builtin_sine100[i] * 2) / 5;
                } else if (id == HX_BUILTIN_LEAD) {
                    /* Odd-harmonic organ/lead */
                    int32_t sq = (i < (nsamp >> 1)) ? 18000 : -18000;
                    s = (sq + g_builtin_sine100[i] + g_builtin_sine100[(i * 3u) % nsamp] / 2) / 2;
                } else {
                    /* Bass: strong fundamental + 2nd harmonic */
                    int32_t h1 = g_builtin_sine100[i];
                    int32_t h2 = g_builtin_sine100[(i * 2u) % nsamp];
                    s = (h1 * 3 + h2) / 4;
                }
                if (s > 32767) s = 32767;
                if (s < -32768) s = -32768;
                if (i == 0u) first_s = (int16_t)s;
                pat_buf_put_s16(g_io_buf, i * 2u, (int16_t)s);
            }
            /* Wrap guard equals sample 0 for seamless GF1 interpolation */
            pat_buf_put_s16(g_io_buf, data_bytes, first_s);
        }
        pat_gf1_poke_chunk_safe(st, addr, g_io_buf, data_bytes + 2u);

        hx_gus_patch_slot_t *slot = &g_slots[idx];
        pat_zero(slot, sizeof(*slot));
        slot->patch_key  = HX_PATCH_KEY_BUILTIN(id);
        slot->loaded     = 1u;
        slot->builtin    = 1u;
        slot->bank_idx   = bank;
        slot->num_waves  = 1u;
        slot->dram_base  = addr;
        slot->dram_alloc = alloc_bytes;
        slot->last_use   = 0xFFFFFFFFu;

        hx_gus_wave_t *w = &slot->waves[0];
        w->dram_start    = addr;
        w->dram_end      = addr + data_bytes;
        w->loop_start    = addr;
        w->loop_end      = addr + data_bytes;
        w->low_freq_mhz  = 0u;
        w->high_freq_mhz = 20000000u;
        w->is_16bit      = 1u;
        w->balance       = 7u;
        if (id == HX_BUILTIN_PERC) {
            w->sample_rate   = 22050u;
            w->root_freq_mhz = 440000u;
            w->modes         = 0x01u; /* 16-bit signed, one-shot */
        } else {
            w->sample_rate   = 44100u;
            w->root_freq_mhz = 441000u; /* 100 samples/cycle @ 44100 Hz */
            w->modes         = 0x05u;   /* 16-bit signed, looped */
        }
    }
}

/* Load a single GF1PATCH110/100 file from disk into GF1 DRAM via PIO */
HX_NO_SSE static hx_gus_patch_slot_t *pat_load_file(hx_audio_state_t *st,
                                                    uint16_t patch_key,
                                                    const char *path) {
    void *hf = CreateFileA(path, HX_GENERIC_READ, HX_FILE_SHARE_READ,
                           HX_NULL, HX_OPEN_EXISTING, HX_FILE_ATTRIBUTE_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) {
        return HX_NULL;
    }

    hx_pat_header_t hdr;
    hx_pat_instrument_t inst;
    hx_pat_layer_t layer;
    uint32_t nread = 0u;

    if (!ReadFile(hf, &hdr, sizeof(hdr), &nread, HX_NULL) || nread != sizeof(hdr)) {
        CloseHandle(hf);
        return HX_NULL;
    }
    if (!pat_memeq(hdr.header, "GF1PATCH110", 11u) &&
        !pat_memeq(hdr.header, "GF1PATCH100", 11u)) {
        CloseHandle(hf);
        return HX_NULL;
    }
    if (!ReadFile(hf, &inst, sizeof(inst), &nread, HX_NULL) || nread != sizeof(inst) ||
        !ReadFile(hf, &layer, sizeof(layer), &nread, HX_NULL) || nread != sizeof(layer)) {
        CloseHandle(hf);
        return HX_NULL;
    }

    uint8_t nsamples = (layer.samples > 0) ? (uint8_t)layer.samples : 0u;
    if (nsamples == 0u) {
        CloseHandle(hf);
        return HX_NULL;
    }
    if (nsamples > HX_GUS_MAX_WAVES_PER_PATCH) {
        nsamples = HX_GUS_MAX_WAVES_PER_PATCH;
    }

    int32_t slot_idx = pat_alloc_slot_idx();
    if (slot_idx < 0) {
        CloseHandle(hf);
        return HX_NULL;
    }

    /* Pre-scan total DRAM needed for this patch's selected waves */
    hx_pat_sample_t meta[HX_GUS_MAX_WAVES_PER_PATCH];
    uint32_t file_pos[HX_GUS_MAX_WAVES_PER_PATCH];
    uint8_t  downconv[HX_GUS_MAX_WAVES_PER_PATCH];
    uint32_t dram_bytes[HX_GUS_MAX_WAVES_PER_PATCH];
    uint32_t total_alloc = 0u;
    uint8_t  any_16bit = 0u;

    uint32_t cur_off = sizeof(hdr) + sizeof(inst) + sizeof(layer);
    for (uint8_t i = 0u; i < nsamples; i++) {
        if (!ReadFile(hf, &meta[i], sizeof(hx_pat_sample_t), &nread, HX_NULL) ||
            nread != sizeof(hx_pat_sample_t)) {
            nsamples = i;
            break;
        }
        cur_off += sizeof(hx_pat_sample_t);
        file_pos[i] = cur_off;

        uint32_t wsize = (meta[i].wave_size > 0) ? (uint32_t)meta[i].wave_size : 0u;
        uint8_t  is_16 = (meta[i].modes & 0x01u) ? 1u : 0u;
        downconv[i] = 0u;
        if (is_16 && st->gus_dram_kb <= 512u && wsize > 32768u) {
            downconv[i] = 1u;
            dram_bytes[i] = wsize >> 1;
        } else {
            dram_bytes[i] = wsize;
            if (is_16) any_16bit = 1u;
        }
        /* Align each wave + 2-byte guard */
        uint32_t padded = (dram_bytes[i] + 3u) & ~1u;
        total_alloc += padded;

        cur_off += wsize;
        (void)SetFilePointer(hf, (int32_t)cur_off, HX_NULL, HX_FILE_BEGIN);
    }

    if (nsamples == 0u || total_alloc == 0u) {
        CloseHandle(hf);
        return HX_NULL;
    }

    uint8_t  bank = 0u;
    uint32_t base_addr = 0u;
    if (!pat_alloc_dram(total_alloc, any_16bit, &bank, &base_addr)) {
        CloseHandle(hf);
        return HX_NULL;
    }

    hx_gus_patch_slot_t *slot = &g_slots[slot_idx];
    pat_zero(slot, sizeof(*slot));
    slot->patch_key  = patch_key;
    slot->loaded     = 1u;
    slot->builtin    = 0u;
    slot->bank_idx   = bank;
    slot->num_waves  = 0u;
    slot->dram_base  = base_addr;
    slot->dram_alloc = total_alloc;
    slot->last_use   = ++g_use_tick;

    uint32_t cursor = base_addr;

    for (uint8_t i = 0u; i < nsamples; i++) {
        uint32_t file_wsize = (meta[i].wave_size > 0) ? (uint32_t)meta[i].wave_size : 0u;
        if (file_wsize == 0u) continue;

        uint8_t src_16   = (meta[i].modes & 0x01u) ? 1u : 0u;
        uint8_t is_unsig = (meta[i].modes & 0x02u) ? 1u : 0u;
        uint8_t dst_16   = (src_16 && !downconv[i]) ? 1u : 0u;

        (void)SetFilePointer(hf, (int32_t)file_pos[i], HX_NULL, HX_FILE_BEGIN);

        uint32_t w_start = cursor;
        uint32_t written = 0u;
        uint32_t rem = file_wsize;
        while (rem > 0u) {
            uint32_t chunk = (rem > sizeof(g_io_buf)) ? (uint32_t)sizeof(g_io_buf) : rem;
            if (src_16 && (chunk & 1u)) chunk--;
            if (chunk == 0u) break;
            if (!ReadFile(hf, g_io_buf, chunk, &nread, HX_NULL) || nread == 0u) break;

            uint32_t out_len = 0u;
            if (downconv[i]) {
                /* 16-bit LE -> 8-bit signed high byte (in-place compact) */
                for (uint32_t k = 0u; k + 1u < nread; k += 2u) {
                    uint8_t hi = g_io_buf[k + 1u];
                    if (is_unsig) hi ^= 0x80u;
                    g_io_buf[out_len++] = hi;
                }
            } else if (dst_16) {
                out_len = nread & ~1u;
                if (is_unsig) {
                    for (uint32_t k = 0u; k + 1u < out_len; k += 2u) {
                        g_io_buf[k + 1u] ^= 0x80u;
                    }
                }
            } else {
                out_len = nread;
                if (is_unsig) {
                    for (uint32_t k = 0u; k < out_len; k++) {
                        g_io_buf[k] ^= 0x80u;
                    }
                }
            }
            if (out_len > 0u) {
                pat_gf1_poke_chunk_safe(st, w_start + written, g_io_buf, out_len);
                written += out_len;
            }
            rem -= nread;
        }

        /* 2-byte zero guard */
        static const uint8_t zero2[2] = { 0u, 0u };
        pat_gf1_poke_chunk_safe(st, w_start + written, zero2, 2u);

        uint32_t lp_s = (meta[i].start_loop > 0) ? (uint32_t)meta[i].start_loop : 0u;
        uint32_t lp_e = (meta[i].end_loop > 0) ? (uint32_t)meta[i].end_loop : file_wsize;
        if (downconv[i]) {
            lp_s >>= 1;
            lp_e >>= 1;
        }
        if (lp_e > written) lp_e = written;
        if (lp_s >= lp_e) lp_s = 0u;

        hx_gus_wave_t *w = &slot->waves[slot->num_waves++];
        w->dram_start    = w_start;
        w->dram_end      = w_start + written;
        w->loop_start    = w_start + lp_s;
        w->loop_end      = w_start + lp_e;
        w->low_freq_mhz  = (meta[i].low_frequency > 0) ? (uint32_t)meta[i].low_frequency : 0u;
        w->high_freq_mhz = (meta[i].high_frequency > 0) ? (uint32_t)meta[i].high_frequency : 20000000u;
        w->root_freq_mhz = (meta[i].root_frequency > 0) ? (uint32_t)meta[i].root_frequency : 440000u;
        w->sample_rate   = (meta[i].sample_rate > 0u) ? meta[i].sample_rate : 44100u;
        w->modes         = (uint8_t)(downconv[i] ? (meta[i].modes & ~0x03u) : (meta[i].modes & ~0x02u));
        w->is_16bit      = dst_16;
        w->balance       = (meta[i].balance <= 15u) ? meta[i].balance : 7u;
        for (uint32_t e = 0u; e < HX_PAT_ENVELOPES; e++) {
            w->env_rate[e]   = meta[i].envelope_rate[e];
            w->env_offset[e] = meta[i].envelope_offset[e];
        }

        cursor += (dram_bytes[i] + 3u) & ~1u;
    }

    CloseHandle(hf);
    if (slot->num_waves == 0u) {
        slot->loaded = 0u;
        return HX_NULL;
    }
    return slot;
}

HX_NO_SSE void hx_gus_pat_init(hx_audio_state_t *st) {
    if (!st || (st->backend != HX_AUDIO_GUS_MAX && st->backend != HX_AUDIO_GUS_GF1)) {
        return;
    }
    if (g_pat_initialized) {
        return;
    }
    g_pat_initialized = 1u;

    pat_zero(g_slots, sizeof(g_slots));
    pat_zero(g_ultra_dir, sizeof(g_ultra_dir));
    pat_zero(g_mt32_dir, sizeof(g_mt32_dir));
    pat_zero(g_gm_mel, sizeof(g_gm_mel));
    pat_zero(g_gm_drum, sizeof(g_gm_drum));
    pat_zero(g_mt32_mel, sizeof(g_mt32_mel));
    pat_zero(g_mt32_drum, sizeof(g_mt32_drum));
    g_has_gm_cfg   = 0u;
    g_has_mt32_cfg = 0u;

    uint32_t banks = (uint32_t)(st->gus_dram_kb / 256u);
    if (banks == 0u) banks = 1u;
    if (banks > HX_GUS_MAX_BANKS) banks = HX_GUS_MAX_BANKS;
    g_num_banks = (uint8_t)banks;

    for (uint8_t b = 0u; b < g_num_banks; b++) {
        uint32_t start = (uint32_t)b * HX_GUS_BANK_BYTES;
        if (b == 0u && st->backend != HX_AUDIO_GUS_MAX) {
            /* Reserve first 32 KB on Bank 0 for GF1-only PCM ring (Voices 0..1) */
            start += HX_GUS_PCM_RESERVE_BYTES;
        }
        g_bank_base[b]  = start;
        g_bank_limit[b] = ((uint32_t)b + 1u) * HX_GUS_BANK_BYTES;
    }

    /* Always upload built-in fallback synth bank (<3 KB) */
    pat_upload_builtins(st);

    /* Probe optional open-source GM .PAT config override (takes priority over ULTRADIR) */
    char gm_cfg[160];
    uint32_t glen = GetEnvironmentVariableA("HX_GM_CFG", gm_cfg, sizeof(gm_cfg));
    if (glen > 0u && glen < sizeof(gm_cfg)) {
        gm_cfg[glen] = '\0';
        if (pat_load_cfg_file(gm_cfg, g_gm_mel, g_gm_drum, g_ultra_dir, sizeof(g_ultra_dir))) {
            g_has_gm_cfg = 1u;
        }
    }

    /* Probe ULTRADIR for GM .PAT config fallback (and MT32\MT32.CFG below) */
    char env_dir[112];
    uint32_t dlen = GetEnvironmentVariableA("ULTRADIR", env_dir, sizeof(env_dir));
    if (!g_has_gm_cfg && dlen > 0u && dlen < sizeof(env_dir)) {
        env_dir[dlen] = '\0';
        static const char *const gm_candidates[3] = {
            "ULTRASND.INI",
            "MIDI\\DEFAULT.CFG",
            "DEFAULT.CFG"
        };
        char cfg_path[160];
        for (uint32_t i = 0u; i < 3u; i++) {
            pat_join_path(cfg_path, sizeof(cfg_path), env_dir, gm_candidates[i], HX_NULL);
            if (pat_load_cfg_file(cfg_path, g_gm_mel, g_gm_drum, g_ultra_dir, sizeof(g_ultra_dir))) {
                g_has_gm_cfg = 1u;
                break;
            }
        }
    }

    /* Probe optional pre-baked MT-32 .PAT config */
    char mt32_cfg[160];
    uint32_t mlen = GetEnvironmentVariableA("HX_MT32_CFG", mt32_cfg, sizeof(mt32_cfg));
    if (mlen > 0u && mlen < sizeof(mt32_cfg)) {
        mt32_cfg[mlen] = '\0';
        if (pat_load_cfg_file(mt32_cfg, g_mt32_mel, g_mt32_drum, g_mt32_dir, sizeof(g_mt32_dir))) {
            g_has_mt32_cfg = 1u;
        }
    }
    if (!g_has_mt32_cfg && dlen > 0u && dlen < sizeof(env_dir)) {
        pat_join_path(mt32_cfg, sizeof(mt32_cfg), env_dir, "MT32\\MT32.CFG", HX_NULL);
        if (pat_load_cfg_file(mt32_cfg, g_mt32_mel, g_mt32_drum, g_mt32_dir, sizeof(g_mt32_dir))) {
            g_has_mt32_cfg = 1u;
        }
    }
}

HX_NO_SSE int32_t hx_gus_pat_has_mt32_cfg(void) {
    return g_has_mt32_cfg ? 1 : 0;
}

HX_NO_SSE uint8_t hx_gus_pat_builtin_for_gm(uint8_t gm_prog, uint8_t is_drum) {
    if (is_drum) return HX_BUILTIN_PERC;
    if (gm_prog < 16u) return HX_BUILTIN_PIANO;   /* Piano / Chromatic */
    if (gm_prog < 32u) return HX_BUILTIN_LEAD;    /* Organ / Guitar */
    if (gm_prog < 40u) return HX_BUILTIN_BASS;    /* Bass */
    if (gm_prog < 72u) return HX_BUILTIN_STRING;  /* Strings / Ensemble / Brass */
    if (gm_prog < 112u) return HX_BUILTIN_LEAD;   /* Reed / Pipe / Synth Lead / FX */
    return HX_BUILTIN_PERC;                       /* Percussive / SFX */
}

HX_NO_SSE static hx_gus_patch_slot_t *pat_find_slot(uint16_t key) {
    for (uint32_t i = 0u; i < HX_GUS_MAX_PATCH_SLOTS; i++) {
        if (g_slots[i].loaded && g_slots[i].patch_key == key) {
            return &g_slots[i];
        }
    }
    return HX_NULL;
}

HX_NO_SSE void hx_gus_pat_release_slot(hx_gus_patch_slot_t *slot) {
    if (!slot) return;
    uint32_t eflags = hx_irq_save_cli();
    if (slot->refcount > 0u) {
        slot->refcount--;
    }
    hx_irq_restore(eflags);
}

HX_NO_SSE static void pat_slot_addref(hx_gus_patch_slot_t *slot) {
    uint32_t eflags = hx_irq_save_cli();
    slot->refcount++;
    hx_irq_restore(eflags);
}

HX_NO_SSE hx_gus_patch_slot_t *hx_gus_pat_acquire(hx_audio_state_t *st,
                                                  uint8_t prog,
                                                  uint8_t note,
                                                  uint8_t is_drum,
                                                  uint8_t is_mt32,
                                                  uint8_t builtin_override) {
    if (!g_pat_initialized) {
        hx_gus_pat_init(st);
    }

    uint16_t key = 0u;
    const char *name = HX_NULL;
    const char *dir  = g_ultra_dir;

    if (builtin_override < HX_BUILTIN_COUNT) {
        hx_gus_patch_slot_t *b = pat_find_slot(HX_PATCH_KEY_BUILTIN(builtin_override));
        if (b) {
            pat_slot_addref(b);
            return b;
        }
    }

    if (is_mt32 && g_has_mt32_cfg) {
        dir = g_mt32_dir;
        if (is_drum) {
            key = HX_PATCH_KEY_MT32_DR(note);
            if (note >= HX_DRUM_BASE && note < HX_DRUM_BASE + HX_DRUM_COUNT) {
                name = g_mt32_drum[note - HX_DRUM_BASE];
            }
        } else {
            key = HX_PATCH_KEY_MT32_MEL(prog & 0x7Fu);
            name = g_mt32_mel[prog & 0x7Fu];
        }
    } else if (g_has_gm_cfg) {
        if (is_drum) {
            key = HX_PATCH_KEY_GM_DRUM(note);
            if (note >= HX_DRUM_BASE && note < HX_DRUM_BASE + HX_DRUM_COUNT) {
                name = g_gm_drum[note - HX_DRUM_BASE];
            }
        } else {
            key = HX_PATCH_KEY_GM_MEL(prog & 0x7Fu);
            name = g_gm_mel[prog & 0x7Fu];
        }
    }

    if (name && name[0] != '\0') {
        hx_gus_patch_slot_t *cached = pat_find_slot(key);
        if (cached) {
            cached->last_use = ++g_use_tick;
            pat_slot_addref(cached);
            return cached;
        }
        char path[192];
        pat_join_path(path, sizeof(path), dir, name, ".PAT");
        hx_gus_patch_slot_t *loaded = pat_load_file(st, key, path);
        if (loaded) {
            pat_slot_addref(loaded);
            return loaded;
        }
    }

    /* Fallback to built-in resident waveform */
    uint8_t bid = hx_gus_pat_builtin_for_gm(prog, is_drum);
    hx_gus_patch_slot_t *fallback = pat_find_slot(HX_PATCH_KEY_BUILTIN(bid));
    if (!fallback) {
        fallback = pat_find_slot(HX_PATCH_KEY_BUILTIN(HX_BUILTIN_PIANO));
    }
    if (fallback) {
        pat_slot_addref(fallback);
    }
    return fallback;
}

HX_NO_SSE void hx_gus_pat_preload(hx_audio_state_t *st,
                                  uint8_t prog,
                                  uint8_t note,
                                  uint8_t is_drum,
                                  uint8_t is_mt32) {
    hx_gus_patch_slot_t *slot = hx_gus_pat_acquire(st, prog, note, is_drum, is_mt32, 0xFFu);
    if (slot) {
        hx_gus_pat_release_slot(slot);
    }
}

HX_NO_SSE const hx_gus_wave_t *hx_gus_pat_pick_wave(const hx_gus_patch_slot_t *slot,
                                                    uint32_t note_freq_mhz) {
    if (!slot || slot->num_waves == 0u) {
        return HX_NULL;
    }
    for (uint8_t i = 0u; i < slot->num_waves; i++) {
        const hx_gus_wave_t *w = &slot->waves[i];
        if (note_freq_mhz >= w->low_freq_mhz && note_freq_mhz <= w->high_freq_mhz) {
            return w;
        }
    }
    return &slot->waves[0];
}
