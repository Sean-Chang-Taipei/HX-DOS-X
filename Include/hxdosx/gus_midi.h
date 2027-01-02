#ifndef HXDOSX_GUS_MIDI_H
#define HXDOSX_GUS_MIDI_H

#include "audio_hal.h"

/* GF1PATCH110 / GF1PATCH100 on-disk structures (exact 16-bit DOS packed layout) */
#define HX_PAT_ENVELOPES 6u

typedef struct __attribute__((packed)) hx_pat_header {
    char     header[12];       /* "GF1PATCH110\0" or "GF1PATCH100\0" */
    char     gravis_id[10];    /* "ID#000002\0" */
    char     description[60];
    uint8_t  instruments;
    int8_t   voices;
    int8_t   channels;
    uint16_t wave_forms;
    uint16_t master_volume;
    uint32_t data_size;
    char     reserved[36];
} hx_pat_header_t;

_Static_assert(sizeof(hx_pat_header_t) == 129, "hx_pat_header_t must be 129 bytes");

typedef struct __attribute__((packed)) hx_pat_instrument {
    uint16_t instrument;
    char     instrument_name[16];
    int32_t  instrument_size;
    int8_t   layers;
    char     reserved[40];
} hx_pat_instrument_t;

_Static_assert(sizeof(hx_pat_instrument_t) == 63, "hx_pat_instrument_t must be 63 bytes");

typedef struct __attribute__((packed)) hx_pat_layer {
    int8_t  layer_duplicate;
    int8_t  layer;
    int32_t layer_size;
    int8_t  samples;
    char    reserved[40];
} hx_pat_layer_t;

_Static_assert(sizeof(hx_pat_layer_t) == 47, "hx_pat_layer_t must be 47 bytes");

typedef struct __attribute__((packed)) hx_pat_sample {
    char     wave_name[7];
    uint8_t  fractions;
    int32_t  wave_size;
    int32_t  start_loop;
    int32_t  end_loop;
    uint16_t sample_rate;
    int32_t  low_frequency;
    int32_t  high_frequency;
    int32_t  root_frequency;
    int16_t  tune;
    uint8_t  balance;
    uint8_t  envelope_rate[HX_PAT_ENVELOPES];
    uint8_t  envelope_offset[HX_PAT_ENVELOPES];
    uint8_t  tremolo_sweep;
    uint8_t  tremolo_rate;
    uint8_t  tremolo_depth;
    uint8_t  vibrato_sweep;
    uint8_t  vibrato_rate;
    uint8_t  vibrato_depth;
    uint8_t  modes;            /* b0:16b b1:unsig b2:loop b3:bidir b4:bwd b5:sust b6:env */
    int16_t  scale_frequency;
    uint16_t scale_factor;
    char     reserved[36];
} hx_pat_sample_t;

_Static_assert(sizeof(hx_pat_sample_t) == 96, "hx_pat_sample_t must be 96 bytes");

/* Runtime patch / waveform cache limits (static BSS, zero heap) */
#define HX_GUS_MAX_PATCH_SLOTS     64u
#define HX_GUS_MAX_WAVES_PER_PATCH 4u
#define HX_GUS_MAX_BANKS           4u
#define HX_GUS_BANK_BYTES          0x40000u /* 256 KB per GF1 DRAM bank */
#define HX_GUS_PCM_RESERVE_BYTES   0x08000u /* 32 KB reserved on Bank 0 for GF1-only PCM */

/* Built-in fallback waveform IDs (always resident in DRAM, never evicted) */
#define HX_BUILTIN_PIANO  0u
#define HX_BUILTIN_STRING 1u
#define HX_BUILTIN_LEAD   2u
#define HX_BUILTIN_BASS   3u
#define HX_BUILTIN_PERC   4u
#define HX_BUILTIN_COUNT  5u

