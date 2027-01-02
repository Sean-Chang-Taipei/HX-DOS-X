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

extern uint32_t HX_STDCALL midiOutGetNumDevs(void);
extern uint32_t HX_STDCALL midiOutGetDevCapsA(uint32_t id, HX_MIDIOUTCAPSA *pmoc, uint32_t cb);
extern uint32_t HX_STDCALL midiOutOpen(void **phmo, uint32_t id, uint32_t cb, uint32_t inst, uint32_t fdw);
extern uint32_t HX_STDCALL midiOutShortMsg(void *hmo, uint32_t msg);
extern uint32_t HX_STDCALL midiOutReset(void *hmo);
extern uint32_t HX_STDCALL midiOutClose(void *hmo);
extern uint32_t HX_STDCALL midiOutSetVolume(void *hmo, uint32_t dwVolume);
extern uint32_t HX_STDCALL midiOutGetVolume(void *hmo, uint32_t *pdwVolume);

/* Two ping-pong 17640-frame buffers (~0.40 s each @ 44.1 kHz 16-bit stereo = 70560 B) */
#define PCM_FRAMES  17640u
#define PCM_BYTES   (PCM_FRAMES * 4u)

static void *g_hOut = HX_NULL;
static void *g_hIn  = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;
static int16_t g_pcm[2][PCM_FRAMES * 2u];
static HX_WAVEHDR g_wh[2];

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

static void pump_wave(void *hwo, uint32_t *toggle) {
    for (uint32_t i = 0u; i < 2u; i++) {
        if (g_wh[i].dwFlags & WHDR_DONE) {
            fill_beacon_buf(g_pcm[i], *toggle);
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
    int32_t interactive = (cmdline && str_contains_ci(cmdline, "--interactive")) ? 1 : 0;

    if (!interactive) {
        g_hLog = CreateFileA("VOL_LOG.TXT", GENERIC_WRITE, 0u, HX_NULL,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    }

    emit_str("=== HX-DOS-X VOLTEST (WinMM Independent Volume + GM) ===\r\n");
    char gm_env[128];
    uint32_t glen = GetEnvironmentVariableA("HX_GM_CFG", gm_env, sizeof(gm_env));
    if (glen > 0u && glen < sizeof(gm_env)) {
        gm_env[glen] = '\0';
        emit_str("  HX_GM_CFG="); emit_str(gm_env); emit_str("\r\n");
    } else {
        emit_str("  HX_GM_CFG=(unset)\r\n");
    }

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
    wfx.nSamplesPerSec  = 44100u;
    wfx.nBlockAlign     = 4u;
    wfx.nAvgBytesPerSec = 44100u * 4u;
    wfx.wBitsPerSample  = 16u;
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

    /* Setup GM instruments: Ch 0 Acoustic Piano, Ch 1 Fingered Bass */
    (void)midiOutShortMsg(hmo, midi_msg(0xC0u, 0u, 0u));
    (void)midiOutShortMsg(hmo, midi_msg(0xC1u, 33u, 0u));
    (void)waveOutSetVolume(hwo, 0xFFFFFFFFu);
    (void)midiOutSetVolume(hmo, 0xFFFFFFFFu);

    uint32_t toggle = 0u;
    for (uint32_t i = 0u; i < 2u; i++) {
        for (uint32_t k = 0u; k < sizeof(HX_WAVEHDR); k++) ((uint8_t *)&g_wh[i])[k] = 0u;
        fill_beacon_buf(g_pcm[i], toggle);
        toggle ^= 1u;
        g_wh[i].lpData         = (char *)g_pcm[i];
        g_wh[i].dwBufferLength = PCM_BYTES;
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
            { "S5 Wave L-only M25%", 0x0000FFFFu, 0x40004000u, 1250u },
            { "S5 Wave R-only M25%", 0xFFFF0000u, 0x40004000u, 1250u },
            { "S6 Wave 0%  M 100% ", 0x00000000u, 0xFFFFFFFFu, 2500u }
        };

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
            emit_str(st_ok ? " [OK]\r\n" : " [FAIL]\r\n");

            uint32_t t0 = timeGetTime();
            while ((timeGetTime() - t0) < stages[si].dur_ms) {
                pump_wave(hwo, &toggle);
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
