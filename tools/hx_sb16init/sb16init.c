/*
 * SB16INIT.EXE - Freestanding Creative SB16 (CT2230) & Roland SCB-55 Initializer
 *
 * Zero CRT, zero libgcc, zero libm, zero SSE2, ZERO TSR footprint.
 * Reads BLASTER environment variable (or CLI overrides), resets & probes the
 * SB16 DSP, configures CT1745 Mixer IRQ (0x80), DMA (0x81), and volumes
 * (including WaveBlaster MIDI 0x34/0x35), probes OPL3 (0x388), plays a short
 * direct-DAC chime, switches MPU-401 (0x330/0x300) into UART mode, and plays
 * a C-E-G-C grand piano arpeggio for Roland SCB-55 verification.
 *
 * Usage:
 *   SB16INIT.EXE [--base 220] [--irq 5] [--dma 1] [--hdma 5] [--mpu 330]
 *                [--notest] [--log SB16_LOG.TXT]
 */

#include "hxdosx/types.h"
#include "hxdosx/x86_io.h"
#include "hxdosx/timing.h"

#define STD_OUTPUT_HANDLE     ((uint32_t)-11)
#define INVALID_HANDLE_VALUE  ((void *)(uintptr_t)-1)
#define GENERIC_WRITE         0x40000000u
#define CREATE_ALWAYS         2u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u

extern void *      HX_STDCALL GetStdHandle(uint32_t n);
extern const char *HX_STDCALL GetCommandLineA(void);
extern uint32_t    HX_STDCALL GetEnvironmentVariableA(const char *name, char *buf, uint32_t sz);
extern void *      HX_STDCALL CreateFileA(const char *p, uint32_t a, uint32_t s, void *sec, uint32_t d, uint32_t at, void *t);
extern HX_BOOL     HX_STDCALL WriteFile(void *h, const void *b, uint32_t n, uint32_t *w, void *ov);
extern HX_BOOL     HX_STDCALL FlushFileBuffers(void *h);
extern HX_BOOL     HX_STDCALL CloseHandle(void *h);
extern HX_BOOL     HX_STDCALL QueryPerformanceFrequency(HX_LARGE_INTEGER *f);
extern HX_BOOL     HX_STDCALL QueryPerformanceCounter(HX_LARGE_INTEGER *c);
extern void        HX_STDCALL Sleep(uint32_t ms);
extern void        HX_STDCALL ExitProcess(uint32_t code) __attribute__((noreturn));

/* ============================================================================
 * Freestanding String & Logging Helpers (HX_NO_SSE)
 * ============================================================================ */
static void *g_hOut = HX_NULL;
static void *g_hLog = INVALID_HANDLE_VALUE;

HX_NO_SSE static uint32_t sb_len(const char *s) {
    uint32_t n = 0u;
    while (s[n]) n++;
    return n;
}

HX_NO_SSE static void sb_copy(char *d, const char *s, uint32_t maxn) {
    uint32_t i = 0u;
    while (s[i] && i + 1u < maxn) { d[i] = s[i]; i++; }
    d[i] = '\0';
}

HX_NO_SSE static char sb_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

HX_NO_SSE static uint32_t sb_eqi(const char *a, const char *b) {
    while (*a && *b) {
        if (sb_lower(*a++) != sb_lower(*b++)) return 0u;
    }
    return (*a == '\0' && *b == '\0') ? 1u : 0u;
}

HX_NO_SSE static const char *next_arg(const char **pp, char *out, uint32_t sz) {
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

HX_NO_SSE static uint32_t parse_num_base(const char *s, uint32_t is_hex) {
    uint32_t v = 0u;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; is_hex = 1u; }
    while (*s) {
        char c = sb_lower(*s++);
        uint32_t d;
        if (c >= '0' && c <= '9') d = (uint32_t)(c - '0');
        else if (is_hex && c >= 'a' && c <= 'f') d = (uint32_t)(c - 'a' + 10);
        else break;
        v = is_hex ? ((v << 4) | d) : (v * 10u + d);
    }
    return v;
}

