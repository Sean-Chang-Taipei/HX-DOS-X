/*
 * HXMOD.EXE - Freestanding Real-Hardware ProTracker .MOD CLI Player for HX-DOS-X
 *
 * Output backends:
 *   Default    : DSOUND.DLL (Katmai SSE1 software mixer -> WINMM -> SB16.DLL)
 *   --waveout  : WINMM.DLL waveOut directly (-> SB16.DLL)
 *
 * Usage:
 *   HXMOD [--waveout] [--seconds N] <file.mod>
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"
#include "hxdosx/dsound_mix.h"

#define STD_INPUT_HANDLE  ((uint32_t)-10)
#define STD_OUTPUT_HANDLE ((uint32_t)-11)
#define HX_GENERIC_READ   0x80000000u
#define HX_FILE_SHARE_RD  0x00000001u
#define HX_OPEN_EXISTING  3u
#define HX_FILE_ATTR_NORM 0x00000080u
#define HX_INVALID_HANDLE ((void *)(intptr_t)-1)

#define KEY_EVENT         0x0001u
#define VK_ESCAPE         0x1Bu
#define VK_SPACE          0x20u

typedef struct __attribute__((packed)) hx_input_record {
    uint16_t EventType;
    uint16_t Pad;
    int32_t  bKeyDown;
    uint16_t wRepeatCount;
    uint16_t wVirtualKeyCode;
    uint16_t wVirtualScanCode;
    uint16_t UnicodeChar;
    uint32_t dwControlKeyState;
} HX_INPUT_RECORD;

/* Additional DKRNL32 / WINMM / DSOUND / SB16 imports */
extern void *   HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern char *   HX_STDCALL GetCommandLineA(void);
extern HX_BOOL  HX_STDCALL WriteFile(void *hFile, const void *buf, uint32_t n, uint32_t *w, void *ov);
extern void *   HX_STDCALL CreateFileA(const char *path, uint32_t acc, uint32_t sh, void *sec, uint32_t disp, uint32_t attr, void *tpl);
extern HX_BOOL  HX_STDCALL ReadFile(void *hf, void *buf, uint32_t n, uint32_t *nr, void *ov);
extern uint32_t HX_STDCALL GetFileSize(void *hf, uint32_t *hi);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *hCon, uint32_t *cnt);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *hCon, HX_INPUT_RECORD *rec, uint32_t len, uint32_t *read);
extern void     HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));
extern uint32_t HX_STDCALL timeGetTime(void);

extern uint32_t HX_STDCALL DirectSoundCreate(const hx_guid_t *pGuid, void **ppDS, void *pUnkOuter);
extern uint32_t HX_STDCALL SndInit(void);
extern uint64_t HX_STDCALL SndGetCaps(void);
extern uint32_t HX_STDCALL SndGetMidiPort(void);

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *CreateSoundBuffer)(void *, const HX_DSBUFFERDESC *, void **, void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, HX_DSCAPS *);
    uint32_t (HX_STDCALL *DuplicateSoundBuffer)(void *, void *, void **);
    uint32_t (HX_STDCALL *SetCooperativeLevel)(void *, uint32_t, uint32_t);
} DS_VTBL;

typedef struct {
    uint32_t (HX_STDCALL *QueryInterface)(void *, const hx_guid_t *, void **);
    uint32_t (HX_STDCALL *AddRef)(void *);
    uint32_t (HX_STDCALL *Release)(void *);
    uint32_t (HX_STDCALL *GetCaps)(void *, HX_DSBCAPS *);
    uint32_t (HX_STDCALL *GetCurrentPosition)(void *, uint32_t *, uint32_t *);
    uint32_t (HX_STDCALL *GetFormat)(void *, HX_WAVEFORMATEX *, uint32_t, uint32_t *);
    uint32_t (HX_STDCALL *GetVolume)(void *, int32_t *);
    uint32_t (HX_STDCALL *GetPan)(void *, int32_t *);
    uint32_t (HX_STDCALL *GetFrequency)(void *, uint32_t *);
    uint32_t (HX_STDCALL *GetStatus)(void *, uint32_t *);
    uint32_t (HX_STDCALL *Initialize)(void *, void *, const HX_DSBUFFERDESC *);
    uint32_t (HX_STDCALL *Lock)(void *, uint32_t, uint32_t, void **, uint32_t *, void **, uint32_t *, uint32_t);
    uint32_t (HX_STDCALL *Play)(void *, uint32_t, uint32_t, uint32_t);
    uint32_t (HX_STDCALL *SetCurrentPosition)(void *, uint32_t);
    uint32_t (HX_STDCALL *SetFormat)(void *, const HX_WAVEFORMATEX *);
    uint32_t (HX_STDCALL *SetVolume)(void *, int32_t);
    uint32_t (HX_STDCALL *SetPan)(void *, int32_t);
    uint32_t (HX_STDCALL *SetFrequency)(void *, uint32_t);
    uint32_t (HX_STDCALL *Stop)(void *);
    uint32_t (HX_STDCALL *Unlock)(void *, void *, uint32_t, void *, uint32_t);
} DSB_VTBL;

