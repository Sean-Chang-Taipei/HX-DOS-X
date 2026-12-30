#include "gus_midi.h"

/* Authentic Roland MT-32 / CM-32L Factory Patch (0..127) -> General MIDI Program (0..127) map */
static const uint8_t g_mt32_to_gm[128] = {
    /* 00..07: AcouPiano1..3, ElecPiano1..4, HonkyTonk */
      0u,   1u,   2u,   4u,   4u,   5u,   5u,   3u,
    /* 08..15: Elec Org 1..4, Pipe Org 1..3, Accordion */
     16u,  17u,  18u,  16u,  19u,  19u,  20u,  21u,
    /* 16..23: Harpsi 1..3, Clavi 1..3, Celesta 1..2 */
      6u,   6u,   6u,   7u,   7u,   7u,   8u,   8u,
    /* 24..31: Syn Brass 1..4, Syn Bass 1..4 */
     62u,  63u,  62u,  63u,  38u,  39u,  38u,  39u,
    /* 32..47: Fantasy..SquareWave */
     88u,  99u,  91u,  98u,  97u,  99u,  14u,  54u,
    102u,  96u,  68u, 102u,  87u,  88u,  52u,  80u,
    /* 48..63: Str Sect 1..3, Pizz, Violin, Cello, Contrabass, Harp, Guitar, Sitar */
     48u,  48u,  49u,  45u,  40u,  40u,  42u,  42u,
     43u,  46u,  46u,  24u,  25u,  27u,  26u, 104u,
    /* 64..71: Acou Bass 1..2, Elec Bass 1..2, Slap Bass 1..2, Fretless 1..2 */
     32u,  32u,  33u,  34u,  36u,  37u,  35u,  35u,
    /* 72..87: Flute, Piccolo, Recorder, Panpipes, Sax, Clarinet, Oboe, Engl Horn, Bassoon, Harmonica */
     73u,  73u,  72u,  72u,  74u,  75u,  65u,  66u,
     64u,  67u,  71u,  71u,  68u,  69u,  70u,  22u,
    /* 88..96: Trumpet 1..2, Trombone 1..2, Fr Horn 1..2, Tuba, Brs Sect 1..2 */
     56u,  56u,  57u,  57u,  60u,  60u,  58u,  61u,  61u,
    /* 97..111: Vibe, Syn Mallet, Wind Bell, Glock, Tube Bell, Xylo, Marimba, Koto, Sho, Shaku, Whistle, Bottle, Breath */
     11u,  11u,  12u,  14u,   9u,  14u,  13u,  12u,
    107u, 109u,  77u,  78u,  78u,  76u,  75u,
    /* 112..127: Timpani, Tom, Snare, Perc, Taiko, Cymbal, Castanets, Triangle, Orche Hit, Phone, Bird, OneNote, Water, Jungle */
     47u, 117u, 118u, 118u, 115u, 116u, 116u, 119u,
    115u, 112u,  55u, 124u, 123u,  55u,  98u, 115u
};

/* MT-32 part state (Parts 0..7 = melodic, Part 8 = rhythm) */
typedef struct hx_mt32_part {
    uint8_t midi_chan;        /* 0..15, or 16 = disabled */
    uint8_t timbre_group;     /* 0..3 (0=A, 1=B, 2=Mem, 3=Rhythm) */
    uint8_t timbre_num;       /* 0..63 */
    uint8_t bend_range;       /* 0..24 semitones */
    uint8_t output_level;     /* 0..100 */
    uint8_t panpot;           /* 0..14 MT-32 (0=R, 7=C, 14=L) */
    int8_t  pan_override;     /* -1 if using CC10, else 0..127 GF1-oriented */
    int8_t  builtin_override; /* -1 if using normal patch lookup, else 0..4 */
} hx_mt32_part_t;

/* Custom Timbre Memory slot names (64 slots × 10 chars) */
static char           g_timbre_names[64][11];
static int8_t         g_timbre_builtin[64];
static hx_mt32_part_t g_parts[9];
static uint8_t        g_mode        = HX_MIDI_MODE_AUTO;
static uint8_t        g_mt32_active = 0u;
static uint8_t        g_mode_inited = 0u;
static uint8_t        g_chan_map_custom = 0u;

/* Running byte-stream MIDI + 512-byte SysEx parser state */
static uint8_t  g_sysex_buf[512];
static uint16_t g_sysex_len = 0u;
static uint8_t  g_in_sysex  = 0u;
static uint8_t  g_run_status = 0u;
static uint8_t  g_msg_data[2];
static uint8_t  g_msg_pos = 0u;