HX_NO_SSE static void log_str(const char *s) {
    uint32_t n = sb_len(s), w = 0u;
    if (g_hOut) WriteFile(g_hOut, s, n, &w, HX_NULL);
    if (g_hLog != INVALID_HANDLE_VALUE) {
        WriteFile(g_hLog, s, n, &w, HX_NULL);
        for (uint32_t i = 0u; i < n; i++) {
            if (s[i] == '\n') { FlushFileBuffers(g_hLog); break; }
        }
    }
}

HX_NO_SSE static void log_u32(uint32_t v) {
    char b[16], r[16];
    int i = 0, j = 0;
    if (!v) b[i++] = '0';
    else {
        while (v) { uint32_t q = v / 10u; r[j++] = (char)('0' + (v - q * 10u)); v = q; }
        while (j) b[i++] = r[--j];
    }
    b[i] = '\0';
    log_str(b);
}

HX_NO_SSE static void log_hex4(uint32_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char b[7];
    b[0] = '0'; b[1] = 'x';
    b[2] = hx[(v >> 12) & 0xFu];
    b[3] = hx[(v >>  8) & 0xFu];
    b[4] = hx[(v >>  4) & 0xFu];
    b[5] = hx[ v        & 0xFu];
    b[6] = '\0';
    log_str(b);
}

HX_NO_SSE static void log_hex2(uint32_t v) {
    static const char hx[] = "0123456789ABCDEF";
    char b[5];
    b[0] = '0'; b[1] = 'x';
    b[2] = hx[(v >> 4) & 0xFu];
    b[3] = hx[ v       & 0xFu];
    b[4] = '\0';
    log_str(b);
}

/* ============================================================================
 * SB16 DSP & CT1745 Mixer Primitives
 * ============================================================================ */
HX_NO_SSE static void sb_delay_us_approx(uint32_t count) {
    for (uint32_t i = 0u; i < count; i++) {
        hx_io_wait();
    }
}

HX_NO_SSE static int32_t sb_wait_write(uint16_t base) {
    uint16_t p = (uint16_t)(base + 0x0Cu);
    for (uint32_t i = 0u; i < 65536u; i++) {
        if ((hx_inb(p) & 0x80u) == 0u) return 1;
    }
    return 0;
}

HX_NO_SSE static int32_t sb_wait_read(uint16_t base) {
    uint16_t p = (uint16_t)(base + 0x0Eu);
    for (uint32_t i = 0u; i < 65536u; i++) {
        if (hx_inb(p) & 0x80u) return 1;
    }
    return 0;
}

HX_NO_SSE static int32_t sb_write_dsp(uint16_t base, uint8_t val) {
    if (!sb_wait_write(base)) return 0;
    hx_outb((uint16_t)(base + 0x0Cu), val);
    return 1;
}

HX_NO_SSE static int32_t sb_reset_dsp(uint16_t base) {
    hx_outb((uint16_t)(base + 0x06u), 1u);
    sb_delay_us_approx(16u);
    hx_outb((uint16_t)(base + 0x06u), 0u);
    if (!sb_wait_read(base)) return 0;
    uint8_t id = hx_inb((uint16_t)(base + 0x0Au));
    return (id == 0xAAu) ? 1 : 0;
}

HX_NO_SSE static int32_t sb_get_version(uint16_t base, uint8_t *maj, uint8_t *min) {
    if (!sb_write_dsp(base, 0xE1u)) return 0;
    if (!sb_wait_read(base)) return 0;
    *maj = hx_inb((uint16_t)(base + 0x0Au));
    if (!sb_wait_read(base)) return 0;
    *min = hx_inb((uint16_t)(base + 0x0Au));
    return 1;
}

HX_NO_SSE static void mix_wr(uint16_t base, uint8_t reg, uint8_t val) {
    hx_outb((uint16_t)(base + 0x04u), reg);
    hx_io_wait();
    hx_outb((uint16_t)(base + 0x05u), val);
    hx_io_wait();
}

HX_NO_SSE static uint8_t mix_rd(uint16_t base, uint8_t reg) {
    hx_outb((uint16_t)(base + 0x04u), reg);
    hx_io_wait();
    return hx_inb((uint16_t)(base + 0x05u));
}

