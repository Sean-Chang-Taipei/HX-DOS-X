/*
 * HXMIDI.EXE - Freestanding Real-Hardware SMF .MID CLI Player for HX-DOS-X
 *
 * Drives WINMM.DLL midiOut -> SB16.DLL MPU-401 (SCB-55) / GF1 Wavetable GM / MT-32 / UART.
 *
 * Usage:
 *   HXMIDI [--gm | --mt32 | --auto | --ext | --mpu | --sb16] [--gs] [--seconds N] <file.mid>
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"

#define STD_INPUT_HANDLE  ((uint32_t)-10)
#define STD_OUTPUT_HANDLE ((uint32_t)-11)
#define HX_GENERIC_READ   0x80000000u
#define HX_FILE_SHARE_RD  0x00000001u
#define HX_OPEN_EXISTING  3u
#define HX_FILE_ATTR_NORM 0x00000080u
#define HX_INVALID_HANDLE ((void *)(intptr_t)-1)
#define HX_MEM_COMMIT     0x00001000u
#define HX_MEM_RELEASE    0x00008000u
#define HX_PAGE_RW        0x00000004u
#define MHDR_DONE         0x00000001u
#define KEY_EVENT         0x0001u
#define VK_ESCAPE         0x1Bu
#define VK_SPACE          0x20u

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

/* DKRNL32 / WINMM / SB16 imports */
extern void *   HX_STDCALL GetStdHandle(uint32_t n);
extern char *   HX_STDCALL GetCommandLineA(void);
extern uint32_t HX_STDCALL GetEnvironmentVariableA(const char *n, char *b, uint32_t sz);
extern HX_BOOL  HX_STDCALL SetEnvironmentVariableA(const char *n, const char *v);
extern HX_BOOL  HX_STDCALL WriteFile(void *h, const void *b, uint32_t n, uint32_t *w, void *ov);
extern void *   HX_STDCALL CreateFileA(const char *p, uint32_t acc, uint32_t sh, void *sec, uint32_t disp, uint32_t attr, void *tpl);
extern HX_BOOL  HX_STDCALL ReadFile(void *hf, void *b, uint32_t n, uint32_t *nr, void *ov);
extern uint32_t HX_STDCALL GetFileSize(void *hf, uint32_t *hi);
extern HX_BOOL  HX_STDCALL CloseHandle(void *h);
extern void *   HX_STDCALL VirtualAlloc(void *a, uint32_t sz, uint32_t t, uint32_t p);
extern HX_BOOL  HX_STDCALL VirtualFree(void *a, uint32_t sz, uint32_t t);
extern HX_BOOL  HX_STDCALL GetNumberOfConsoleInputEvents(void *h, uint32_t *c);
extern HX_BOOL  HX_STDCALL ReadConsoleInputA(void *h, HX_INPUT_RECORD *r, uint32_t l, uint32_t *rd);
extern void     HX_STDCALL Sleep(uint32_t ms);
extern void     HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));