HX_NO_SSE static int32_t mt32_contains_ci(const char *hay, const char *needle) {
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

HX_NO_SSE static int8_t mt32_classify_timbre_name(const char *name) {
    if (mt32_contains_ci(name, "timp") || mt32_contains_ci(name, "drum") ||
        mt32_contains_ci(name, "perc") || mt32_contains_ci(name, "snare") ||
        mt32_contains_ci(name, "kick") || mt32_contains_ci(name, "tom") ||
        mt32_contains_ci(name, "cym")  || mt32_contains_ci(name, "hat")) {
        return (int8_t)HX_BUILTIN_PERC;
    }
    if (mt32_contains_ci(name, "bass")) {
        return (int8_t)HX_BUILTIN_BASS;
    }
    if (mt32_contains_ci(name, "piano") || mt32_contains_ci(name, "epian") ||
        mt32_contains_ci(name, "clav")  || mt32_contains_ci(name, "harps") ||
        mt32_contains_ci(name, "rhode")) {
        return (int8_t)HX_BUILTIN_PIANO;
    }
    if (mt32_contains_ci(name, "strin") || mt32_contains_ci(name, "pad") ||
        mt32_contains_ci(name, "brass") || mt32_contains_ci(name, "horn") ||
        mt32_contains_ci(name, "trump") || mt32_contains_ci(name, "cello") ||
        mt32_contains_ci(name, "violi") || mt32_contains_ci(name, "organ")) {
        return (int8_t)HX_BUILTIN_STRING;
    }
    if (mt32_contains_ci(name, "lead") || mt32_contains_ci(name, "flute") ||
        mt32_contains_ci(name, "oboe") || mt32_contains_ci(name, "synth") ||
        mt32_contains_ci(name, "bell") || mt32_contains_ci(name, "pipe")) {
        return (int8_t)HX_BUILTIN_LEAD;
    }
    return -1;
}

HX_NO_SSE uint8_t hx_gus_mt32_map_program(uint8_t mt32_prog) {
    return g_mt32_to_gm[mt32_prog & 0x7Fu];
}

HX_NO_SSE uint8_t hx_gus_mt32_map_drum(uint8_t note) {
    /* MT-32 default rhythm map closely aligns with GM 35..81; remap key outliers */
    switch (note & 0x7Fu) {
        case 35u: return 35u; /* Acoustic Bass Drum */
        case 36u: return 36u; /* Bass Drum 1 */
        case 37u: return 37u; /* Side Stick */
        case 38u: return 38u; /* Acoustic Snare */
        case 39u: return 39u; /* Hand Clap */
        case 40u: return 40u; /* Electric Snare */
        case 41u: return 41u; /* Low Floor Tom */
        case 42u: return 42u; /* Closed Hi-Hat */
        case 43u: return 43u; /* High Floor Tom */
        case 44u: return 44u; /* Pedal Hi-Hat */
        case 45u: return 45u; /* Low Tom */
        case 46u: return 46u; /* Open Hi-Hat */
        case 47u: return 47u; /* Low-Mid Tom */
        case 48u: return 48u; /* Hi-Mid Tom */
        case 49u: return 49u; /* Crash Cymbal 1 */
        case 50u: return 50u; /* High Tom */
        case 51u: return 51u; /* Ride Cymbal 1 */
        case 54u: return 54u; /* Tambourine */
        case 56u: return 56u; /* Cowbell */
        case 60u: return 60u; /* Hi Bongo */
        case 61u: return 61u; /* Low Bongo */
        case 62u: return 62u; /* Mute Hi Conga */
        case 63u: return 63u; /* Open Hi Conga */
        case 64u: return 64u; /* Low Conga */
        case 65u: return 65u; /* High Timbale */
        case 66u: return 66u; /* Low Timbale */
        case 67u: return 67u; /* High Agogo */
        case 68u: return 68u; /* Low Agogo */
        case 69u: return 69u; /* Cabasa */
        case 70u: return 70u; /* Maracas */
        case 73u: return 73u; /* Short Guiro */
        case 75u: return 75u; /* Claves */
        default:  return (uint8_t)(note & 0x7Fu);
    }
}

HX_NO_SSE void hx_gus_mt32_reset(void) {
    /* Default MT-32 Part->MIDI Channel mapping: Parts 1..8 -> Ch 2..9, Rhythm -> Ch 10 */
    for (uint8_t p = 0u; p < 8u; p++) {
        g_parts[p].midi_chan        = (uint8_t)(p + 1u);
        g_parts[p].timbre_group     = 0u;
        g_parts[p].timbre_num       = p;
        g_parts[p].bend_range       = 2u;
        g_parts[p].output_level     = 100u;
        g_parts[p].panpot           = 7u;
        g_parts[p].pan_override     = -1;
        g_parts[p].builtin_override = -1;
    }
    g_parts[8].midi_chan        = 9u;
    g_parts[8].timbre_group     = 3u;
    g_parts[8].timbre_num       = 0u;
    g_parts[8].bend_range       = 0u;
    g_parts[8].output_level     = 100u;
    g_parts[8].panpot           = 7u;
    g_parts[8].pan_override     = -1;
    g_parts[8].builtin_override = -1;

    for (uint8_t t = 0u; t < 64u; t++) {
        g_timbre_names[t][0] = '\0';
        g_timbre_builtin[t]  = -1;
    }

    g_chan_map_custom = 0u;
    g_sysex_len       = 0u;
    g_in_sysex        = 0u;
    g_run_status      = 0u;
    g_msg_pos         = 0u;

    if (g_mode == HX_MIDI_MODE_MT32) {
        g_mt32_active = 1u;
    } else if (g_mode == HX_MIDI_MODE_AUTO || g_mode == HX_MIDI_MODE_GM) {
        g_mt32_active = 0u;
    }
}

HX_NO_SSE void hx_gus_mt32_init(void) {
    if (g_mode_inited) return;
    g_mode_inited = 1u;

    char buf[32];
    uint32_t len = GetEnvironmentVariableA("HX_MIDI", buf, sizeof(buf));
    if (len > 0u && len < sizeof(buf)) {
        buf[len] = '\0';
        if (hx_strieq_ascii(buf, "gm")) {
            g_mode = HX_MIDI_MODE_GM;
        } else if (hx_strieq_ascii(buf, "mt32")) {
            g_mode = HX_MIDI_MODE_MT32;
        } else if (hx_strieq_ascii(buf, "ext")) {
            g_mode = HX_MIDI_MODE_EXT;
        } else {
            g_mode = HX_MIDI_MODE_AUTO;
        }
    } else {
        g_mode = HX_MIDI_MODE_AUTO;
    }
    hx_gus_mt32_reset();
}

HX_NO_SSE uint8_t hx_gus_mt32_get_mode(void) {
    return g_mode;
}

HX_NO_SSE uint8_t hx_gus_mt32_is_active(void) {
    return g_mt32_active;
}

HX_NO_SSE static void mt32_apply_patch_temp(uint8_t addr_lo, const uint8_t *data, uint16_t dlen) {
    /* Patch Temporary Area 03 00 xx: 16 bytes per part (0x00, 0x10, ..., 0x70) */
    for (uint16_t i = 0u; i < dlen; i++) {
        uint8_t off = (uint8_t)(addr_lo + i);
        uint8_t part = (uint8_t)(off >> 4);
        uint8_t field = (uint8_t)(off & 0x0Fu);
        if (part >= 8u) break;
        uint8_t v = (uint8_t)(data[i] & 0x7Fu);

        switch (field) {
            case 0u:
                g_parts[part].timbre_group = (uint8_t)(v & 0x03u);
                if (g_parts[part].timbre_group == 2u) {
                    g_parts[part].builtin_override = g_timbre_builtin[g_parts[part].timbre_num & 0x3Fu];
                } else {
                    g_parts[part].builtin_override = -1;
                }
                break;
            case 1u:
                g_parts[part].timbre_num = (uint8_t)(v & 0x3Fu);
                if (g_parts[part].timbre_group == 2u) {
                    g_parts[part].builtin_override = g_timbre_builtin[g_parts[part].timbre_num];
                }
                break;
            case 4u:
                g_parts[part].bend_range = (v <= 24u) ? v : 24u;
                if (g_parts[part].midi_chan < 16u) {
                    hx_gus_midi_set_chan_bend_range(g_parts[part].midi_chan, g_parts[part].bend_range);
                }
                break;
            case 8u:
                g_parts[part].output_level = (v <= 100u) ? v : 100u;
                break;
            case 9u:
                /* MT-32 panpot: 0=R, 7=C, 14=L -> reversed to GM/GF1 127=R, 64=C, 0=L */
                g_parts[part].panpot = (v <= 14u) ? v : 14u;
                g_parts[part].pan_override = (int8_t)(((uint32_t)(14u - g_parts[part].panpot) * 127u) / 14u);
                if (g_parts[part].midi_chan < 16u) {
                    hx_gus_midi_set_chan_pan(g_parts[part].midi_chan, (uint8_t)g_parts[part].pan_override);
                }
                break;
            default:
                break;
        }
    }
}

HX_NO_SSE static void mt32_handle_sysex(const uint8_t *buf, uint16_t len) {
    /* Universal Non-Realtime GM System On: F0 7E 7F 09 01 F7 */
    if (len >= 6u && buf[0] == 0xF0u && buf[1] == 0x7Eu && buf[2] == 0x7Fu &&
        buf[3] == 0x09u && buf[4] == 0x01u) {
        if (g_mode == HX_MIDI_MODE_AUTO) {
            g_mt32_active = 0u;
            hx_gus_midi_all_off(&g_hx_audio);
            hx_gus_midi_reset_state_only();
        }
        return;
    }

    /* Roland MT-32 DT1: F0 41 <dev> 16 12 <aa> <bb> <cc> <data...> <sum> F7 */
    if (len < 10u || buf[0] != 0xF0u || buf[1] != 0x41u || buf[3] != 0x16u || buf[4] != 0x12u) {
        return;
    }

    /* Auto-switch from GM to MT-32 on valid Roland MT-32 DT1 SysEx */
    if (g_mode == HX_MIDI_MODE_GM) {
        return;
    }
    if (g_mode == HX_MIDI_MODE_AUTO && !g_mt32_active) {
        g_mt32_active = 1u;
    }

    uint8_t aa = buf[5];
    uint8_t bb = buf[6];
    uint8_t cc = buf[7];
    uint16_t payload_len = (uint16_t)(len - 10u); /* exclude header(8) + sum(1) + F7(1) */
    const uint8_t *data = &buf[8];

    /* 7F 00 00: All Parameters Reset */
    if (aa == 0x7Fu && bb == 0x00u && cc == 0x00u) {
        hx_gus_midi_all_off(&g_hx_audio);
        hx_gus_midi_reset_state_only();
        hx_gus_mt32_reset();
        if (g_mode != HX_MIDI_MODE_GM) g_mt32_active = 1u;
        return;
    }

    /* 20 00 00: LCD display message — accept and ignore */
    if (aa == 0x20u) {
        return;
    }

    /* 10 00 0D..15: Part->Channel remap, 10 00 16: Master Volume */
    if (aa == 0x10u && bb == 0x00u) {
        for (uint16_t i = 0u; i < payload_len; i++) {
            uint8_t off = (uint8_t)(cc + i);
            if (off >= 0x0Du && off <= 0x15u) {
                uint8_t p = (uint8_t)(off - 0x0Du);
                g_parts[p].midi_chan = (uint8_t)(data[i] & 0x7Fu);
                g_chan_map_custom = 1u;
            } else if (off == 0x16u) {
                uint32_t mv = (uint32_t)(data[i] & 0x7Fu);
                if (mv > 100u) mv = 100u;
                hx_gus_midi_apply_master_vol((uint8_t)((mv * 127u) / 100u));
            }
        }
        return;
    }

    /* 03 00 xx: Patch Temporary Area */
    if (aa == 0x03u && bb == 0x00u) {
        mt32_apply_patch_temp(cc, data, payload_len);
        return;
    }

    /* 05 xx xx: Patch Memory Area (ignore quietly unless mapping needed) */
    if (aa == 0x05u) {
        return;
    }

    /* 08 xx 00: Timbre Memory Area (10-char ASCII timbre name at offset 0) */
    if (aa == 0x08u && bb < 64u && cc == 0x00u && payload_len >= 10u) {
        for (uint8_t i = 0u; i < 10u; i++) {
            uint8_t c = (uint8_t)(data[i] & 0x7Fu);
            g_timbre_names[bb][i] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : ' ';
        }
        g_timbre_names[bb][10] = '\0';
        int8_t bid = mt32_classify_timbre_name(g_timbre_names[bb]);
        g_timbre_builtin[bb] = bid;

        /* Update any part already pointing to this memory timbre */
        for (uint8_t p = 0u; p < 8u; p++) {
            if (g_parts[p].timbre_group == 2u && g_parts[p].timbre_num == bb) {
                g_parts[p].builtin_override = bid;
            }
        }
    }
}

HX_NO_SSE void hx_gus_mt32_process_short(uint8_t status, uint8_t data1, uint8_t data2) {
    if (!g_mt32_active) {
        hx_gus_midi_synth_short(status, data1, data2, 0u, -1, 0u, 127u, -1);
        return;
    }

    uint8_t msg = (uint8_t)(status & 0xF0u);
    uint8_t ch  = (uint8_t)(status & 0x0Fu);
    uint8_t d1  = (uint8_t)(data1 & 0x7Fu);
    uint8_t d2  = (uint8_t)(data2 & 0x7Fu);

    /* Reverse MT-32 CC10 pan (0=Right, 127=Left) -> GM/GF1 (0=Left, 127=Right) */
    if (msg == 0xB0u && d1 == 10u) {
        uint8_t rev_pan = (uint8_t)(127u - d2);
        for (uint8_t p = 0u; p < 9u; p++) {
            if (g_parts[p].midi_chan == ch) {
                g_parts[p].pan_override = (int8_t)rev_pan;
            }
        }
        hx_gus_midi_synth_short(status, d1, rev_pan, 1u, -1, 0u, 127u, (int8_t)rev_pan);
        return;
    }

    /* Program change: map MT-32 -> GM unless pre-baked MT-32 .PAT bank exists */
    if (msg == 0xC0u) {
        uint8_t eff_prog = hx_gus_pat_has_mt32_cfg() ? d1 : g_mt32_to_gm[d1];
        for (uint8_t p = 0u; p < 8u; p++) {
            if (g_parts[p].midi_chan == ch) {
                g_parts[p].timbre_num = d1;
                if (g_parts[p].timbre_group != 2u) {
                    g_parts[p].builtin_override = -1;
                }
            }
        }
        hx_gus_midi_synth_short(status, eff_prog, 0u, 1u, -1, 0u, 127u, -1);
        return;
    }

    /* Find matching MT-32 part(s) assigned to this channel */
    uint8_t matched = 0u;
    for (uint8_t p = 0u; p < 9u; p++) {
        if (g_parts[p].midi_chan != ch) continue;
        matched = 1u;

        uint8_t is_rhythm = (p == 8u) ? 1u : 0u;
        uint8_t eff_status = is_rhythm ? (uint8_t)(msg | 9u) : status;
        uint8_t eff_d1 = (is_rhythm && (msg == 0x80u || msg == 0x90u || msg == 0xA0u)) ? hx_gus_mt32_map_drum(d1) : d1;
        uint8_t lvl = (uint8_t)(((uint32_t)g_parts[p].output_level * 127u) / 100u);
        hx_gus_midi_synth_short(eff_status, eff_d1, d2, 1u,
                                g_parts[p].builtin_override,
                                g_parts[p].bend_range,
                                lvl,
                                g_parts[p].pan_override);
    }

    if (!matched && !g_chan_map_custom) {
        uint8_t eff_d1 = (ch == 9u && (msg == 0x80u || msg == 0x90u || msg == 0xA0u)) ? hx_gus_mt32_map_drum(d1) : d1;
        hx_gus_midi_synth_short(status, eff_d1, d2, 1u, -1, 0u, 127u, -1);
    }
}

HX_NO_SSE void hx_gus_mt32_process_byte(uint8_t byte) {
    /* Realtime messages (0xF8..0xFF) pass without disturbing running status */
    if (byte >= 0xF8u) {
        return;
    }

    if (byte == 0xF0u) {
        g_in_sysex  = 1u;
        g_sysex_len = 0u;
        g_sysex_buf[g_sysex_len++] = byte;
        return;
    }
    if (g_in_sysex) {
        if (g_sysex_len < sizeof(g_sysex_buf)) {
            g_sysex_buf[g_sysex_len++] = byte;
        }
        if (byte == 0xF7u) {
            g_in_sysex = 0u;
            mt32_handle_sysex(g_sysex_buf, g_sysex_len);
            g_sysex_len = 0u;
        }
        return;
    }

    if (byte & 0x80u) {
        g_run_status = byte;
        g_msg_pos = 0u;
        return;
    }

    if (g_run_status == 0u) return;
    uint8_t hi = (uint8_t)(g_run_status & 0xF0u);
    uint8_t need = (hi == 0xC0u || hi == 0xD0u) ? 1u : 2u;

    g_msg_data[g_msg_pos++] = byte;
    if (g_msg_pos >= need) {
        uint8_t d1 = g_msg_data[0];
        uint8_t d2 = (need == 2u) ? g_msg_data[1] : 0u;
        g_msg_pos = 0u;
        hx_gus_mt32_process_short(g_run_status, d1, d2);
    }
}
