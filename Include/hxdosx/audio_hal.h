#ifndef HXDOSX_AUDIO_HAL_H
#define HXDOSX_AUDIO_HAL_H

#include "types.h"
#include "x86_io.h"

/* Exact layout match with Include/SB16.INC DMABUFFER (16 bytes). */
typedef struct hx_dmabuffer {
    uint32_t pStart;
    uint32_t pEnd;
    uint32_t pCsr;
    uint32_t dwSize;
} HX_DMABUFFER;

_Static_assert(sizeof(HX_DMABUFFER) == 16, "HX_DMABUFFER must be 16 bytes");

/* Exact layout match with Win32 WAVEFORMATEX (18 bytes packed). */
typedef struct __attribute__((packed)) hx_waveformat_ex {
    uint16_t wFormatTag;
    uint16_t nChannels;
    uint32_t nSamplesPerSec;
    uint32_t nAvgBytesPerSec;
    uint16_t nBlockAlign;
    uint16_t wBitsPerSample;
    uint16_t cbSize;
} HX_WAVEFORMATEX;

_Static_assert(sizeof(HX_WAVEFORMATEX) == 18, "HX_WAVEFORMATEX must be 18 bytes");

/* Exact layout match with Include/SB16.INC MIDIPROCS (20 bytes). */
typedef struct hx_midiprocs {
    void *pReset;
    void *pReadData;
    void *pWriteData;
    void *pWriteCmd;
    void *pWriteShortMsg;
} HX_MIDIPROCS;

_Static_assert(sizeof(HX_MIDIPROCS) == 20, "HX_MIDIPROCS must be 20 bytes");

typedef void (HX_STDCALL *HX_SNDEVENT_PROC)(HX_DMABUFFER *pBuf, uint32_t dwFlags);

#define HX_SND_BUFFERPLAYED   1u
#define HX_SND_FILLBUFFER     2u

#define HX_WAVE_FORMAT_QUERY  1u
#define HX_WAVE_FORMAT_UNK    0u
#define HX_WAVE_FORMAT_PCM    1u
#define HX_WAVE_FORMAT_ADPCM  2u

#define HX_DMABUF_SIZE        0x4000u /* 16 KB ring buffer */
#define HX_SBPRO_WAVE_FORMATS 0x0133u
#define HX_SB16_WAVE_FORMATS  0x0FFFu

/* Audio HAL backend selection */
typedef enum hx_audio_backend {
    HX_AUDIO_NONE    = 0,
    HX_AUDIO_GUS_MAX = 1, /* GF1 (MIDI) + CS4231A Codec (PCM) */
    HX_AUDIO_GUS_GF1 = 2, /* GF1-only (QEMU -device gus / GUS Classic) */
    HX_AUDIO_SB16    = 3  /* Legacy Sound Blaster 16/Pro fallback */
} hx_audio_backend_t;

typedef struct hx_gf1_dma_job {
    uint32_t phys_src;
    uint32_t dram_dst;
    uint32_t byte_len;
} hx_gf1_dma_job_t;

typedef struct hx_audio_state {
    uint8_t            backend;
    uint8_t            initialized;
    uint8_t            prepared;
    uint8_t            paused;

    HX_DMABUFFER       dma_buf;
    uint32_t           dma_phys;
    uint32_t           dma_size;
    uint32_t           dma_part;
    uint32_t           dma_play;
    uint32_t           dma_free;
    uint32_t           dos_sel;
    uint32_t           clr_value;

    uint32_t           bits_per_sample;
    uint32_t           channels;
    uint32_t           sample_rate;
    uint32_t           wave_vol;

    HX_SNDEVENT_PROC   event_proc;

    /* Active IRQ / 8259A PIC tracking */
    uint8_t            irq;
    uint8_t            pic_mask;
    uint8_t            old_pic_bit;
    uint8_t            irq_installed;
    uint16_t           pic_port;
    uint16_t           old_irq_sel;
    uint32_t           old_irq_off;
    uint8_t            old_cascade_bit;
    uint8_t            cascade_unmasked;
    uint16_t           pad0;

    /* GUS / GF1 / CS4231A configuration */
    uint16_t           gus_base;
    uint16_t           codec_base;
    uint8_t            gus_dram_dma;
    uint8_t            gus_adc_dma;
    uint8_t            gus_irq;
    uint8_t            gus_midi_irq;
    uint16_t           gus_dram_kb;
    uint8_t            gus_rev;
    uint8_t            gus_voices;
    uint8_t            gus_max_ctrl;
    uint8_t            gus_mix_img;
    uint8_t            codec_play_dma;
    uint8_t            codec_single_dma;
    uint8_t            codec_is_4231a;
    uint8_t            codec_mce_bit;
    uint8_t            codec_pdfr_valid;
    uint8_t            codec_reg_img[32];
    uint8_t            gf1_cur_part;
    uint8_t            gf1_num_parts;
    uint8_t            gf1_pcm_ctrl;
    uint8_t            swap_lr;
    uint32_t           gf1_ring_chan_bytes;
    uint32_t           gf1_part_chan_bytes;
    uint32_t           gf1_base_l;
    uint32_t           gf1_base_r;
    uint32_t           gf1_stage_l;
    uint32_t           gf1_stage_r;
    hx_gf1_dma_job_t   gf1_dma_q[4];
    uint8_t            gf1_dma_busy;
    uint8_t            gf1_dma_q_head;
    uint8_t            gf1_dma_q_tail;
    uint8_t            gf1_dma_is16;

    /* SB16 / SB Pro fallback configuration */
    uint16_t           sb_base;
    uint16_t           sb_midi;
    uint16_t           sb_irq_ack;
    uint8_t            sb_irq;
    uint8_t            sb_dma_low;
    int8_t             sb_dma_high;
    uint8_t            sb_dsp_ver;
    uint8_t            sb_pause_cmd;
    uint8_t            sb_cont_cmd;
    uint8_t            midi_use_mpu;
    uint8_t            sb_mpu_uart;
    uint32_t           sb_midi_vol;
    uint32_t           sb_model;
} hx_audio_state_t;

