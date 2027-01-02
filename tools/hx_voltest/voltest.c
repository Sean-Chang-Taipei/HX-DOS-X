/*
 * HX-DOS-X VOLTEST.EXE — Real-Hardware WinMM Independent Volume & GM Test
 *
 * Simultaneously streams:
 *   - waveOut (44.1 kHz 16-bit stereo ping-pong): rhythmic 440/660 Hz pulse beacon
 *   - midiOut (GM Ch 0 Piano + Ch 1 Bass + Ch 9 Drums): looping 8-step melody groove
 *
 * Modes:
 *   VOLTEST.EXE                (default: 15s 6-stage auto-demo + VOL_LOG.TXT)
 *   VOLTEST.EXE --interactive  (live keyboard mixer: Q/A Wave, W/S MIDI, L/R/C pan, 1/2 mute, ESC quit)
 *
 * Strictly freestanding Win32 C11, Katmai SSE1-only (-mno-sse2), zero CRT/libgcc.
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/audio_hal.h"

#define STD_INPUT_HANDLE      ((uint32_t)-10)
#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define INVALID_HANDLE_VALUE  ((void *)(intptr_t)-1)
#define GENERIC_WRITE         0x40000000u
#define CREATE_ALWAYS         2u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u

#define WHDR_DONE             0x00000001u
#define MHDR_DONE             0x00000001u
#define TIME_BYTES            0x0004u
#define KEY_EVENT             0x0001u
#define VK_ESCAPE             0x1Bu

#define WAVECAPS_VOLUME       0x0004u
#define WAVECAPS_LRVOLUME     0x0008u
#define MIDICAPS_VOLUME       0x0001u

typedef struct {
    char    *lpData;
    uint32_t dwBufferLength;
    uint32_t dwBytesRecorded;
    uint32_t dwUser;
    uint32_t dwFlags;
    uint32_t dwLoops;
    void    *lpNext;
    uint32_t reserved;
} HX_WAVEHDR;

typedef struct {
    uint16_t wMid;
    uint16_t wPid;
    uint32_t vDriverVersion;
    char     szPname[32];
    uint32_t dwFormats;
    uint16_t wChannels;
    uint16_t wReserved1;
    uint32_t dwSupport;
} HX_WAVEOUTCAPSA;

typedef struct {
    uint16_t wMid;
    uint16_t wPid;
    uint32_t vDriverVersion;
    char     szPname[32];
    uint16_t wTechnology;
    uint16_t wVoices;
    uint16_t wNotes;
    uint16_t wChannelMask;
    uint32_t dwSupport;
} HX_MIDIOUTCAPSA;

typedef struct {
    char    *lpData;
    uint32_t dwBufferLength;
    uint32_t dwBytesRecorded;
    uint32_t dwUser;
    uint32_t dwFlags;
    void    *lpNext;
    uint32_t reserved;
} HX_MIDIHDR;

typedef struct {
    uint32_t wType;
    union {
        uint32_t ms;
        uint32_t sample;
        uint32_t cb;
        uint32_t ticks;
    } u;
} HX_MMTIME;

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

/* DKRNL32 imports */
extern const char *HX_STDCALL GetCommandLineA(void);
extern void *   HX_STDCALL GetStdHandle(uint32_t nStdHandle);
extern uint32_t HX_STDCALL GetEnvironmentVariableA(const char *lpName, char *lpBuffer, uint32_t nSize);
extern void *   HX_STDCALL CreateFileA(const char *name, uint32_t acc, uint32_t share,
                                       void *sa, uint32_t disp, uint32_t flags, void *tmpl);
extern HX_BOOL  HX_STDCALL WriteFile(void *hFile, const void *buf, uint32_t nBytes,
                                     uint32_t *lpWritten, void *lpOverlapped);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObj);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *hIn, uint32_t *lpCount);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *hIn, HX_INPUT_RECORD *lpBuf,
                                             uint32_t nLen, uint32_t *lpRead);
extern void     HX_STDCALL Sleep(uint32_t dwMs);
extern void     HX_STDCALL ExitProcess(uint32_t uExitCode) __attribute__((noreturn));

/* WINMM imports */
extern uint32_t HX_STDCALL timeGetTime(void);
extern uint32_t HX_STDCALL waveOutGetNumDevs(void);
extern uint32_t HX_STDCALL waveOutGetDevCapsA(uint32_t id, HX_WAVEOUTCAPSA *pwoc, uint32_t cb);
extern uint32_t HX_STDCALL waveOutOpen(void **phwo, uint32_t id, const HX_WAVEFORMATEX *pwfx,
                                       uint32_t cb, uint32_t inst, uint32_t fdw);