HX_NO_SSE static uint8_t irq_to_mix80(uint32_t irq) {
    if (irq == 2u || irq == 9u) return 0x01u;
    if (irq == 5u)  return 0x02u;
    if (irq == 7u)  return 0x04u;
    if (irq == 10u) return 0x08u;
    return 0x02u; /* default IRQ 5 */
}

HX_NO_SSE static uint8_t dma_to_mix81(uint32_t dmal, uint32_t dmah) {
    uint8_t v = 0u;
    if (dmal == 0u || dmal == 1u || dmal == 3u) v |= (uint8_t)(1u << dmal);
    if (dmah == 5u || dmah == 6u || dmah == 7u) v |= (uint8_t)(1u << dmah);
    if (v == 0u) v = 0x22u; /* DMA 1 + HDMA 5 */
    return v;
}

HX_NO_SSE static int32_t probe_opl3(void) {
    hx_outb(0x388u, 0x04u); hx_io_wait(); hx_outb(0x389u, 0x60u); hx_io_wait();
    hx_outb(0x388u, 0x04u); hx_io_wait(); hx_outb(0x389u, 0x80u); hx_io_wait();
    uint8_t s1 = hx_inb(0x388u);
    hx_outb(0x388u, 0x02u); hx_io_wait(); hx_outb(0x389u, 0xFFu); hx_io_wait();
    hx_outb(0x388u, 0x04u); hx_io_wait(); hx_outb(0x389u, 0x21u); hx_io_wait();
    sb_delay_us_approx(120u);
    uint8_t s2 = hx_inb(0x388u);
    hx_outb(0x388u, 0x04u); hx_io_wait(); hx_outb(0x389u, 0x60u); hx_io_wait();
    hx_outb(0x388u, 0x04u); hx_io_wait(); hx_outb(0x389u, 0x80u); hx_io_wait();
    return (((s1 & 0xE0u) == 0x00u) && ((s2 & 0xE0u) == 0xC0u)) ? 1 : 0;
}

/* ============================================================================
 * Direct 8-bit DAC Chime (tests CT2230 analog output with zero IRQ/DMA risk)
 * ============================================================================ */
HX_NO_SSE static void play_dac_tone(uint16_t base, uint32_t freq_hz, uint32_t ms, uint64_t qpf) {
    const uint32_t sr = 8000u;
    uint32_t total = (sr * ms) / 1000u;
    uint32_t period = (freq_hz > 0u) ? (sr / freq_hz) : 16u;
    if (period < 4u) period = 4u;
    uint32_t half = period >> 1;
    uint32_t step_ticks = (qpf > 0u) ? (uint32_t)hx_udiv64_32(qpf, sr) : 0u;

    HX_LARGE_INTEGER t0;
    t0.QuadPart = 0;
    if (qpf > 0u) QueryPerformanceCounter(&t0);

    for (uint32_t i = 0u; i < total; i++) {
        uint32_t pos = i % period;
        uint32_t tri = (pos < half) ? (pos * 180u / half) : ((period - pos) * 180u / half);
        uint8_t sample = (uint8_t)(38u + tri); /* clean triangle, no hard clipping */
        (void)sb_write_dsp(base, 0x10u);
        (void)sb_write_dsp(base, sample);

        if (step_ticks > 0u) {
            uint64_t target = (uint64_t)t0.QuadPart + (uint64_t)(i + 1u) * (uint64_t)step_ticks;
            HX_LARGE_INTEGER cur;
            do {
                QueryPerformanceCounter(&cur);
            } while ((uint64_t)cur.QuadPart < target);
        } else {
            sb_delay_us_approx(100u);
        }
    }
    (void)sb_write_dsp(base, 0x10u);
    (void)sb_write_dsp(base, 0x80u); /* return to silence midpoint */
}

/* ============================================================================
 * MPU-401 UART & Roland SCB-55 MIDI Self-Test
 * ============================================================================ */
HX_NO_SSE static int32_t mpu_wait_write(uint16_t port) {
    uint16_t stat = (uint16_t)(port + 1u);
    for (uint32_t i = 0u; i < 65536u; i++) {
        if ((hx_inb(stat) & 0x40u) == 0u) return 1;
    }
    return 0;
}