/* Win32 import from dkrnl32.lib */
extern uint32_t HX_STDCALL GetEnvironmentVariableA(const char *lpName,
                                                   char *lpBuffer,
                                                   uint32_t nSize);

/* Shared global state (defined in hx_audio_hal.c) */
extern hx_audio_state_t g_hx_audio;

/* hx_irq_stub.asm */
extern void hx_irq_trampoline(void);
extern void hx_midi_stub_reset(void);
extern void hx_midi_stub_read(void);
extern void hx_midi_stub_write(void);
extern void hx_midi_stub_short(void);
extern void hx_sb_mpu_reset_stub(void);
extern void hx_sb_mpu_read_stub(void);
extern void hx_sb_mpu_write_data_stub(void);
extern void hx_sb_mpu_write_cmd_stub(void);
extern void hx_sb_mpu_write_short_stub(void);

/* hx_audio_hal.c */
HX_NO_SSE void HX_CDECL hx_audio_isr_dispatch(void);
HX_NO_SSE void HX_STDCALL SndClearBuffer(HX_DMABUFFER *pBuffer, uint32_t dwSize);
HX_NO_SSE void hx_audio_advance_and_refill(hx_audio_state_t *st);

/* hx_dma_dpmi.c */
HX_NO_SSE int32_t  hx_dpmi_alloc_dma(hx_audio_state_t *st);
HX_NO_SSE void     hx_dpmi_free_dma(hx_audio_state_t *st);
HX_NO_SSE uint8_t  hx_irq_to_intvec(uint8_t irq);
HX_NO_SSE int32_t  hx_irq_install(hx_audio_state_t *st, uint8_t irq);
HX_NO_SSE void     hx_irq_uninstall(hx_audio_state_t *st);
HX_NO_SSE void     hx_pic_eoi(uint8_t irq);
HX_NO_SSE void     hx_dma_program_8237(uint8_t ch, uint32_t phys, uint32_t byte_len,
                                       uint8_t autoinit, uint8_t is_capture);
HX_NO_SSE void     hx_dma_mask_channel(uint8_t ch);
HX_NO_SSE uint32_t hx_dma_current_offset(uint8_t ch, uint32_t phys, uint32_t dma_size);

/* hx_gus_gf1.c */
HX_NO_SSE void     hx_gf1_delay(uint16_t base);
HX_NO_SSE void     hx_gf1_select_voice(uint16_t base, uint8_t voice);
HX_NO_SSE void     hx_gf1_write8(uint16_t base, uint8_t reg, uint8_t val);
HX_NO_SSE void     hx_gf1_write16(uint16_t base, uint8_t reg, uint16_t val);
HX_NO_SSE uint8_t  hx_gf1_read8(uint16_t base, uint8_t reg);
HX_NO_SSE uint16_t hx_gf1_read16(uint16_t base, uint8_t reg);
HX_NO_SSE void     hx_gf1_poke(uint16_t base, uint32_t addr20, uint8_t val);
HX_NO_SSE uint8_t  hx_gf1_peek(uint16_t base, uint32_t addr20);
HX_NO_SSE void     hx_gf1_ctrl_stop(uint16_t base, uint8_t reg);
HX_NO_SSE void     hx_gf1_addr_to_reg(uint32_t byte_addr, uint8_t is_16bit,
                                      uint16_t *hi_out, uint16_t *lo_out);