extern uint32_t HX_STDCALL waveOutPrepareHeader(void *hwo, HX_WAVEHDR *pwh, uint32_t cb);
extern uint32_t HX_STDCALL waveOutWrite(void *hwo, HX_WAVEHDR *pwh, uint32_t cb);
extern uint32_t HX_STDCALL waveOutUnprepareHeader(void *hwo, HX_WAVEHDR *pwh, uint32_t cb);
extern uint32_t HX_STDCALL waveOutReset(void *hwo);
extern uint32_t HX_STDCALL waveOutClose(void *hwo);
extern uint32_t HX_STDCALL waveOutSetVolume(void *hwo, uint32_t dwVolume);
extern uint32_t HX_STDCALL waveOutGetVolume(void *hwo, uint32_t *pdwVolume);
extern uint32_t HX_STDCALL waveOutGetPosition(void *hwo, HX_MMTIME *pmmt, uint32_t cb);

extern uint32_t HX_STDCALL midiOutGetNumDevs(void);
extern uint32_t HX_STDCALL midiOutGetDevCapsA(uint32_t id, HX_MIDIOUTCAPSA *pmoc, uint32_t cb);
extern uint32_t HX_STDCALL midiOutOpen(void **phmo, uint32_t id, uint32_t cb, uint32_t inst, uint32_t fdw);
extern uint32_t HX_STDCALL midiOutShortMsg(void *hmo, uint32_t msg);
extern uint32_t HX_STDCALL midiOutPrepareHeader(void *hmo, HX_MIDIHDR *pmh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutLongMsg(void *hmo, HX_MIDIHDR *pmh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutUnprepareHeader(void *hmo, HX_MIDIHDR *pmh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutReset(void *hmo);
extern uint32_t HX_STDCALL midiOutClose(void *hmo);
extern uint32_t HX_STDCALL midiOutSetVolume(void *hmo, uint32_t dwVolume);
extern uint32_t HX_STDCALL midiOutGetVolume(void *hmo, uint32_t *pdwVolume);

/* SB16.DLL diagnostic import */
extern uint64_t HX_STDCALL SndGetDMABuffer(void);

/* Two ping-pong 17640-frame buffers (~0.40 s each @ 44.1 kHz 16-bit stereo = 70560 B) */
#define PCM_FRAMES   17640u
#define PCM_BYTES    (PCM_FRAMES * 4u)
#define PCM8_FRAMES  8820u
#define PCM8_BYTES   (PCM8_FRAMES * 2u)

static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;
static int16_t g_pcm[2][PCM_FRAMES * 2u];
static uint8_t g_pcm8[2][PCM8_FRAMES * 2u];
static HX_WAVEHDR g_wh[2];
static int32_t g_use_8bit = 0;

static uint32_t c_len(const char *s) { uint32_t n = 0u; while (s[n]) n++; return n; }

static void emit_str(const char *s) {
    uint32_t len = c_len(s), w = 0u;
    if (g_hOut && g_hOut != INVALID_HANDLE_VALUE) WriteFile(g_hOut, s, len, &w, HX_NULL);
    if (g_hLog && g_hLog != INVALID_HANDLE_VALUE) WriteFile(g_hLog, s, len, &w, HX_NULL);
}

static void emit_u32(uint32_t v) {
    char b[16], r[16];
    int i = 0, j = 0;
    if (!v) { b[i++] = '0'; }
    else {
        while (v) { uint32_t q = v / 10u; r[j++] = (char)('0' + (v - q * 10u)); v = q; }
        while (j) b[i++] = r[--j];
    }
    b[i] = '\0';
    emit_str(b);
}

static void emit_hex8(uint32_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char b[11];
    b[0] = '0'; b[1] = 'x';
    for (int i = 0; i < 8; i++) b[2 + i] = hx[(v >> (28 - i * 4)) & 0xFu];
    b[10] = '\0';
    emit_str(b);
}

HX_NO_SSE static void emit_hex2(uint8_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char b[3];
    b[0] = hx[(v >> 4) & 0xFu];
    b[1] = hx[ v       & 0xFu];
    b[2] = '\0';
    emit_str(b);
}

HX_NO_SSE static void emit_hex4(uint16_t v) {
    emit_hex2((uint8_t)(v >> 8));
    emit_hex2((uint8_t)(v & 0xFFu));
}

HX_NO_SSE static uint8_t sb_mix_rd(uint16_t base, uint8_t reg) {
    hx_outb((uint16_t)(base + 4u), reg);
    hx_io_wait();
    return hx_inb((uint16_t)(base + 5u));
}

HX_NO_SSE static uint16_t dma_rd16(uint16_t ff_port, uint16_t reg_port) {
    hx_outb(ff_port, 0x00u);
    hx_io_wait();
    uint8_t lo = hx_inb(reg_port);
    uint8_t hi = hx_inb(reg_port);
    return (uint16_t)(((uint16_t)hi << 8) | lo);
}

HX_NO_SSE static uint16_t parse_blaster_base(void) {
    char buf[128];
    uint32_t n = GetEnvironmentVariableA("BLASTER", buf, sizeof(buf));
    if (n == 0u || n >= sizeof(buf)) return 0u;
    buf[n] = '\0';
    const char *p = buf;
    while (*p) {
        uint8_t c = (uint8_t)*p++;
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32u);
        if (c == 'a') {
            uint32_t v = 0u;
            while (*p) {
                uint8_t d = (uint8_t)*p;
                if (d >= 'A' && d <= 'Z') d = (uint8_t)(d + 32u);
                if (d >= '0' && d <= '9') v = (v << 4) | (uint32_t)(d - '0');
                else if (d >= 'a' && d <= 'f') v = (v << 4) | (uint32_t)(d - 'a' + 10u);
                else break;
                p++;
            }
            return (v != 0u) ? (uint16_t)v : 0x220u;
        }
        while (*p && *p != ' ') p++;
        while (*p == ' ') p++;
    }
    return 0x220u;
}

HX_NO_SSE static void emit_sb_diag(const char *tag, uint16_t base, void *hwo) {
    if (base == 0u) return;
    uint8_t m30 = sb_mix_rd(base, 0x30u), m31 = sb_mix_rd(base, 0x31u);
    uint8_t m32 = sb_mix_rd(base, 0x32u), m33 = sb_mix_rd(base, 0x33u);
    uint8_t m34 = sb_mix_rd(base, 0x34u), m35 = sb_mix_rd(base, 0x35u);
    uint8_t m80 = sb_mix_rd(base, 0x80u), m81 = sb_mix_rd(base, 0x81u), m82 = sb_mix_rd(base, 0x82u);
    uint16_t d5a = dma_rd16(0xD8u, 0xC4u), d5c = dma_rd16(0xD8u, 0xC6u);
    uint16_t d1a = dma_rd16(0x0Cu, 0x02u), d1c = dma_rd16(0x0Cu, 0x03u);
    uint8_t imr = hx_inb(0x21u);
    hx_outb(0x20u, 0x0Au);
    uint8_t irr = hx_inb(0x20u);
    HX_MMTIME mmt;
    mmt.wType = TIME_BYTES;
    mmt.u.cb  = 0u;
    if (hwo) (void)waveOutGetPosition(hwo, &mmt, sizeof(mmt));

    emit_str("  "); emit_str(tag); emit_str(": M30=");
    emit_hex2(m30); emit_str("/"); emit_hex2(m31);
    emit_str(" M32="); emit_hex2(m32); emit_str("/"); emit_hex2(m33);
    emit_str(" M34="); emit_hex2(m34); emit_str("/"); emit_hex2(m35);
    emit_str(" M80="); emit_hex2(m80);
    emit_str(" M81="); emit_hex2(m81);
    emit_str(" M82="); emit_hex2(m82);
    emit_str(" D5="); emit_hex4(d5a); emit_str("/"); emit_hex4(d5c);
    emit_str(" D1="); emit_hex4(d1a); emit_str("/"); emit_hex4(d1c);
    emit_str(" IMR="); emit_hex2(imr);
    emit_str(" IRR="); emit_hex2(irr);
    emit_str(" POS="); emit_u32(mmt.u.cb);
    emit_str("\r\n");
}

static const char *next_arg(const char **pp, char *out, uint32_t sz) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') { *pp = p; return HX_NULL; }
    uint32_t q = 0u;
    if (*p == '"') { q = 1u; p++; }
    uint32_t i = 0u;
    while (*p && (q ? (*p != '"') : (*p != ' ' && *p != '\t'))) {
        if (i + 1u < sz) out[i++] = *p;
        p++;
    }
    if (q && *p == '"') p++;
    out[i] = '\0';
    *pp = p;
    return out;
}

static int32_t str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        uint8_t ca = (uint8_t)*a++, cb = (uint8_t)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (uint8_t)(ca + 32u);
        if (cb >= 'A' && cb <= 'Z') cb = (uint8_t)(cb + 32u);
        if (ca != cb) return 0;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static int32_t str_contains_ci(const char *hay, const char *needle) {
    for (uint32_t i = 0u; hay[i] != '\0'; i++) {
        uint32_t j = 0u;
        while (needle[j] != '\0' && hay[i + j] != '\0') {
            uint8_t a = (uint8_t)hay[i + j];
            uint8_t b = (uint8_t)needle[j];
            if (a >= 'A' && a <= 'Z') a = (uint8_t)(a + 32u);
            if (b >= 'A' && b <= 'Z') b = (uint8_t)(b + 32u);
            if (a != b) break;
            j++;
        }
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static uint32_t midi_msg(uint8_t st, uint8_t d1, uint8_t d2) {
    return (uint32_t)st | ((uint32_t)d1 << 8) | ((uint32_t)d2 << 16);
}

static void emit_env(const char *name) {
    char buf[128];
    uint32_t n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    emit_str("  "); emit_str(name); emit_str("=");
    if (n > 0u && n < sizeof(buf)) {
        buf[n] = '\0';
        emit_str(buf);
    } else {
        emit_str("(unset)");
    }
    emit_str("\r\n");
}

static void send_gm_reset(void *hmo) {
    static uint8_t gm_on[6] = { 0xF0u, 0x7Eu, 0x7Fu, 0x09u, 0x01u, 0xF7u };
    HX_MIDIHDR mh;
    for (uint32_t i = 0u; i < sizeof(mh); i++) ((uint8_t *)&mh)[i] = 0u;
    mh.lpData = (char *)gm_on;
    mh.dwBufferLength = sizeof(gm_on);
    if (midiOutPrepareHeader(hmo, &mh, sizeof(mh)) == 0u) {
        if (midiOutLongMsg(hmo, &mh, sizeof(mh)) == 0u) {
            uint32_t t0 = timeGetTime();
            while ((timeGetTime() - t0) < 500u) {
                if (mh.dwFlags & MHDR_DONE) break;
                Sleep(2u);
            }
        }
        (void)midiOutUnprepareHeader(hmo, &mh, sizeof(mh));
    }
    Sleep(60u); /* Allow external Roland SCB-55 / GS modules to complete reset */
}

/* Simple 64-entry sine LUT (-16384..+16384) for zero-libm beacon synthesis */
static const int16_t g_sin64[64] = {
        0,  1606,  3196,  4756,  6270,  7723,  9102, 10394,
    11585, 12665, 13623, 14449, 15137, 15679, 16069, 16305,
    16384, 16305, 16069, 15679, 15137, 14449, 13623, 12665,
    11585, 10394,  9102,  7723,  6270,  4756,  3196,  1606,
        0, -1606, -3196, -4756, -6270, -7723, -9102,-10394,
   -11585,-12665,-13623,-14449,-15137,-15679,-16069,-16305,
   -16384,-16305,-16069,-15679,-15137,-14449,-13623,-12665,
   -11585,-10394, -9102, -7723, -6270, -4756, -3196, -1606
};

static void fill_beacon_buf(int16_t *dst, uint32_t toggle) {
    /* Rhythmic dual-tone beacon: 440 Hz or 660 Hz pulse with smooth decay envelope */
    uint32_t step = toggle ? 42117u : 28078u; /* (660|440) * 64 * 65536 / 44100 */
    uint32_t phase = 0u;
    for (uint32_t i = 0u; i < PCM_FRAMES; i++) {
        int32_t env = 0;
        if (i < 13230u) { /* 0.30s tone + 0.10s gap */
            if (i < 441u) env = (int32_t)((i * 256u) / 441u);
            else          env = 256 - (int32_t)(((i - 441u) * 200u) / 12789u);
            if (env < 0) env = 0;
        }
        int32_t s = ((int32_t)g_sin64[(phase >> 16) & 63u] * env) >> 8;
        dst[i * 2u]      = (int16_t)s;
        dst[i * 2u + 1u] = (int16_t)s;
        phase += step;
    }
}

static void fill_beacon_buf8(uint8_t *dst, uint32_t toggle) {
    uint32_t step = toggle ? 84234u : 56156u; /* (660|440) * 64 * 65536 / 22050 */
    uint32_t phase = 0u;
    for (uint32_t i = 0u; i < PCM8_FRAMES; i++) {
        int32_t env = 0;
        if (i < 6615u) {
            if (i < 220u) env = (int32_t)((i * 256u) / 220u);
            else          env = 256 - (int32_t)(((i - 220u) * 200u) / 6395u);
            if (env < 0) env = 0;
        }
        int32_t s = ((int32_t)g_sin64[(phase >> 16) & 63u] * env) >> 8;
        int32_t u = 128 + (s >> 8);
        if (u < 0) u = 0;
        if (u > 255) u = 255;
        dst[i * 2u]      = (uint8_t)u;
        dst[i * 2u + 1u] = (uint8_t)u;
        phase += step;
    }
}

static void pump_wave(void *hwo, uint32_t *toggle) {
    for (uint32_t i = 0u; i < 2u; i++) {
        if (g_wh[i].dwFlags & WHDR_DONE) {
            if (g_use_8bit) fill_beacon_buf8(g_pcm8[i], *toggle);
            else            fill_beacon_buf(g_pcm[i], *toggle);
            *toggle ^= 1u;
            (void)waveOutWrite(hwo, &g_wh[i], sizeof(HX_WAVEHDR));
        }
    }
}

/* Lively 8-step GM melody + bass + kick/snare groove */
static const uint8_t g_mel[8]  = { 60u, 64u, 67u, 72u, 67u, 64u, 62u, 67u };
static const uint8_t g_bass[8] = { 48u, 48u, 55u, 55u, 45u, 45u, 43u, 50u };

static void midi_step(void *hmo, uint32_t step_idx) {
    uint32_t prev = (step_idx + 7u) & 7u;
    uint32_t cur  = step_idx & 7u;
    (void)midiOutShortMsg(hmo, midi_msg(0x80u, g_mel[prev], 0u));
    (void)midiOutShortMsg(hmo, midi_msg(0x81u, g_bass[prev], 0u));
    (void)midiOutShortMsg(hmo, midi_msg(0x90u, g_mel[cur], 112u));
    (void)midiOutShortMsg(hmo, midi_msg(0x91u, g_bass[cur], 100u));
    if ((cur & 1u) == 0u) {
        (void)midiOutShortMsg(hmo, midi_msg(0x99u, 36u, 118u)); /* Kick */
    } else {
        (void)midiOutShortMsg(hmo, midi_msg(0x99u, 38u, 108u)); /* Snare */
    }
}

static uint32_t poll_key(void) {
    if (!g_hIn || g_hIn == INVALID_HANDLE_VALUE) return 0u;
    uint32_t cnt = 0u;
    if (!GetNumberOfConsoleInputEvents(g_hIn, &cnt) || cnt == 0u) return 0u;
    HX_INPUT_RECORD ir;
    uint32_t rd = 0u;
    while (cnt > 0u) {
        if (!ReadConsoleInputA(g_hIn, &ir, 1u, &rd) || rd == 0u) break;
        cnt--;
        if (ir.EventType == KEY_EVENT && ir.bKeyDown) {
            if (ir.wVirtualKeyCode == VK_ESCAPE) return 27u;
            uint8_t ch = (uint8_t)(ir.UnicodeChar & 0xFFu);
            if (ch >= 'a' && ch <= 'z') ch = (uint8_t)(ch - 32u);
            if (ch != 0u) return (uint32_t)ch;
        }
    }
    return 0u;
}

static uint32_t pack_lr(uint32_t l_pct, uint32_t r_pct) {
    uint32_t l16 = (l_pct * 65535u + 50u) / 100u;
    uint32_t r16 = (r_pct * 65535u + 50u) / 100u;
    if (l16 > 65535u) l16 = 65535u;
    if (r16 > 65535u) r16 = 65535u;
    return l16 | (r16 << 16);
}

static void print_mix_status(uint32_t w_l, uint32_t w_r, uint32_t w_mute, uint32_t m_pct, uint32_t m_mute) {
    emit_str("  MIX: WAVE L="); emit_u32(w_mute ? 0u : w_l);
    emit_str("% R="); emit_u32(w_mute ? 0u : w_r);
    emit_str("% | MIDI="); emit_u32(m_mute ? 0u : m_pct);
    emit_str("%\r\n");
}

void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);

    const char *cmdline = GetCommandLineA();
    int32_t interactive = 0;
    char log_name[64];
    {
        const char *def = "VOL_LOG.TXT";
        uint32_t i = 0u;
        while (def[i]) { log_name[i] = def[i]; i++; }
        log_name[i] = '\0';
    }
    if (cmdline) {
        const char *cp = cmdline;
        char tok[64];
        (void)next_arg(&cp, tok, sizeof(tok));
        while (next_arg(&cp, tok, sizeof(tok))) {
            if (str_eq_ci(tok, "--interactive")) interactive = 1;
            else if (str_eq_ci(tok, "--8bit"))   g_use_8bit = 1;
            else if (str_eq_ci(tok, "--log") && next_arg(&cp, tok, sizeof(tok))) {
                uint32_t i = 0u;
                while (tok[i] && i + 1u < sizeof(log_name)) { log_name[i] = tok[i]; i++; }
                log_name[i] = '\0';
            }
        }
    }

    if (!interactive) {
        g_hLog = CreateFileA(log_name, GENERIC_WRITE, 0u, HX_NULL,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    }

    uint16_t sb_base = parse_blaster_base();

    emit_str("=== HX-DOS-X VOLTEST (WinMM Independent Volume + GM) ===\r\n");
    emit_str(g_use_8bit ? "  FMT=22050Hz 8b Stereo (DMA1)\r\n" : "  FMT=44100Hz 16b Stereo (DMA5)\r\n");
    emit_env("BLASTER");
    emit_env("HX_AUDIO");
    emit_env("HX_MIDI");
    emit_env("HX_GM_CFG");

    int32_t ok = 1;
    uint32_t wdevs = waveOutGetNumDevs();
    uint32_t mdevs = midiOutGetNumDevs();
    HX_WAVEOUTCAPSA woc;
    HX_MIDIOUTCAPSA moc;
    for (uint32_t i = 0u; i < sizeof(woc); i++) ((uint8_t *)&woc)[i] = 0u;
    for (uint32_t i = 0u; i < sizeof(moc); i++) ((uint8_t *)&moc)[i] = 0u;

    uint32_t wcaps_rc = waveOutGetDevCapsA(0u, &woc, sizeof(woc));
    uint32_t mcaps_rc = midiOutGetDevCapsA(0u, &moc, sizeof(moc));

    emit_str("  WAVE DEVS="); emit_u32(wdevs);
    emit_str(" SUPP="); emit_hex8(woc.dwSupport);
    emit_str(" | MIDI DEVS="); emit_u32(mdevs);
    emit_str(" SUPP="); emit_hex8(moc.dwSupport);
    emit_str("\r\n");

    if (wdevs == 0u || mdevs == 0u || wcaps_rc != 0u || mcaps_rc != 0u ||
        (woc.dwSupport & (WAVECAPS_VOLUME | WAVECAPS_LRVOLUME)) != (WAVECAPS_VOLUME | WAVECAPS_LRVOLUME) ||
        (moc.dwSupport & MIDICAPS_VOLUME) == 0u) {
        emit_str("VOLTEST_RESULT=FAIL (caps/device)\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    HX_WAVEFORMATEX wfx;
    wfx.wFormatTag      = 1u;
    wfx.nChannels       = 2u;
    wfx.nSamplesPerSec  = g_use_8bit ? 22050u : 44100u;
    wfx.nBlockAlign     = g_use_8bit ? 2u : 4u;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
    wfx.wBitsPerSample  = g_use_8bit ? 8u : 16u;
    wfx.cbSize          = 0u;

    void *hwo = HX_NULL;
    void *hmo = HX_NULL;
    if (waveOutOpen(&hwo, 0u, &wfx, 0u, 0u, 0u) != 0u || !hwo ||
        midiOutOpen(&hmo, 0u, 0u, 0u, 0u) != 0u || !hmo) {
        emit_str("VOLTEST_RESULT=FAIL (open)\r\n");
        if (hwo) waveOutClose(hwo);
        if (hmo) midiOutClose(hmo);
        if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
        ExitProcess(1u);
    }

    uint64_t dmab = SndGetDMABuffer();
    emit_str("  DMA_BUF="); emit_hex8((uint32_t)(dmab & 0xFFFFFFFFu));
    emit_str(":"); emit_u32((uint32_t)(dmab >> 32)); emit_str("\r\n");

    /* Reset external/wavetable MIDI module to GM and init channel volumes explicitly */
    send_gm_reset(hmo);
    static const uint8_t init_chs[3] = { 0u, 1u, 9u };
    for (uint32_t i = 0u; i < 3u; i++) {
        uint8_t st = (uint8_t)(0xB0u | init_chs[i]);
        (void)midiOutShortMsg(hmo, midi_msg(st, 7u, 115u));  /* Channel Volume */
        (void)midiOutShortMsg(hmo, midi_msg(st, 11u, 127u)); /* Expression */
        (void)midiOutShortMsg(hmo, midi_msg(st, 10u, 64u));  /* Center Pan */
    }
    /* Setup GM instruments: Ch 0 Acoustic Piano, Ch 1 Fingered Bass */
    (void)midiOutShortMsg(hmo, midi_msg(0xC0u, 0u, 0u));
    (void)midiOutShortMsg(hmo, midi_msg(0xC1u, 33u, 0u));
    (void)waveOutSetVolume(hwo, 0xFFFFFFFFu);
    (void)midiOutSetVolume(hmo, 0xFFFFFFFFu);

    emit_sb_diag("SB_PRE", sb_base, hwo);

    uint32_t toggle = 0u;
    for (uint32_t i = 0u; i < 2u; i++) {
        for (uint32_t k = 0u; k < sizeof(HX_WAVEHDR); k++) ((uint8_t *)&g_wh[i])[k] = 0u;
        if (g_use_8bit) {
            fill_beacon_buf8(g_pcm8[i], toggle);
            g_wh[i].lpData         = (char *)g_pcm8[i];
            g_wh[i].dwBufferLength = PCM8_BYTES;
        } else {
            fill_beacon_buf(g_pcm[i], toggle);
            g_wh[i].lpData         = (char *)g_pcm[i];
            g_wh[i].dwBufferLength = PCM_BYTES;
        }
        toggle ^= 1u;
        (void)waveOutPrepareHeader(hwo, &g_wh[i], sizeof(HX_WAVEHDR));
        (void)waveOutWrite(hwo, &g_wh[i], sizeof(HX_WAVEHDR));
    }

    uint32_t step_idx = 0u;
    uint32_t last_midi_ms = timeGetTime();
    midi_step(hmo, step_idx++);

    if (interactive) {
        emit_str("  Keys: Q/A=Wave +/-10%, W/S=MIDI +/-10%, L/R/C=Wave Pan, 1/2=Mute, ESC=Quit\r\n");
        uint32_t w_l = 100u, w_r = 100u, w_mute = 0u;
        uint32_t m_pct = 100u, m_mute = 0u;
        print_mix_status(w_l, w_r, w_mute, m_pct, m_mute);
        for (;;) {
            pump_wave(hwo, &toggle);
            uint32_t now = timeGetTime();
            if ((now - last_midi_ms) >= 320u) {
                last_midi_ms = now;
                midi_step(hmo, step_idx++);
            }
            uint32_t k = poll_key();
            if (k == 27u) break;
            if (k != 0u) {
                int32_t changed = 1;
                if (k == 'Q')      { if (w_l < 100u) w_l += 10u; if (w_r < 100u) w_r += 10u; w_mute = 0u; }
                else if (k == 'A') { w_l = (w_l >= 10u) ? (w_l - 10u) : 0u; w_r = (w_r >= 10u) ? (w_r - 10u) : 0u; }
                else if (k == 'W') { if (m_pct < 100u) m_pct += 10u; m_mute = 0u; }
                else if (k == 'S') { m_pct = (m_pct >= 10u) ? (m_pct - 10u) : 0u; }
                else if (k == 'L') { w_l = 100u; w_r = 0u; w_mute = 0u; }
                else if (k == 'R') { w_l = 0u; w_r = 100u; w_mute = 0u; }
                else if (k == 'C') { w_l = 100u; w_r = 100u; w_mute = 0u; }
                else if (k == '1') { w_mute ^= 1u; }
                else if (k == '2') { m_mute ^= 1u; }
                else changed = 0;

                if (changed) {
                    (void)waveOutSetVolume(hwo, w_mute ? 0u : pack_lr(w_l, w_r));
                    (void)midiOutSetVolume(hmo, m_mute ? 0u : pack_lr(m_pct, m_pct));
                    print_mix_status(w_l, w_r, w_mute, m_pct, m_mute);
                }
            }
            Sleep(15u);
        }
    } else {
        typedef struct {
            const char *label;
            uint32_t    wave_vol;
            uint32_t    midi_vol;
            uint32_t    dur_ms;
        } VOL_STAGE;

        static const VOL_STAGE stages[7] = {
            { "S1 Both 100%       ", 0xFFFFFFFFu, 0xFFFFFFFFu, 2500u },
            { "S2 MIDI 25% W 100% ", 0xFFFFFFFFu, 0x40004000u, 2500u },
            { "S3 MIDI 0%  W 100% ", 0xFFFFFFFFu, 0x00000000u, 2500u },
            { "S4 Wave 25% M 100% ", 0x40004000u, 0xFFFFFFFFu, 2500u },
            { "S5 Wave L-only M25%", 0x0000FFFFu, 0x40004000u, 2500u },
            { "S5 Wave R-only M25%", 0xFFFF0000u, 0x40004000u, 2500u },
            { "S6 Wave 0%  M 100% ", 0x00000000u, 0xFFFFFFFFu, 2500u }
        };

        int32_t did_diag120 = 0;
        for (uint32_t si = 0u; si < 7u; si++) {
            uint32_t wr = waveOutSetVolume(hwo, stages[si].wave_vol);
            uint32_t mr = midiOutSetVolume(hmo, stages[si].midi_vol);
            uint32_t wv_rb = 0xDEADBEEFu, mv_rb = 0xDEADBEEFu;
            uint32_t wg = waveOutGetVolume(hwo, &wv_rb);
            uint32_t mg = midiOutGetVolume(hmo, &mv_rb);
            int32_t st_ok = (wr == 0u && mr == 0u && wg == 0u && mg == 0u &&
                             wv_rb == stages[si].wave_vol && mv_rb == stages[si].midi_vol);
            if (!st_ok) ok = 0;

            emit_str("  "); emit_str(stages[si].label);
            emit_str(" W="); emit_hex8(wv_rb);
            emit_str(" M="); emit_hex8(mv_rb);
            if ((si == 4u || si == 5u) && sb_base != 0u) {
                emit_str(" M32=");
                emit_hex2(sb_mix_rd(sb_base, 0x32u));
                emit_str("/");
                emit_hex2(sb_mix_rd(sb_base, 0x33u));
            }
            emit_str(st_ok ? " [OK]\r\n" : " [FAIL]\r\n");

            uint32_t t0 = timeGetTime();
            while ((timeGetTime() - t0) < stages[si].dur_ms) {
                pump_wave(hwo, &toggle);
                if (!did_diag120 && si == 0u && (timeGetTime() - t0) >= 120u) {
                    did_diag120 = 1;
                    emit_sb_diag("SB_120MS", sb_base, hwo);
                }
                uint32_t now = timeGetTime();
                if ((now - last_midi_ms) >= 320u) {
                    last_midi_ms = now;
                    midi_step(hmo, step_idx++);
                }
                if (poll_key() == 27u) {
                    si = 7u;
                    break;
                }
                Sleep(15u);
            }
        }

        /* Log DMA waveOut play position to confirm IRQ/DMA advancement */
        HX_MMTIME mmt;
        mmt.wType = TIME_BYTES;
        mmt.u.cb  = 0u;
        (void)waveOutGetPosition(hwo, &mmt, sizeof(mmt));
        emit_str("  WAVE_POS="); emit_u32(mmt.u.cb); emit_str("\r\n");

        /* Verify midiOutReset preserves WinMM MIDI master volume */
        (void)midiOutSetVolume(hmo, 0x40004000u);
        (void)midiOutReset(hmo);
        uint32_t mv_rst = 0u;
        uint32_t rc_rst = midiOutGetVolume(hmo, &mv_rst);
        int32_t rst_ok = (rc_rst == 0u && mv_rst == 0x40004000u);
        if (!rst_ok) ok = 0;
        emit_str("  RESET_PERSIST="); emit_str(rst_ok ? "PASS" : "FAIL");
        emit_str(" M="); emit_hex8(mv_rst); emit_str("\r\n");
    }

    (void)waveOutSetVolume(hwo, 0xFFFFFFFFu);
    (void)midiOutSetVolume(hmo, 0xFFFFFFFFu);
    (void)midiOutReset(hmo);
    (void)midiOutClose(hmo);
    (void)waveOutReset(hwo);
    for (uint32_t i = 0u; i < 2u; i++) {
        (void)waveOutUnprepareHeader(hwo, &g_wh[i], sizeof(HX_WAVEHDR));
    }
    (void)waveOutClose(hwo);

    if (!interactive) {
        emit_str("VOLTEST_RESULT=");
        emit_str(ok ? "PASS\r\n" : "FAIL\r\n");
    }
    if (g_hLog != INVALID_HANDLE_VALUE) CloseHandle(g_hLog);
    ExitProcess(ok ? 0u : 1u);
}