/* Patch key namespace */
#define HX_PATCH_KEY_GM_MEL(p)   ((uint16_t)(p))
#define HX_PATCH_KEY_GM_DRUM(n)  ((uint16_t)(128u + (n)))
#define HX_PATCH_KEY_MT32_MEL(p) ((uint16_t)(256u + (p)))
#define HX_PATCH_KEY_MT32_DR(n)  ((uint16_t)(384u + (n)))
#define HX_PATCH_KEY_BUILTIN(b)  ((uint16_t)(0xFF00u + (b)))

typedef struct hx_gus_wave {
    uint32_t dram_start;      /* Byte address in GF1 DRAM */
    uint32_t dram_end;        /* Exclusive byte address (without guard) */
    uint32_t loop_start;      /* Byte address in GF1 DRAM */
    uint32_t loop_end;        /* Byte address in GF1 DRAM */
    uint32_t low_freq_mhz;
    uint32_t high_freq_mhz;
    uint32_t root_freq_mhz;
    uint16_t sample_rate;
    uint8_t  modes;           /* GF1PATCH modes */
    uint8_t  is_16bit;
    uint8_t  balance;
    uint8_t  env_rate[HX_PAT_ENVELOPES];
    uint8_t  env_offset[HX_PAT_ENVELOPES];
} hx_gus_wave_t;

typedef struct hx_gus_patch_slot {
    uint16_t      patch_key;
    uint8_t       loaded;
    uint8_t       builtin;
    uint8_t       bank_idx;
    uint8_t       num_waves;
    uint16_t      refcount;
    uint32_t      dram_base;   /* Start of slot allocation inside bank */
    uint32_t      dram_alloc;  /* Total bytes allocated (incl. guards/align) */
    uint32_t      last_use;    /* LRU tick */
    hx_gus_wave_t waves[HX_GUS_MAX_WAVES_PER_PATCH];
} hx_gus_patch_slot_t;

typedef enum hx_midi_mode {
    HX_MIDI_MODE_AUTO = 0,
    HX_MIDI_MODE_GM   = 1,
    HX_MIDI_MODE_MT32 = 2,
    HX_MIDI_MODE_EXT  = 3
} hx_midi_mode_t;

/* Win32 file I/O imports from dkrnl32.lib */
#define HX_GENERIC_READ        0x80000000u
#define HX_FILE_SHARE_READ     0x00000001u
#define HX_OPEN_EXISTING       3u
#define HX_FILE_ATTRIBUTE_NORM 0x00000080u
#define HX_INVALID_HANDLE      ((void *)(intptr_t)-1)
#define HX_FILE_BEGIN          0u

extern void *   HX_STDCALL CreateFileA(const char *lpFileName,
                                       uint32_t dwDesiredAccess,
                                       uint32_t dwShareMode,
                                       void *lpSecurityAttributes,
                                       uint32_t dwCreationDisposition,
                                       uint32_t dwFlagsAndAttributes,
                                       void *hTemplateFile);
extern HX_BOOL  HX_STDCALL ReadFile(void *hFile,
                                    void *lpBuffer,
                                    uint32_t nNumberOfBytesToRead,
                                    uint32_t *lpNumberOfBytesRead,
                                    void *lpOverlapped);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObject);
extern uint32_t HX_STDCALL SetFilePointer(void *hFile,
                                          int32_t lDistanceToMove,
                                          int32_t *lpDistanceToMoveHigh,
                                          uint32_t dwMoveMethod);
extern uint32_t HX_STDCALL GetFileSize(void *hFile, uint32_t *lpFileSizeHigh);

/* hx_gus_pat.c */
HX_NO_SSE void                 hx_gus_pat_init(hx_audio_state_t *st);
HX_NO_SSE void                 hx_gus_pat_preload(hx_audio_state_t *st,
                                                  uint8_t prog,
                                                  uint8_t note,
                                                  uint8_t is_drum,
                                                  uint8_t is_mt32);