HX_NO_SSE static void mpu_drain_ack(uint16_t port, int32_t *got_fe) {
    uint16_t stat = (uint16_t)(port + 1u);
    for (uint32_t i = 0u; i < 32768u; i++) {
        if ((hx_inb(stat) & 0x80u) == 0u) {
            uint8_t b = hx_inb(port);
            if (b == 0xFEu && got_fe) *got_fe = 1;
        } else if (got_fe && *got_fe) {
            break;
        }
    }
}

HX_NO_SSE static int32_t mpu_write_byte(uint16_t port, uint8_t b) {
    if (!mpu_wait_write(port)) return 0;
    hx_outb(port, b);
    return 1;
}

HX_NO_SSE static int32_t mpu_init_uart(uint16_t port) {
    uint16_t stat = (uint16_t)(port + 1u);
    /* Quick floating-bus check */
    if (hx_inb(stat) == 0xFFu) return 0;

    int32_t ack = 0;
    if (!mpu_wait_write(port)) return 0;
    hx_outb(stat, 0xFFu); /* MPU Reset */
    mpu_drain_ack(port, &ack);
    if (!ack) {
        /* Some UART-only clones don't ACK reset; retry UART enter once */
        sb_delay_us_approx(50u);
    }

    ack = 0;
    if (!mpu_wait_write(port)) return 0;
    hx_outb(stat, 0x3Fu); /* Enter UART mode */
    mpu_drain_ack(port, &ack);
    return ack ? 1 : 0;
}

HX_NO_SSE static void mpu_send_buf(uint16_t port, const uint8_t *buf, uint32_t n) {
    for (uint32_t i = 0u; i < n; i++) {
        (void)mpu_write_byte(port, buf[i]);
    }
}

HX_NO_SSE static void play_scb55_test(uint16_t port) {
    static const uint8_t gm_on[]  = { 0xF0u, 0x7Eu, 0x7Fu, 0x09u, 0x01u, 0xF7u };
    static const uint8_t gs_rst[] = { 0xF0u, 0x41u, 0x10u, 0x42u, 0x12u, 0x40u, 0x00u, 0x7Fu, 0x00u, 0x41u, 0xF7u };
    static const uint8_t setup[]  = { 0xC0u, 0x00u, 0xB0u, 0x07u, 0x76u, 0xB0u, 0x0Au, 0x40u };
    static const uint8_t notes[4] = { 60u, 64u, 67u, 72u }; /* C4 E4 G4 C5 */

    mpu_send_buf(port, gm_on, sizeof(gm_on));
    Sleep(60u);
    mpu_send_buf(port, gs_rst, sizeof(gs_rst));
    Sleep(80u);
    mpu_send_buf(port, setup, sizeof(setup));
    Sleep(20u);

    for (uint32_t i = 0u; i < 4u; i++) {
        uint8_t on[3] = { 0x90u, notes[i], 108u };
        mpu_send_buf(port, on, 3u);
        Sleep(220u);
    }
    Sleep(650u);
    for (uint32_t i = 0u; i < 4u; i++) {
        uint8_t off[3] = { 0x80u, notes[i], 0u };
        mpu_send_buf(port, off, 3u);
    }
    uint8_t ano[3] = { 0xB0u, 0x7Bu, 0x00u };
    mpu_send_buf(port, ano, 3u);
}

/* ============================================================================
 * Main Entry Point
 * ============================================================================ */