#define VTBL(o, t) (*(t **)(o))

/* Console I/O helpers */
static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;

static uint32_t c_len(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static void puts_c(const char *s) { uint32_t w = 0; WriteFile(g_hOut, s, c_len(s), &w, HX_NULL); }
static void putu(uint32_t v) {
    char b[16], r[16]; int i = 0, j = 0;
    if (!v) { b[i++] = '0'; }
    else { while (v) { uint32_t q = v / 10u; r[j++] = (char)('0' + (v - q * 10u)); v = q; } while (j) b[i++] = r[--j]; }
    b[i] = '\0'; puts_c(b);
}
static void putu2(uint32_t v) {
    char b[3]; b[0] = (char)('0' + (v / 10u) % 10u); b[1] = (char)('0' + (v % 10u)); b[2] = '\0'; puts_c(b);
}
static void putx(uint32_t v) {
    static const char h[] = "0123456789ABCDEF";
    char b[11]; b[0] = '0'; b[1] = 'x'; int i = 2, st = 0;
    for (int sh = 28; sh >= 0; sh -= 4) {
        uint32_t nib = (v >> sh) & 0xFu;
        if (nib || st || sh == 0) { st = 1; b[i++] = h[nib]; }
    }
    b[i] = '\0'; puts_c(b);
}
static int32_t c_strieq(const char *a, const char *b) {
    while (*a && *b) {
        uint8_t ca = (uint8_t)*a++, cb = (uint8_t)*b++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return (*a == '\0' && *b == '\0');
}
static void print_env(const char *name) {
    char buf[96];
    uint32_t n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    puts_c("  "); puts_c(name); puts_c("=");
    if (n > 0u && n < sizeof(buf)) { buf[n] = '\0'; puts_c(buf); }
    else puts_c("(unset)");
    puts_c("\r\n");
}

/* ============================================================================
 * ProTracker .MOD Synthesizer (44100 Hz 16-bit Stereo, Fixed-Point 16.16)
 * ============================================================================ */

#define MOD_OUT_RATE    44100u
#define MOD_MAX_CH      8u
#define MOD_MAX_SAMPLES 31u

/* Amiga period table (finetune 0, 3 octaves C-1..B-3, 36 notes) */
static const uint16_t g_mod_periods[36] = {
    856,808,762,720,678,640,604,570,538,508,480,453,
    428,404,381,360,339,320,302,285,269,254,240,226,
    214,202,190,180,170,160,151,143,135,127,120,113
};

static const int16_t g_vib_sin[32] = {
      0,  24,  49,  74,  97, 120, 141, 161, 180, 197, 212, 224,
    235, 244, 250, 253, 255, 253, 250, 244, 235, 224, 212, 197,
    180, 161, 141, 120,  97,  74,  49,  24
};

/* Finetune multipliers in Q12 for finetune -8..+7 (index 0..15, mapped as 0..7,-8..-1) */
static const uint16_t g_ftune_q12[16] = {
    4096, 4066, 4037, 4008, 3979, 3951, 3922, 3894,
    4339, 4308, 4277, 4246, 4215, 4185, 4155, 4125
};

typedef struct {
    const int8_t *pcm;
    uint32_t      len;
    uint32_t      loop_start;
    uint32_t      loop_len;
    uint8_t       finetune;
    uint8_t       volume;
} mod_sample_t;

typedef struct {
    uint8_t  sample;
    uint8_t  vol;
    uint8_t  fx;
    uint8_t  fx_param;
    uint8_t  porta_speed;
    uint8_t  vib_cmd;
    uint8_t  vib_pos;
    uint8_t  active;
    uint16_t period;
    uint16_t porta_target;
    uint32_t step_fp16;
    uint64_t pos_fp16;
    int32_t  pan_l_q8;
    int32_t  pan_r_q8;
} mod_chan_t;

typedef struct {
    uint8_t      *raw;
    uint32_t      raw_size;
    char          title[21];
    uint8_t       num_ch;
    uint8_t       song_len;
    uint8_t       num_pats;
    const uint8_t *orders;
    const uint8_t *pat_data;
    mod_sample_t  smp[MOD_MAX_SAMPLES];
    mod_chan_t    ch[MOD_MAX_CH];
    uint32_t      order;
    uint32_t      row;
    uint32_t      tick;
    uint32_t      speed;
    uint32_t      bpm;
    uint32_t      samples_per_tick;
    uint32_t      tick_rem;
    int32_t       jump_order;
    int32_t       break_row;
    uint8_t       ended;
} mod_state_t;

static mod_state_t g_mod;

static uint16_t be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint16_t apply_finetune(uint16_t period, uint8_t ft) {
    uint32_t p = ((uint32_t)period * (uint32_t)g_ftune_q12[ft & 0xFu] + 2048u) >> 12;
    if (p < 113u) p = 113u;
    if (p > 856u) p = 856u;
    return (uint16_t)p;
}

static uint32_t period_to_step(uint16_t period) {
    if (period < 50u) period = 50u;
    uint32_t hz = 7093789u / ((uint32_t)period * 2u);
    return (uint32_t)hx_udiv64_32(((uint64_t)hz << 16) + (MOD_OUT_RATE >> 1), MOD_OUT_RATE);
}

static uint32_t mod_calc_spt(uint32_t bpm) {
    if (bpm < 32u) bpm = 32u;
    return (MOD_OUT_RATE * 5u) / (bpm * 2u);
}

static int32_t mod_load(const char *path) {
    void *hf = CreateFileA(path, HX_GENERIC_READ, HX_FILE_SHARE_RD, HX_NULL,
                           HX_OPEN_EXISTING, HX_FILE_ATTR_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) return 0;
    uint32_t fsz = GetFileSize(hf, HX_NULL);
    if (fsz < 1084u || fsz > 16u * 1024u * 1024u) {
        CloseHandle(hf);
        return 0;
    }
    uint8_t *buf = (uint8_t *)VirtualAlloc(HX_NULL, fsz, HX_MEM_COMMIT, HX_PAGE_READWRITE);
    if (!buf) { CloseHandle(hf); return 0; }
    uint32_t nr = 0u;
    if (!ReadFile(hf, buf, fsz, &nr, HX_NULL) || nr != fsz) {
        VirtualFree(buf, 0u, HX_MEM_RELEASE);
        CloseHandle(hf);
        return 0;
    }
    CloseHandle(hf);

    hx_ds_zero_bytes(&g_mod, sizeof(g_mod));
    g_mod.raw = buf;
    g_mod.raw_size = fsz;

    for (uint32_t i = 0u; i < 20u; i++) {
        uint8_t c = buf[i];
        g_mod.title[i] = (c >= 32u && c < 127u) ? (char)c : ' ';
    }
    g_mod.title[20] = '\0';

    const uint8_t *tag = buf + 1080u;
    if ((tag[0]=='M' && tag[1]=='.' && tag[2]=='K' && tag[3]=='.') ||
        (tag[0]=='M' && tag[1]=='!' && tag[2]=='K' && tag[3]=='!') ||
        (tag[0]=='F' && tag[1]=='L' && tag[2]=='T' && tag[3]=='4') ||
        (tag[0]=='4' && tag[1]=='C' && tag[2]=='H' && tag[3]=='N')) {
        g_mod.num_ch = 4u;
    } else if (tag[0]=='6' && tag[1]=='C' && tag[2]=='H' && tag[3]=='N') {
        g_mod.num_ch = 6u;
    } else if (tag[0]=='8' && tag[1]=='C' && tag[2]=='H' && tag[3]=='N') {
        g_mod.num_ch = 8u;
    } else {
        VirtualFree(buf, 0u, HX_MEM_RELEASE);
        return 0;
    }

    g_mod.song_len = buf[950];
    if (g_mod.song_len == 0u || g_mod.song_len > 128u) g_mod.song_len = 1u;
    g_mod.orders = buf + 952u;

    uint8_t max_pat = 0u;
    for (uint32_t i = 0u; i < 128u; i++) {
        if (g_mod.orders[i] > max_pat) max_pat = g_mod.orders[i];
    }
    g_mod.num_pats = (uint8_t)(max_pat + 1u);
    g_mod.pat_data = buf + 1084u;

    uint32_t pcm_off = 1084u + (uint32_t)g_mod.num_pats * 64u * (uint32_t)g_mod.num_ch * 4u;
    if (pcm_off > fsz) {
        VirtualFree(buf, 0u, HX_MEM_RELEASE);
        return 0;
    }

    for (uint32_t i = 0u; i < MOD_MAX_SAMPLES; i++) {
        const uint8_t *sh = buf + 20u + i * 30u;
        uint32_t len = (uint32_t)be16(sh + 22u) * 2u;
        uint32_t lps = (uint32_t)be16(sh + 26u) * 2u;
        uint32_t lpl = (uint32_t)be16(sh + 28u) * 2u;
        g_mod.smp[i].finetune   = (uint8_t)(sh[24] & 0x0Fu);
        g_mod.smp[i].volume     = (sh[25] <= 64u) ? sh[25] : 64u;
        g_mod.smp[i].len        = (pcm_off + len <= fsz) ? len : (pcm_off < fsz ? fsz - pcm_off : 0u);
        g_mod.smp[i].pcm        = (const int8_t *)(buf + pcm_off);
        if (lpl > 2u && lps < g_mod.smp[i].len) {
            if (lps + lpl > g_mod.smp[i].len) lpl = g_mod.smp[i].len - lps;
            g_mod.smp[i].loop_start = lps;
            g_mod.smp[i].loop_len   = lpl;
        }
        pcm_off += len;
    }

    /* Classic Amiga L-R-R-L panning with soft 75/25 stereo crossfeed */
    for (uint32_t c = 0u; c < g_mod.num_ch; c++) {
        uint8_t left = ((c & 3u) == 0u || (c & 3u) == 3u) ? 1u : 0u;
        g_mod.ch[c].pan_l_q8 = left ? 192 : 64;
        g_mod.ch[c].pan_r_q8 = left ? 64  : 192;
    }

    g_mod.order = 0u;
    g_mod.row   = 0u;
    g_mod.tick  = 0u;
    g_mod.speed = 6u;
    g_mod.bpm   = 125u;
    g_mod.samples_per_tick = mod_calc_spt(125u);
    g_mod.tick_rem = 0u;
    g_mod.jump_order = -1;
    g_mod.break_row  = -1;
    g_mod.ended = 0u;
    return 1;
}

static void mod_vol_slide(mod_chan_t *ch, uint8_t param) {
    int32_t up = (int32_t)(param >> 4);
    int32_t dn = (int32_t)(param & 0x0Fu);
    int32_t v  = (int32_t)ch->vol + up - dn;
    if (v < 0) v = 0;
    if (v > 64) v = 64;
    ch->vol = (uint8_t)v;
}

static void mod_process_row(void) {
    uint32_t pat = g_mod.orders[g_mod.order];
    if (pat >= g_mod.num_pats) pat = 0u;
    const uint8_t *row_ptr = g_mod.pat_data +
        ((pat * 64u + g_mod.row) * (uint32_t)g_mod.num_ch * 4u);

    g_mod.jump_order = -1;
    g_mod.break_row  = -1;

    for (uint32_t c = 0u; c < g_mod.num_ch; c++) {
        const uint8_t *n = row_ptr + c * 4u;
        mod_chan_t *ch = &g_mod.ch[c];
        uint8_t  smp  = (uint8_t)((n[0] & 0xF0u) | (n[2] >> 4));
        uint16_t per  = (uint16_t)(((uint16_t)(n[0] & 0x0Fu) << 8) | n[1]);
        uint8_t  fx   = (uint8_t)(n[2] & 0x0Fu);
        uint8_t  fxp  = n[3];

        ch->fx = fx;
        ch->fx_param = fxp;

        if (smp >= 1u && smp <= MOD_MAX_SAMPLES) {
            ch->sample = (uint8_t)(smp - 1u);
            ch->vol = g_mod.smp[ch->sample].volume;
        }
        if (per > 0u) {
            uint16_t ft_per = apply_finetune(per, g_mod.smp[ch->sample].finetune);
            if (fx == 3u) {
                ch->porta_target = ft_per;
                if (fxp != 0u) ch->porta_speed = fxp;
            } else {
                ch->period    = ft_per;
                ch->step_fp16 = period_to_step(ft_per);
                ch->pos_fp16  = (fx == 9u) ? ((uint64_t)fxp << 24) : 0u;
                ch->vib_pos   = 0u;
                if (g_mod.smp[ch->sample].len > 0u) ch->active = 1u;
            }
        } else if (fx == 3u && fxp != 0u) {
            ch->porta_speed = fxp;
        }

        if (fx == 4u) {
            if (fxp & 0xF0u) ch->vib_cmd = (uint8_t)((ch->vib_cmd & 0x0Fu) | (fxp & 0xF0u));
            if (fxp & 0x0Fu) ch->vib_cmd = (uint8_t)((ch->vib_cmd & 0xF0u) | (fxp & 0x0Fu));
        }

        switch (fx) {
            case 0x0Bu: /* Position Jump */
                g_mod.jump_order = (int32_t)fxp;
                break;
            case 0x0Cu: /* Set Volume */
                ch->vol = (fxp <= 64u) ? fxp : 64u;
                break;
            case 0x0Du: /* Pattern Break (BCD) */
                g_mod.break_row = (int32_t)((fxp >> 4) * 10u + (fxp & 0x0Fu));
                if (g_mod.break_row > 63) g_mod.break_row = 0;
                break;
            case 0x0Fu: /* Set Speed / BPM */
                if (fxp > 0u) {
                    if (fxp < 32u) g_mod.speed = fxp;
                    else { g_mod.bpm = fxp; g_mod.samples_per_tick = mod_calc_spt(fxp); }
                }
                break;
            default:
                break;
        }
    }
}

static void mod_process_tick_fx(void) {
    for (uint32_t c = 0u; c < g_mod.num_ch; c++) {
        mod_chan_t *ch = &g_mod.ch[c];
        if (!ch->active) continue;
        uint16_t eff_per = ch->period;

        switch (ch->fx) {
            case 0x00u: /* Arpeggio */
                if (ch->fx_param != 0u) {
                    uint32_t semi = 0u;
                    uint32_t t = g_mod.tick % 3u;
                    if (t == 1u) semi = ch->fx_param >> 4;
                    else if (t == 2u) semi = ch->fx_param & 0x0Fu;
                    if (semi > 0u) {
                        uint32_t idx = 0u;
                        for (uint32_t i = 0u; i < 36u; i++) {
                            if (g_mod_periods[i] <= ch->period) { idx = i; break; }
                        }
                        if (idx + semi < 36u) eff_per = g_mod_periods[idx + semi];
                    }
                }
                break;
            case 0x01u: /* Porta Up */
                if (ch->period > ch->fx_param + 113u) ch->period = (uint16_t)(ch->period - ch->fx_param);
                else ch->period = 113u;
                eff_per = ch->period;
                break;
            case 0x02u: /* Porta Down */
                ch->period = (uint16_t)(ch->period + ch->fx_param);
                if (ch->period > 856u) ch->period = 856u;
                eff_per = ch->period;
                break;
            case 0x03u: /* Tone Porta */
                if (ch->porta_target > 0u) {
                    if (ch->period < ch->porta_target) {
                        uint32_t np = (uint32_t)ch->period + ch->porta_speed;
                        ch->period = (np > ch->porta_target) ? ch->porta_target : (uint16_t)np;
                    } else if (ch->period > ch->porta_target) {
                        uint32_t np = (ch->period > ch->porta_speed) ? (ch->period - ch->porta_speed) : 0u;
                        ch->period = (np < ch->porta_target) ? ch->porta_target : (uint16_t)np;
                    }
                    eff_per = ch->period;
                }
                break;
            case 0x04u: /* Vibrato */
                {
                    uint32_t spd = ch->vib_cmd >> 4;
                    uint32_t dep = ch->vib_cmd & 0x0Fu;
                    int32_t  sv  = g_vib_sin[ch->vib_pos & 31u];
                    if (ch->vib_pos & 32u) sv = -sv;
                    int32_t delta = (sv * (int32_t)dep) / 128;
                    int32_t p = (int32_t)ch->period + delta;
                    if (p < 113) p = 113;
                    if (p > 856) p = 856;
                    eff_per = (uint16_t)p;
                    ch->vib_pos = (uint8_t)((ch->vib_pos + spd) & 63u);
                }
                break;
            case 0x0Au: /* Volume Slide */
                mod_vol_slide(ch, ch->fx_param);
                break;
            default:
                break;
        }
        ch->step_fp16 = period_to_step(eff_per);
    }
}

static void mod_advance_tick(void) {
    if (g_mod.tick == 0u) {
        mod_process_row();
    } else {
        mod_process_tick_fx();
    }
    g_mod.tick++;
    if (g_mod.tick >= g_mod.speed) {
        g_mod.tick = 0u;
        if (g_mod.jump_order >= 0) {
            g_mod.order = (uint32_t)g_mod.jump_order;
            g_mod.row   = (g_mod.break_row >= 0) ? (uint32_t)g_mod.break_row : 0u;
            if (g_mod.order >= g_mod.song_len) g_mod.order = 0u;
        } else if (g_mod.break_row >= 0) {
            g_mod.row = (uint32_t)g_mod.break_row;
            g_mod.order++;
            if (g_mod.order >= g_mod.song_len) g_mod.order = 0u;
        } else {
            g_mod.row++;
            if (g_mod.row >= 64u) {
                g_mod.row = 0u;
                g_mod.order++;
                if (g_mod.order >= g_mod.song_len) g_mod.order = 0u;
            }
        }
    }
}

static void mod_render(int16_t *out, uint32_t frames) {
    for (uint32_t i = 0u; i < frames; i++) {
        if (g_mod.tick_rem == 0u) {
            mod_advance_tick();
            g_mod.tick_rem = g_mod.samples_per_tick;
        }
        g_mod.tick_rem--;

        int32_t acc_l = 0;
        int32_t acc_r = 0;
        for (uint32_t c = 0u; c < g_mod.num_ch; c++) {
            mod_chan_t *ch = &g_mod.ch[c];
            if (!ch->active) continue;
            const mod_sample_t *s = &g_mod.smp[ch->sample];
            if (!s->pcm || s->len == 0u) { ch->active = 0u; continue; }

            uint32_t idx  = (uint32_t)(ch->pos_fp16 >> 16);
            uint32_t frac = (uint32_t)(ch->pos_fp16 & 0xFFFFu);
            if (idx >= s->len) {
                if (s->loop_len > 2u) {
                    idx = s->loop_start + ((idx - s->loop_start) % s->loop_len);
                    ch->pos_fp16 = ((uint64_t)idx << 16) | frac;
                } else {
                    ch->active = 0u;
                    continue;
                }
            }
            uint32_t nxt = idx + 1u;
            if (nxt >= s->len) {
                nxt = (s->loop_len > 2u) ? s->loop_start : idx;
            } else if (s->loop_len > 2u && nxt >= s->loop_start + s->loop_len) {
                nxt = s->loop_start;
            }

            int32_t s0 = (int32_t)s->pcm[idx];
            int32_t s1 = (int32_t)s->pcm[nxt];
            int32_t smp = (s0 << 8) + (((s1 - s0) * (int32_t)frac) >> 8);
            int32_t v   = (smp * (int32_t)ch->vol) >> 6;
            acc_l += (v * ch->pan_l_q8) >> 8;
            acc_r += (v * ch->pan_r_q8) >> 8;

            ch->pos_fp16 += ch->step_fp16;
        }
        /* Gentle headroom scaling for 4-8 channels */
        acc_l = (acc_l * 3) >> 3;
        acc_r = (acc_r * 3) >> 3;
        if (acc_l > 32767) acc_l = 32767; else if (acc_l < -32768) acc_l = -32768;
        if (acc_r > 32767) acc_r = 32767; else if (acc_r < -32768) acc_r = -32768;
        out[i * 2u]      = (int16_t)acc_l;
        out[i * 2u + 1u] = (int16_t)acc_r;
    }
}

/* Non-blocking key check: returns 1=quit, 2=pause toggle, 0=none */
static int32_t poll_key(void) {
    if (!g_hIn) return 0;
    uint32_t cnt = 0u;
    if (!GetNumberOfConsoleInputEvents(g_hIn, &cnt) || cnt == 0u) return 0;
    HX_INPUT_RECORD rec;
    uint32_t rd = 0u;
    while (cnt > 0u) {
        if (!ReadConsoleInputA(g_hIn, &rec, 1u, &rd) || rd == 0u) break;
        cnt--;
        if (rec.EventType == KEY_EVENT && rec.bKeyDown) {
            uint16_t vk = rec.wVirtualKeyCode;
            if (vk == VK_ESCAPE || vk == 'Q' || vk == 'q') return 1;
            if (vk == VK_SPACE) return 2;
        }
    }
    return 0;
}

static void print_status(uint8_t paused) {
    puts_c("\rOrd "); putu2(g_mod.order); puts_c("/"); putu2(g_mod.song_len);
    puts_c(" Pat "); putu2(g_mod.orders[g_mod.order]);
    puts_c(" Row "); putu2(g_mod.row);
    puts_c(paused ? " [PAUSED] " : " [PLAYING]");
    puts_c(" | Space=Pause Q/Esc=Quit");
}

/* Parse command line arguments */
static const char *next_arg(const char **pp, char *out, uint32_t out_sz) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') { *pp = p; return HX_NULL; }
    uint8_t quoted = 0u;
    if (*p == '"') { quoted = 1u; p++; }
    uint32_t i = 0u;
    while (*p && (quoted ? (*p != '"') : (*p != ' ' && *p != '\t'))) {
        if (i + 1u < out_sz) out[i++] = *p;
        p++;
    }
    if (quoted && *p == '"') p++;
    out[i] = '\0';
    *pp = p;
    return out;
}

static uint32_t parse_u32(const char *s) {
    uint32_t v = 0u;
    while (*s >= '0' && *s <= '9') { v = v * 10u + (uint32_t)(*s - '0'); s++; }
    return v;
}

void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);

    const char *cmd = GetCommandLineA();
    char tok[160];
    char mod_path[160];
    mod_path[0] = '\0';
    uint8_t  use_waveout = 0u;
    uint32_t max_seconds = 0u;

    /* Skip executable name */
    (void)next_arg(&cmd, tok, sizeof(tok));
    while (next_arg(&cmd, tok, sizeof(tok))) {
        if (c_strieq(tok, "--waveout") || c_strieq(tok, "-w")) {
            use_waveout = 1u;
        } else if (c_strieq(tok, "--seconds") || c_strieq(tok, "-s")) {
            if (next_arg(&cmd, tok, sizeof(tok))) max_seconds = parse_u32(tok);
        } else {
            uint32_t i = 0u;
            while (tok[i] && i + 1u < sizeof(mod_path)) { mod_path[i] = tok[i]; i++; }
            mod_path[i] = '\0';
        }
    }

    puts_c("=== HXMOD (HX-DOS-X Real-Hardware MOD Player) ===\r\n");
    if (mod_path[0] == '\0') {
        puts_c("Usage: HXMOD [--waveout] [--seconds N] <file.mod>\r\n");
        ExitProcess(1u);
    }

    print_env("ULTRASND");
    print_env("ULTRADIR");
    print_env("BLASTER");
    print_env("HX_AUDIO");
    print_env("DKRNL32");

    HX_LARGE_INTEGER qpf;
    qpf.QuadPart = 0;
    (void)QueryPerformanceFrequency(&qpf);
    puts_c("  QPF="); putu((uint32_t)qpf.LowPart);
    puts_c("  SndInit="); uint32_t si = SndInit(); putu(si);
    uint64_t caps = SndGetCaps();
    puts_c("  Caps="); putx((uint32_t)(caps & 0xFFFFFFFFu));
    puts_c(":"); putu((uint32_t)(caps >> 32));
    puts_c("  MidiPort="); putx(SndGetMidiPort());
    puts_c("\r\n");

    if (!si) {
        puts_c("ERROR: SndInit() failed - no audio hardware detected.\r\n");
        ExitProcess(1u);
    }
    if (!mod_load(mod_path)) {
        puts_c("ERROR: cannot load MOD file: "); puts_c(mod_path); puts_c("\r\n");
        ExitProcess(1u);
    }
    puts_c("Loaded: "); puts_c(g_mod.title);
    puts_c(" ("); putu(g_mod.num_ch); puts_c("ch, ");
    putu(g_mod.song_len); puts_c(" orders, ");
    putu(g_mod.num_pats); puts_c(" pats)\r\n");
    puts_c("Output: "); puts_c(use_waveout ? "WINMM waveOut -> SB16.DLL\r\n" : "DSOUND SSE1 Mixer -> WINMM -> SB16.DLL\r\n");

    HX_WAVEFORMATEX wfx;
    wfx.wFormatTag      = HX_WAVE_FORMAT_PCM;
    wfx.nChannels       = 2u;
    wfx.nSamplesPerSec  = MOD_OUT_RATE;
    wfx.wBitsPerSample  = 16u;
    wfx.nBlockAlign     = 4u;
    wfx.nAvgBytesPerSec = MOD_OUT_RATE * 4u;
    wfx.cbSize          = 0u;

    uint32_t t_start = timeGetTime();
    uint32_t last_ui = t_start;
    uint8_t  paused  = 0u;

    if (use_waveout) {
        static int16_t wo_pcm[4][2048 * 2];
        static HX_WAVEHDR wh[4];
        void *hEvent = CreateEventA(HX_NULL, HX_FALSE, HX_FALSE, HX_NULL);
        void *hwo = HX_NULL;
        if (waveOutOpen(&hwo, HX_WAVE_MAPPER, &wfx, (uint32_t)(uintptr_t)hEvent, 0u, HX_CALLBACK_EVENT) != 0u) {
            puts_c("ERROR: waveOutOpen failed.\r\n");
            ExitProcess(1u);
        }
        for (uint32_t i = 0u; i < 4u; i++) {
            hx_ds_zero_bytes(&wh[i], sizeof(HX_WAVEHDR));
            wh[i].lpData = (uint8_t *)wo_pcm[i];
            wh[i].dwBufferLength = sizeof(wo_pcm[i]);
            mod_render(wo_pcm[i], 2048u);
            (void)waveOutPrepareHeader(hwo, &wh[i], sizeof(HX_WAVEHDR));
            (void)waveOutWrite(hwo, &wh[i], sizeof(HX_WAVEHDR));
        }
        for (;;) {
            int32_t k = poll_key();
            if (k == 1) break;
            if (k == 2) paused ^= 1u;
            uint32_t now = timeGetTime();
            if (max_seconds > 0u && (now - t_start) >= max_seconds * 1000u) break;
            (void)WaitForSingleObject(hEvent, 15u);
            for (uint32_t i = 0u; i < 4u; i++) {
                if (wh[i].dwFlags & HX_WHDR_DONE) {
                    if (paused) hx_ds_zero_bytes(wo_pcm[i], sizeof(wo_pcm[i]));
                    else mod_render(wo_pcm[i], 2048u);
                    (void)waveOutWrite(hwo, &wh[i], sizeof(HX_WAVEHDR));
                }
            }
            if ((now - last_ui) >= 200u) { last_ui = now; print_status(paused); }
        }
        (void)waveOutReset(hwo);
        for (uint32_t i = 0u; i < 4u; i++) (void)waveOutUnprepareHeader(hwo, &wh[i], sizeof(HX_WAVEHDR));
        (void)waveOutClose(hwo);
        if (hEvent) (void)CloseHandle(hEvent);
    } else {
        void *lpDS = HX_NULL;
        if (DirectSoundCreate(HX_NULL, &lpDS, HX_NULL) != HX_DS_OK || !lpDS) {
            puts_c("ERROR: DirectSoundCreate failed.\r\n");
            ExitProcess(1u);
        }
        (void)VTBL(lpDS, DS_VTBL)->SetCooperativeLevel(lpDS, 0u, HX_DSSCL_PRIORITY);

        HX_DSBUFFERDESC desc;
        hx_ds_zero_bytes(&desc, sizeof(desc));
        desc.dwSize  = sizeof(desc);
        desc.dwFlags = HX_DSBCAPS_PRIMARYBUFFER;
        void *lpPrim = HX_NULL;
        if (VTBL(lpDS, DS_VTBL)->CreateSoundBuffer(lpDS, &desc, &lpPrim, HX_NULL) == HX_DS_OK && lpPrim) {
            (void)VTBL(lpPrim, DSB_VTBL)->SetFormat(lpPrim, &wfx);
        }

        uint32_t half_frames = 4096u;
        uint32_t half_bytes  = half_frames * 4u;
        uint32_t buf_bytes   = half_bytes * 2u;
        hx_ds_zero_bytes(&desc, sizeof(desc));
        desc.dwSize        = sizeof(desc);
        desc.dwFlags       = HX_DSBCAPS_CTRLVOLUME | HX_DSBCAPS_CTRLPAN;
        desc.dwBufferBytes = buf_bytes;
        desc.lpwfxFormat   = &wfx;
        void *lpBuf = HX_NULL;
        if (VTBL(lpDS, DS_VTBL)->CreateSoundBuffer(lpDS, &desc, &lpBuf, HX_NULL) != HX_DS_OK || !lpBuf) {
            puts_c("ERROR: CreateSoundBuffer failed.\r\n");
            ExitProcess(1u);
        }

        void *p1 = HX_NULL, *p2 = HX_NULL; uint32_t s1 = 0u, s2 = 0u;
        if (VTBL(lpBuf, DSB_VTBL)->Lock(lpBuf, 0u, buf_bytes, &p1, &s1, &p2, &s2, HX_DSBLOCK_ENTIREBUFFER) == HX_DS_OK) {
            mod_render((int16_t *)p1, buf_bytes >> 2);
            (void)VTBL(lpBuf, DSB_VTBL)->Unlock(lpBuf, p1, s1, p2, s2);
        }
        (void)VTBL(lpBuf, DSB_VTBL)->Play(lpBuf, 0u, 0u, HX_DSBPLAY_LOOPING);

        uint32_t write_half = 0u;
        for (;;) {
            int32_t k = poll_key();
            if (k == 1) break;
            if (k == 2) paused ^= 1u;
            uint32_t now = timeGetTime();
            if (max_seconds > 0u && (now - t_start) >= max_seconds * 1000u) break;

            uint32_t play_cur = 0u, wr_cur = 0u;
            (void)VTBL(lpBuf, DSB_VTBL)->GetCurrentPosition(lpBuf, &play_cur, &wr_cur);
            uint32_t play_half = (play_cur >= half_bytes) ? 1u : 0u;
            if (play_half != write_half) {
                if (VTBL(lpBuf, DSB_VTBL)->Lock(lpBuf, write_half * half_bytes, half_bytes, &p1, &s1, &p2, &s2, 0u) == HX_DS_OK && p1) {
                    if (paused) hx_ds_zero_bytes(p1, s1);
                    else mod_render((int16_t *)p1, s1 >> 2);
                    (void)VTBL(lpBuf, DSB_VTBL)->Unlock(lpBuf, p1, s1, p2, s2);
                }
                write_half = play_half;
            }
            if ((now - last_ui) >= 200u) { last_ui = now; print_status(paused); }
            Sleep(10u);
        }
        (void)VTBL(lpBuf, DSB_VTBL)->Stop(lpBuf);
        (void)VTBL(lpBuf, DSB_VTBL)->Release(lpBuf);
        if (lpPrim) (void)VTBL(lpPrim, DSB_VTBL)->Release(lpPrim);
        (void)VTBL(lpDS, DS_VTBL)->Release(lpDS);
    }

    VirtualFree(g_mod.raw, 0u, HX_MEM_RELEASE);
    puts_c("\r\nDone.\r\n");
    ExitProcess(0u);
}