extern uint32_t HX_STDCALL timeGetTime(void);
extern uint32_t HX_STDCALL midiOutGetNumDevs(void);
extern uint32_t HX_STDCALL midiOutGetDevCapsA(uint32_t id, HX_MIDIOUTCAPSA *caps, uint32_t cb);
extern uint32_t HX_STDCALL midiOutOpen(void **phmo, uint32_t id, uint32_t cb, uint32_t inst, uint32_t fl);
extern uint32_t HX_STDCALL midiOutShortMsg(void *hmo, uint32_t msg);
extern uint32_t HX_STDCALL midiOutPrepareHeader(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutLongMsg(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutUnprepareHeader(void *hmo, HX_MIDIHDR *mh, uint32_t cb);
extern uint32_t HX_STDCALL midiOutReset(void *hmo);
extern uint32_t HX_STDCALL midiOutClose(void *hmo);

extern uint64_t HX_STDCALL SndGetCaps(void);
extern uint32_t HX_STDCALL SndGetMidiPort(void);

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

/* ============================================================================
 * Standard MIDI File (SMF Format 0 & 1) Parser & Player
 * ============================================================================ */

#define MAX_TRACKS 32u

typedef struct {
    const uint8_t *start;
    const uint8_t *cur;
    const uint8_t *end;
    uint64_t       next_tick;
    uint8_t        run_status;
    uint8_t        done;
} smf_track_t;

static uint8_t     g_sysex[1024];
static smf_track_t g_tracks[MAX_TRACKS];

static uint16_t be16(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static uint32_t read_vlq(smf_track_t *t) {
    uint32_t v = 0u;
    for (int i = 0; i < 4 && t->cur < t->end; i++) {
        uint8_t b = *t->cur++;
        v = (v << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0u) break;
    }
    return v;
}

static void send_sysex_sync(void *hmo, const uint8_t *data, uint32_t len) {
    if (len == 0u || len > sizeof(g_sysex)) return;
    for (uint32_t i = 0u; i < len; i++) g_sysex[i] = data[i];
    HX_MIDIHDR mh;
    for (uint32_t i = 0u; i < sizeof(mh); i++) ((uint8_t *)&mh)[i] = 0u;
    mh.lpData = (char *)g_sysex;
    mh.dwBufferLength = len;
    if (midiOutPrepareHeader(hmo, &mh, sizeof(mh)) != 0u) return;
    if (midiOutLongMsg(hmo, &mh, sizeof(mh)) == 0u) {
        uint32_t t0 = timeGetTime();
        while ((timeGetTime() - t0) < 1000u) {
            if (mh.dwFlags & MHDR_DONE) break;
            Sleep(2u);
        }
    }
    (void)midiOutUnprepareHeader(hmo, &mh, sizeof(mh));
    /* Give external GS/GM/MT-32 modules (e.g. Roland SCB-55) time to finish reset */
    if ((len >= 6u && data[0] == 0xF0u && data[1] == 0x7Eu && data[2] == 0x7Fu &&
         data[3] == 0x09u && data[4] == 0x01u) ||
        (len >= 11u && data[0] == 0xF0u && data[1] == 0x41u && data[3] == 0x42u &&
         data[4] == 0x12u && data[5] == 0x40u && data[6] == 0x00u && data[7] == 0x7Fu &&
         data[8] == 0x00u) ||
        (len >= 10u && data[0] == 0xF0u && data[1] == 0x41u && data[3] == 0x16u &&
         data[4] == 0x12u && data[5] == 0x7Fu && data[6] == 0x00u && data[7] == 0x00u)) {
        Sleep(50u);
    }
}

static int32_t poll_key(void) {
    if (!g_hIn) return 0;
    uint32_t cnt = 0u;
    if (!GetNumberOfConsoleInputEvents(g_hIn, &cnt) || cnt == 0u) return 0;
    HX_INPUT_RECORD rec; uint32_t rd = 0u;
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

void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    g_hIn  = GetStdHandle(STD_INPUT_HANDLE);

    const char *cmd = GetCommandLineA();
    char tok[160], mid_path[160];
    mid_path[0] = '\0';
    const char *force_mode = HX_NULL;
    const char *force_audio = HX_NULL;
    uint32_t send_gs_reset = 0u;
    uint32_t max_seconds = 0u;

    (void)next_arg(&cmd, tok, sizeof(tok));
    while (next_arg(&cmd, tok, sizeof(tok))) {
        if (c_strieq(tok, "--gm"))        force_mode = "gm";
        else if (c_strieq(tok, "--mt32")) force_mode = "mt32";
        else if (c_strieq(tok, "--auto")) force_mode = "auto";
        else if (c_strieq(tok, "--ext"))  force_mode = "ext";
        else if (c_strieq(tok, "--mpu"))  force_mode = "mpu";
        else if (c_strieq(tok, "--sb16")) { force_audio = "sb16"; force_mode = "mpu"; }
        else if (c_strieq(tok, "--gs"))   send_gs_reset = 1u;
        else if (c_strieq(tok, "--seconds") || c_strieq(tok, "-s")) {
            if (next_arg(&cmd, tok, sizeof(tok))) max_seconds = parse_u32(tok);
        } else {
            uint32_t i = 0u;
            while (tok[i] && i + 1u < sizeof(mid_path)) { mid_path[i] = tok[i]; i++; }
            mid_path[i] = '\0';
        }
    }

    puts_c("=== HXMIDI (HX-DOS-X Real-Hardware MIDI Player) ===\r\n");
    if (mid_path[0] == '\0') {
        puts_c("Usage: HXMIDI [--gm|--mt32|--auto|--ext|--mpu|--sb16] [--gs] [--seconds N] <file.mid>\r\n");
        ExitProcess(1u);
    }
    if (force_audio) {
        (void)SetEnvironmentVariableA("HX_AUDIO", force_audio);
    }
    if (force_mode) {
        (void)SetEnvironmentVariableA("HX_MIDI", force_mode);
    }

    print_env("BLASTER");
    print_env("HX_AUDIO");
    print_env("ULTRASND");
    print_env("ULTRADIR");
    print_env("HX_MIDI");
    print_env("HX_MT32_CFG");

    uint32_t devs = midiOutGetNumDevs();
    puts_c("  midiOutGetNumDevs="); putu(devs);
    if (devs == 0u) {
        puts_c("\r\nERROR: no MIDI device available.\r\n");
        ExitProcess(1u);
    }
    HX_MIDIOUTCAPSA caps;
    for (uint32_t i = 0u; i < sizeof(caps); i++) ((uint8_t *)&caps)[i] = 0u;
    (void)midiOutGetDevCapsA(0u, &caps, sizeof(caps));
    puts_c("  Dev0='"); puts_c(caps.szPname); puts_c("'");
    uint64_t sc = SndGetCaps();
    puts_c("  Caps="); putx((uint32_t)(sc & 0xFFFFFFFFu)); puts_c(":"); putu((uint32_t)(sc >> 32));
    puts_c("  MidiPort="); putx(SndGetMidiPort()); puts_c("\r\n");

    /* Load SMF file */
    void *hf = CreateFileA(mid_path, HX_GENERIC_READ, HX_FILE_SHARE_RD, HX_NULL,
                           HX_OPEN_EXISTING, HX_FILE_ATTR_NORM, HX_NULL);
    if (hf == HX_INVALID_HANDLE) {
        puts_c("ERROR: cannot open MIDI file: "); puts_c(mid_path); puts_c("\r\n");
        ExitProcess(1u);
    }
    uint32_t fsz = GetFileSize(hf, HX_NULL);
    if (fsz < 14u || fsz > 8u * 1024u * 1024u) {
        CloseHandle(hf); puts_c("ERROR: invalid MIDI file size.\r\n"); ExitProcess(1u);
    }
    uint8_t *buf = (uint8_t *)VirtualAlloc(HX_NULL, fsz, HX_MEM_COMMIT, HX_PAGE_RW);
    uint32_t nr = 0u;
    if (!buf || !ReadFile(hf, buf, fsz, &nr, HX_NULL) || nr != fsz) {
        CloseHandle(hf); puts_c("ERROR: read failed.\r\n"); ExitProcess(1u);
    }
    CloseHandle(hf);

    if (buf[0]!='M' || buf[1]!='T' || buf[2]!='h' || buf[3]!='d') {
        puts_c("ERROR: not a Standard MIDI File (MThd).\r\n"); ExitProcess(1u);
    }
    uint32_t hdr_len = be32(buf + 4u);
    uint16_t fmt     = be16(buf + 8u);
    uint16_t ntrks   = be16(buf + 10u);
    uint16_t ppqn    = be16(buf + 12u);
    if (ppqn == 0u || (ppqn & 0x8000u)) ppqn = 480u;
    if (ntrks > MAX_TRACKS) ntrks = MAX_TRACKS;

    uint32_t pos = 8u + hdr_len;
    uint32_t loaded_trks = 0u;
    for (uint32_t i = 0u; i < ntrks && pos + 8u <= fsz; i++) {
        uint32_t tlen = be32(buf + pos + 4u);
        if (buf[pos]=='M' && buf[pos+1]=='T' && buf[pos+2]=='r' && buf[pos+3]=='k' && pos + 8u + tlen <= fsz) {
            smf_track_t *t = &g_tracks[loaded_trks++];
            t->start = buf + pos + 8u;
            t->cur   = t->start;
            t->end   = t->start + tlen;
            t->run_status = 0u;
            t->done  = 0u;
            t->next_tick = (t->cur < t->end) ? (uint64_t)read_vlq(t) : 0u;
        }
        pos += 8u + tlen;
    }

    puts_c("Loaded: "); puts_c(mid_path);
    puts_c(" (fmt "); putu(fmt); puts_c(", "); putu(loaded_trks);
    puts_c(" tracks, "); putu(ppqn); puts_c(" PPQN)\r\n");
    puts_c("Playing... Space=Pause Q/Esc=Quit\r\n");

    void *hmo = HX_NULL;
    if (midiOutOpen(&hmo, 0u, 0u, 0u, 0u) != 0u || !hmo) {
        puts_c("ERROR: midiOutOpen failed.\r\n");
        ExitProcess(1u);
    }

    if (send_gs_reset) {
        static const uint8_t gm_on[]  = { 0xF0u, 0x7Eu, 0x7Fu, 0x09u, 0x01u, 0xF7u };
        static const uint8_t gs_rst[] = { 0xF0u, 0x41u, 0x10u, 0x42u, 0x12u, 0x40u, 0x00u, 0x7Fu, 0x00u, 0x41u, 0xF7u };
        send_sysex_sync(hmo, gm_on, sizeof(gm_on));
        Sleep(10u);
        send_sysex_sync(hmo, gs_rst, sizeof(gs_rst));
        Sleep(10u);
    }

    uint32_t tempo_us = 500000u; /* 120 BPM */
    uint64_t cur_tick = 0u;
    uint64_t tick_us_acc = 0u;
    uint32_t t_start = timeGetTime();
    uint32_t t_prev  = t_start;
    uint32_t events_sent = 0u;
    uint32_t sysex_sent  = 0u;
    uint32_t last_ui = t_start;
    uint8_t  paused = 0u;

    for (;;) {
        int32_t k = poll_key();
        if (k == 1) break;
        if (k == 2) paused ^= 1u;

        uint32_t now = timeGetTime();
        if (max_seconds > 0u && (now - t_start) >= max_seconds * 1000u) break;

        uint32_t dt_ms = now - t_prev;
        t_prev = now;
        if (!paused) {
            tick_us_acc += (uint64_t)dt_ms * 1000ULL;
            uint64_t us_per_tick = hx_udiv64_32(tempo_us, ppqn);
            if (us_per_tick == 0u) us_per_tick = 1u;
            uint64_t advance = hx_udiv64_32(tick_us_acc, (uint32_t)us_per_tick);
            tick_us_acc -= advance * us_per_tick;
            cur_tick += advance;

            uint32_t active_trks = 0u;
            for (uint32_t i = 0u; i < loaded_trks; i++) {
                smf_track_t *t = &g_tracks[i];
                if (t->done) continue;
                active_trks++;
                while (!t->done && t->next_tick <= cur_tick) {
                    if (t->cur >= t->end) { t->done = 1u; break; }
                    uint8_t status = *t->cur;
                    if (status & 0x80u) {
                        t->cur++;
                        if (status < 0xF0u) t->run_status = status;
                    } else {
                        status = t->run_status;
                    }

                    if (status == 0xFFu) {
                        if (t->cur >= t->end) { t->done = 1u; break; }
                        uint8_t meta = *t->cur++;
                        uint32_t mlen = read_vlq(t);
                        if (t->cur + mlen > t->end) { t->done = 1u; break; }
                        if (meta == 0x2Fu) { t->done = 1u; break; }
                        if (meta == 0x51u && mlen == 3u) {
                            tempo_us = ((uint32_t)t->cur[0] << 16) | ((uint32_t)t->cur[1] << 8) | t->cur[2];
                        }
                        t->cur += mlen;
                    } else if (status == 0xF0u || status == 0xF7u) {
                        uint32_t slen = read_vlq(t);
                        if (t->cur + slen > t->end) { t->done = 1u; break; }
                        if (status == 0xF0u && slen + 1u <= sizeof(g_sysex)) {
                            g_sysex[0] = 0xF0u;
                            for (uint32_t j = 0u; j < slen; j++) g_sysex[j + 1u] = t->cur[j];
                            send_sysex_sync(hmo, g_sysex, slen + 1u);
                            sysex_sent++;
                        }
                        t->cur += slen;
                    } else if ((status & 0xF0u) >= 0x80u && (status & 0xF0u) <= 0xE0u) {
                        uint8_t hi = (uint8_t)(status & 0xF0u);
                        uint8_t d1 = (t->cur < t->end) ? *t->cur++ : 0u;
                        uint8_t d2 = (hi != 0xC0u && hi != 0xD0u && t->cur < t->end) ? *t->cur++ : 0u;
                        uint32_t msg = (uint32_t)status | ((uint32_t)d1 << 8) | ((uint32_t)d2 << 16);
                        (void)midiOutShortMsg(hmo, msg);
                        events_sent++;
                    } else {
                        t->cur++;
                    }

                    if (t->cur >= t->end) t->done = 1u;
                    else t->next_tick += (uint64_t)read_vlq(t);
                }
            }
            if (active_trks == 0u) break;
        }

        if ((now - last_ui) >= 250u) {
            last_ui = now;
            puts_c("\rTime "); putu((now - t_start) / 1000u);
            puts_c("s | Events="); putu(events_sent);
            puts_c(" SysEx="); putu(sysex_sent);
            puts_c(paused ? " [PAUSED] " : " [PLAYING]");
        }
        Sleep(2u);
    }

    (void)midiOutReset(hmo);
    (void)midiOutClose(hmo);
    VirtualFree(buf, 0u, HX_MEM_RELEASE);
    puts_c("\r\nDone (events="); putu(events_sent);
    puts_c(", sysex="); putu(sysex_sent); puts_c(").\r\n");
    ExitProcess(0u);
}