HX_NO_SSE void HX_STDCALL main(void) {
    g_hOut = GetStdHandle(STD_OUTPUT_HANDLE);

    uint32_t base = 0x220u, irq = 5u, dmal = 1u, dmah = 5u, mpu = 0x330u;
    uint32_t do_test = 1u;
    char log_path[64];
    sb_copy(log_path, "SB16_LOG.TXT", sizeof(log_path));

    /* Parse BLASTER env var first */
    char env[128];
    uint32_t elen = GetEnvironmentVariableA("BLASTER", env, sizeof(env));
    if (elen > 0u && elen < sizeof(env)) {
        env[elen] = '\0';
        const char *p = env;
        while (*p) {
            char c = sb_lower(*p++);
            if (c == 'a')      base = parse_num_base(p, 1u);
            else if (c == 'i') irq  = parse_num_base(p, 0u);
            else if (c == 'd') dmal = parse_num_base(p, 0u);
            else if (c == 'h') dmah = parse_num_base(p, 0u);
            else if (c == 'p') mpu  = parse_num_base(p, 1u);
            while (*p && *p != ' ') p++;
            while (*p == ' ') p++;
        }
    }

    /* CLI overrides */
    const char *cp = GetCommandLineA();
    char tok[64];
    (void)next_arg(&cp, tok, sizeof(tok));
    while (next_arg(&cp, tok, sizeof(tok))) {
        if (sb_eqi(tok, "--base") && next_arg(&cp, tok, sizeof(tok))) base = parse_num_base(tok, 1u);
        else if (sb_eqi(tok, "--irq") && next_arg(&cp, tok, sizeof(tok))) irq = parse_num_base(tok, 0u);
        else if (sb_eqi(tok, "--dma") && next_arg(&cp, tok, sizeof(tok))) dmal = parse_num_base(tok, 0u);
        else if (sb_eqi(tok, "--hdma") && next_arg(&cp, tok, sizeof(tok))) dmah = parse_num_base(tok, 0u);
        else if (sb_eqi(tok, "--mpu") && next_arg(&cp, tok, sizeof(tok))) mpu = parse_num_base(tok, 1u);
        else if (sb_eqi(tok, "--notest")) do_test = 0u;
        else if (sb_eqi(tok, "--log") && next_arg(&cp, tok, sizeof(tok))) sb_copy(log_path, tok, sizeof(log_path));
    }

    g_hLog = CreateFileA(log_path, GENERIC_WRITE, 0u, HX_NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, HX_NULL);
    log_str("=== HX-DOS-X SB16INIT (CT2230 + Roland SCB-55) ===\r\n");
    log_str("CFG BASE="); log_hex4(base);
    log_str(" IRQ="); log_u32(irq);
    log_str(" DMA="); log_u32(dmal);
    log_str(" HDMA="); log_u32(dmah);
    log_str(" MPU="); log_hex4(mpu);
    log_str("\r\n");

    /* 1. Reset & auto-scan SB16 DSP */
    uint16_t found_base = 0u;
    if (sb_reset_dsp((uint16_t)base)) {
        found_base = (uint16_t)base;
    } else {
        static const uint16_t scan[4] = { 0x220u, 0x240u, 0x260u, 0x280u };
        for (uint32_t i = 0u; i < 4u; i++) {
            if (scan[i] != (uint16_t)base && sb_reset_dsp(scan[i])) {
                found_base = scan[i];
                break;
            }
        }
    }

    if (found_base == 0u) {
        log_str("DSP_RESET=FAIL (no response on 0x220/240/260/280)\r\n");
        log_str("SB16INIT_RESULT=FAIL\r\n");
        if (g_hLog != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_hLog); CloseHandle(g_hLog); }
        ExitProcess(1u);
    }

    uint8_t maj = 0u, min = 0u;
    (void)sb_get_version(found_base, &maj, &min);
    log_str("DSP_BASE="); log_hex4(found_base);
    log_str(" DSP_VER="); log_u32(maj); log_str("."); log_u32(min);
    log_str("\r\n");
    (void)sb_write_dsp(found_base, 0xD1u); /* Enable speaker output */

    /* 2. CT1745 Mixer reset + IRQ (0x80) / DMA (0x81) / Volumes */
    mix_wr(found_base, 0x00u, 0x00u);
    sb_delay_us_approx(20u);

    if (maj >= 4u) {
        uint8_t m80 = irq_to_mix80(irq);
        uint8_t m81 = dma_to_mix81(dmal, dmah);
        mix_wr(found_base, 0x80u, m80);
        mix_wr(found_base, 0x81u, m81);
        uint8_t r80 = mix_rd(found_base, 0x80u);
        uint8_t r81 = mix_rd(found_base, 0x81u);

        mix_wr(found_base, 0x30u, 0xE0u); /* Master L */
        mix_wr(found_base, 0x31u, 0xE0u); /* Master R */
        mix_wr(found_base, 0x32u, 0xE0u); /* Voice/PCM L */
        mix_wr(found_base, 0x33u, 0xE0u); /* Voice/PCM R */
        mix_wr(found_base, 0x34u, 0xE0u); /* MIDI/WaveBlaster L */
        mix_wr(found_base, 0x35u, 0xE0u); /* MIDI/WaveBlaster R */
        mix_wr(found_base, 0x36u, 0xC0u); /* CD L */
        mix_wr(found_base, 0x37u, 0xC0u); /* CD R */
        mix_wr(found_base, 0x38u, 0xE0u); /* Line-In L (GUS MAX pass-through) */
        mix_wr(found_base, 0x39u, 0xE0u); /* Line-In R (GUS MAX pass-through) */
        mix_wr(found_base, 0x3Au, 0x00u); /* Mic mute */
        mix_wr(found_base, 0x3Bu, 0x00u); /* PC Spk mute */
        mix_wr(found_base, 0x3Cu, 0x1Eu); /* Output sw: Line+CD on, Mic off */
        mix_wr(found_base, 0x41u, 0x00u); /* Out gain L = 0dB */
        mix_wr(found_base, 0x42u, 0x00u); /* Out gain R = 0dB */
        mix_wr(found_base, 0x44u, 0x80u); /* Treble L = neutral */
        mix_wr(found_base, 0x45u, 0x80u); /* Treble R = neutral */
        mix_wr(found_base, 0x46u, 0x80u); /* Bass L = neutral */
        mix_wr(found_base, 0x47u, 0x80u); /* Bass R = neutral */

        log_str("MIX80="); log_hex2(m80); log_str("/"); log_hex2(r80);
        log_str(" MIX81="); log_hex2(m81); log_str("/"); log_hex2(r81);
        log_str(" MIXER_INIT=OK\r\n");
    } else {
        mix_wr(found_base, 0x22u, 0xCCu);
        mix_wr(found_base, 0x04u, 0xCCu);
        mix_wr(found_base, 0x26u, 0xCCu);
        log_str("MIXER_INIT=SBPRO\r\n");
    }

    /* 3. OPL3 probe */
    log_str("OPL3="); log_str(probe_opl3() ? "PRESENT" : "ABSENT"); log_str("\r\n");

    /* 4. Direct SB16 DAC chime */
    HX_LARGE_INTEGER qpf_li;
    qpf_li.QuadPart = 0;
    QueryPerformanceFrequency(&qpf_li);
    uint64_t qpf = (uint64_t)qpf_li.QuadPart;

    if (do_test) {
        log_str("DAC_CHIME=PLAYING (440Hz -> 660Hz)...\r\n");
        play_dac_tone(found_base, 440u, 180u, qpf);
        Sleep(40u);
        play_dac_tone(found_base, 660u, 220u, qpf);
        log_str("DAC_CHIME=DONE\r\n");
    }

    /* 5. MPU-401 UART init & Roland SCB-55 piano arpeggio */
    uint16_t found_mpu = 0u;
    if (mpu_init_uart((uint16_t)mpu)) {
        found_mpu = (uint16_t)mpu;
    } else {
        uint16_t alt = ((uint16_t)mpu == 0x330u) ? 0x300u : 0x330u;
        if (mpu_init_uart(alt)) found_mpu = alt;
    }

    if (found_mpu != 0u) {
        log_str("MPU_PORT="); log_hex4(found_mpu); log_str(" MPU_UART=OK\r\n");
        if (do_test) {
            log_str("SCB55_CHORD=PLAYING (C-E-G-C Grand Piano)...\r\n");
            play_scb55_test(found_mpu);
            log_str("SCB55_CHORD=SENT\r\n");
        }
    } else {
        log_str("MPU_PORT="); log_hex4(mpu); log_str(" MPU_UART=FAIL\r\n");
    }

    log_str("SB16INIT_RESULT=PASS\r\n");
    if (g_hLog != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_hLog); CloseHandle(g_hLog); }
    ExitProcess(0u);
}