HX_NO_SSE int32_t  hx_gus_detect(hx_audio_state_t *st, uint8_t require_max);
HX_NO_SSE void     hx_gf1_reset(uint16_t base, uint8_t voices);
HX_NO_SSE void     hx_gus_set_interface(hx_audio_state_t *st, uint8_t is_max);
HX_NO_SSE void     hx_gf1_pcm_prepare_and_start(hx_audio_state_t *st);
HX_NO_SSE void     hx_gf1_pcm_sync_slice(hx_audio_state_t *st, uint32_t start_off, uint32_t byte_len);
HX_NO_SSE int32_t  hx_gf1_pcm_isr_handle(hx_audio_state_t *st);
HX_NO_SSE int32_t  hx_gf1_isr_drain_non_pcm(hx_audio_state_t *st);
HX_NO_SSE void     hx_gf1_pcm_pause(hx_audio_state_t *st);
HX_NO_SSE void     hx_gf1_pcm_continue(hx_audio_state_t *st);
HX_NO_SSE void     hx_gf1_pcm_stop(hx_audio_state_t *st);
HX_NO_SSE void     hx_gf1_pcm_poll_recover(hx_audio_state_t *st);
HX_NO_SSE uint32_t hx_gf1_pcm_play_delta(hx_audio_state_t *st);
HX_NO_SSE void     hx_gf1_pcm_apply_vol(hx_audio_state_t *st);

/* hx_cs4231.c */
HX_NO_SSE int32_t  hx_cs4231_probe_and_init(hx_audio_state_t *st);
HX_NO_SSE void     hx_cs4231_set_format(hx_audio_state_t *st);
HX_NO_SSE void     hx_cs4231_prepare_and_start(hx_audio_state_t *st);
HX_NO_SSE int32_t  hx_cs4231_isr_handle(hx_audio_state_t *st);
HX_NO_SSE void     hx_cs4231_pause(hx_audio_state_t *st);
HX_NO_SSE void     hx_cs4231_continue(hx_audio_state_t *st);
HX_NO_SSE void     hx_cs4231_deinit(hx_audio_state_t *st);
HX_NO_SSE uint32_t hx_cs4231_play_delta(hx_audio_state_t *st);
HX_NO_SSE void     hx_cs4231_apply_vol(hx_audio_state_t *st);

/* hx_sb16_fallback.c */
HX_NO_SSE int32_t  hx_sb16_detect_and_init(hx_audio_state_t *st);
HX_NO_SSE int32_t  hx_sb16_reset_dsp(hx_audio_state_t *st, uint16_t base);
HX_NO_SSE void     hx_sb16_prepare_and_start(hx_audio_state_t *st);
HX_NO_SSE int32_t  hx_sb16_isr_handle(hx_audio_state_t *st);
HX_NO_SSE void     hx_sb16_pause(hx_audio_state_t *st);
HX_NO_SSE void     hx_sb16_continue(hx_audio_state_t *st);
HX_NO_SSE uint32_t hx_sb16_play_delta(hx_audio_state_t *st);
HX_NO_SSE void     hx_sb16_apply_vol(hx_audio_state_t *st);
HX_NO_SSE void     hx_sb16_parse_blaster_midi(hx_audio_state_t *st);
HX_NO_SSE void     hx_sb16_apply_midi_vol(hx_audio_state_t *st);
HX_NO_SSE void     hx_sb_mpu_silence_all(void);
HX_NO_SSE uint32_t HX_CDECL hx_sb_mpu_reset_c(void);
HX_NO_SSE uint8_t  HX_CDECL hx_sb_mpu_read_data_c(void);
HX_NO_SSE void     HX_CDECL hx_sb_mpu_write_data_c(uint8_t data);
HX_NO_SSE void     HX_CDECL hx_sb_mpu_write_cmd_c(uint8_t cmd);
HX_NO_SSE void     HX_CDECL hx_sb_mpu_write_short_c(uint32_t msg);

/* Small freestanding helpers (inline to avoid libc/libgcc dependencies) */
static inline int32_t hx_tolower_ascii(int32_t c) {
    return (c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c;
}

static inline int32_t hx_strieq_ascii(const char *a, const char *b) {
    while (*a && *b) {
        if (hx_tolower_ascii((uint8_t)*a) != hx_tolower_ascii((uint8_t)*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0') ? 1 : 0;
}

static inline void hx_udelay_io(uint32_t count) {
    while (count--) {
        hx_io_wait();
    }
}

static inline uint32_t hx_irq_save_cli(void) {
    uint32_t eflags;
    __asm__ volatile("pushfl\n\tpopl %0\n\tcli" : "=r"(eflags) :: "memory");
    return eflags;
}

static inline void hx_irq_restore(uint32_t eflags) {
    __asm__ volatile("pushl %0\n\tpopfl" :: "r"(eflags) : "cc", "memory");
}

#endif /* HXDOSX_AUDIO_HAL_H */