HX_NO_SSE void                 hx_gus_pat_release_slot(hx_gus_patch_slot_t *slot);
HX_NO_SSE int32_t              hx_gus_pat_has_mt32_cfg(void);
HX_NO_SSE uint8_t              hx_gus_pat_builtin_for_gm(uint8_t gm_prog, uint8_t is_drum);
HX_NO_SSE hx_gus_patch_slot_t *hx_gus_pat_acquire(hx_audio_state_t *st,
                                                  uint8_t prog,
                                                  uint8_t note,
                                                  uint8_t is_drum,
                                                  uint8_t is_mt32,
                                                  uint8_t builtin_override);
HX_NO_SSE const hx_gus_wave_t *hx_gus_pat_pick_wave(const hx_gus_patch_slot_t *slot,
                                                    uint32_t note_freq_mhz);

/* hx_gus_midi.c */
HX_NO_SSE uint32_t HX_CDECL hx_gus_midi_reset_c(void);
HX_NO_SSE uint8_t  HX_CDECL hx_gus_midi_read_data_c(void);
HX_NO_SSE void     HX_CDECL hx_gus_midi_write_data_c(uint8_t data);
HX_NO_SSE void     HX_CDECL hx_gus_midi_write_cmd_c(uint8_t cmd);
HX_NO_SSE void     HX_CDECL hx_gus_midi_write_short_c(uint32_t msg);
HX_NO_SSE void              hx_gus_midi_voice_irq(hx_audio_state_t *st,
                                                  uint8_t voice,
                                                  uint8_t is_wave,
                                                  uint8_t is_vol);
HX_NO_SSE void              hx_gus_midi_all_off(hx_audio_state_t *st);
HX_NO_SSE void              hx_gus_midi_synth_short(uint8_t status,
                                                    uint8_t data1,
                                                    uint8_t data2,
                                                    uint8_t is_mt32,
                                                    int8_t  mt32_builtin_override,
                                                    uint8_t mt32_bend_range,
                                                    uint8_t mt32_level_scale,
                                                    int8_t  mt32_pan_override);
HX_NO_SSE void              hx_gus_midi_apply_master_vol(uint8_t vol_0_127);
HX_NO_SSE void              hx_gus_midi_set_winmm_vol(uint32_t dwVolume);
HX_NO_SSE uint32_t          hx_gus_midi_get_winmm_vol(void);
HX_NO_SSE void              hx_gus_midi_uart_tx(uint16_t base, uint8_t byte);
HX_NO_SSE void              hx_gus_midi_uart_init(uint16_t base);
HX_NO_SSE void              hx_gus_midi_reset_state_only(void);
HX_NO_SSE void              hx_gus_midi_set_chan_pan(uint8_t ch, uint8_t pan_0_127);
HX_NO_SSE void              hx_gus_midi_set_chan_bend_range(uint8_t ch, uint8_t semi);

/* hx_gus_mt32.c */
HX_NO_SSE void     hx_gus_mt32_init(void);
HX_NO_SSE void     hx_gus_mt32_reset(void);
HX_NO_SSE uint8_t  hx_gus_mt32_get_mode(void);
HX_NO_SSE uint8_t  hx_gus_mt32_is_active(void);
HX_NO_SSE uint8_t  hx_gus_mt32_map_program(uint8_t mt32_prog);
HX_NO_SSE uint8_t  hx_gus_mt32_map_drum(uint8_t note);
HX_NO_SSE void     hx_gus_mt32_process_short(uint8_t status, uint8_t data1, uint8_t data2);
HX_NO_SSE void     hx_gus_mt32_process_byte(uint8_t byte);

/* hx_irq_stub.asm GUS MIDI register-ABI wrappers */
extern void hx_gus_midi_reset_stub(void);
extern void hx_gus_midi_read_stub(void);
extern void hx_gus_midi_write_data_stub(void);
extern void hx_gus_midi_write_cmd_stub(void);
extern void hx_gus_midi_write_short_stub(void);

#endif /* HXDOSX_GUS_MIDI_H */
