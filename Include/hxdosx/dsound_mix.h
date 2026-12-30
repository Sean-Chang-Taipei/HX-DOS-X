#ifndef HXDOSX_DSOUND_MIX_H
#define HXDOSX_DSOUND_MIX_H

#include "types.h"
#include "x86_io.h"
#include "audio_hal.h"

/* Exact Win32 / DirectSound 7 structures (zero CRT / Windows SDK dependency) */
typedef struct hx_guid {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} hx_guid_t;

_Static_assert(sizeof(hx_guid_t) == 16, "hx_guid_t must be 16 bytes");

typedef struct hx_dscaps {
    uint32_t dwSize;
    uint32_t dwFlags;
    uint32_t dwMinSecondarySampleRate;
    uint32_t dwMaxSecondarySampleRate;
    uint32_t dwPrimaryBuffers;
    uint32_t dwMaxHwMixingAllBuffers;
    uint32_t dwMaxHwMixingStaticBuffers;
    uint32_t dwMaxHwMixingStreamingBuffers;
    uint32_t dwFreeHwMixingAllBuffers;
    uint32_t dwFreeHwMixingStaticBuffers;
    uint32_t dwFreeHwMixingStreamingBuffers;
    uint32_t dwMaxHw3DAllBuffers;
    uint32_t dwMaxHw3DStaticBuffers;
    uint32_t dwMaxHw3DStreamingBuffers;
    uint32_t dwFreeHw3DAllBuffers;
    uint32_t dwFreeHw3DStaticBuffers;
    uint32_t dwFreeHw3DStreamingBuffers;
    uint32_t dwTotalHwMemBytes;
    uint32_t dwFreeHwMemBytes;
    uint32_t dwMaxContigFreeHwMemBytes;
    uint32_t dwUnlockTransferRateHwBuffers;
    uint32_t dwPlayCpuOverheadSwBuffers;
    uint32_t dwReserved1;
    uint32_t dwReserved2;
} HX_DSCAPS;

_Static_assert(sizeof(HX_DSCAPS) == 96, "HX_DSCAPS must be 96 bytes");

typedef struct hx_dsbcaps {
    uint32_t dwSize;
    uint32_t dwFlags;
    uint32_t dwBufferBytes;
    uint32_t dwUnlockTransferRate;
    uint32_t dwPlayCpuOverhead;
} HX_DSBCAPS;

_Static_assert(sizeof(HX_DSBCAPS) == 20, "HX_DSBCAPS must be 20 bytes");

typedef struct hx_dsbufferdesc {
    uint32_t               dwSize;
    uint32_t               dwFlags;
    uint32_t               dwBufferBytes;
    uint32_t               dwReserved;
    const HX_WAVEFORMATEX *lpwfxFormat;
    hx_guid_t              guid3DAlgorithm;
} HX_DSBUFFERDESC;

_Static_assert(sizeof(HX_DSBUFFERDESC) == 36, "HX_DSBUFFERDESC must be 36 bytes");

typedef struct hx_dsbpositionnotify {
    uint32_t dwOffset;
    void    *hEventNotify;
} HX_DSBPOSITIONNOTIFY;

_Static_assert(sizeof(HX_DSBPOSITIONNOTIFY) == 8, "HX_DSBPOSITIONNOTIFY must be 8 bytes");

typedef struct hx_wavehdr {
    uint8_t  *lpData;
    uint32_t  dwBufferLength;
    uint32_t  dwBytesRecorded;
    uint32_t  dwUser;
    uint32_t  dwFlags;
    uint32_t  dwLoops;
    void     *lpNext;
    uint32_t  reserved;
} HX_WAVEHDR;

_Static_assert(sizeof(HX_WAVEHDR) == 32, "HX_WAVEHDR must be 32 bytes");

typedef struct hx_waveoutcapsa {
    uint16_t wMid;
    uint16_t wPid;
    uint32_t vDriverVersion;
    char     szPname[32];
    uint32_t dwFormats;
    uint16_t wChannels;
    uint16_t wReserved1;
    uint32_t dwSupport;
} HX_WAVEOUTCAPSA;

_Static_assert(sizeof(HX_WAVEOUTCAPSA) == 52, "HX_WAVEOUTCAPSA must be 52 bytes");

typedef struct hx_mmtime {
    uint32_t wType;
    union {
        uint32_t ms;
        uint32_t sample;
        uint32_t cb;
        uint32_t ticks;
    } u;
    uint32_t pad;
} HX_MMTIME;

_Static_assert(sizeof(HX_MMTIME) == 12, "HX_MMTIME must be 12 bytes");

/* DirectSound HRESULT codes (matching Include/DSOUND.INC) */
#define HX_DS_OK                  0x00000000u
#define HX_DSERR_ALLOCATED        0x8878000Au
#define HX_DSERR_CONTROLUNAVAIL   0x8878001Eu
#define HX_DSERR_INVALIDPARAM     0x80070057u
#define HX_DSERR_INVALIDCALL      0x88780032u
#define HX_DSERR_OUTOFMEMORY      0x8007000Eu
#define HX_DSERR_BADFORMAT        0x88780064u
#define HX_DSERR_UNSUPPORTED      0x80004001u
#define HX_DSERR_NODRIVER         0x88780078u
#define HX_DSERR_ALREADYINITIALIZED 0x88780082u
#define HX_DSERR_NOINTERFACE      0x80004002u
#define HX_DSERR_UNINITIALIZED    0x887800AAu

/* Capabilities & flags */
#define HX_DSCAPS_PRIMARYMONO      0x00000001u
#define HX_DSCAPS_PRIMARYSTEREO    0x00000002u
#define HX_DSCAPS_PRIMARY8BIT      0x00000004u
#define HX_DSCAPS_PRIMARY16BIT     0x00000008u
#define HX_DSCAPS_CONTINUOUSRATE   0x00000010u
#define HX_DSCAPS_EMULDRIVER       0x00000020u
#define HX_DSCAPS_SECONDARYMONO    0x00000100u
#define HX_DSCAPS_SECONDARYSTEREO  0x00000200u
#define HX_DSCAPS_SECONDARY8BIT    0x00000400u
#define HX_DSCAPS_SECONDARY16BIT   0x00000800u

#define HX_DSSCL_NORMAL            0x00000001u
#define HX_DSSCL_PRIORITY          0x00000002u
#define HX_DSSCL_EXCLUSIVE         0x00000003u
#define HX_DSSCL_WRITEPRIMARY      0x00000004u

#define HX_DSSPEAKER_STEREO        0x00000004u

#define HX_DSBCAPS_PRIMARYBUFFER       0x00000001u
#define HX_DSBCAPS_STATIC              0x00000002u
#define HX_DSBCAPS_LOCHARDWARE         0x00000004u
#define HX_DSBCAPS_LOCSOFTWARE         0x00000008u
#define HX_DSBCAPS_CTRL3D              0x00000010u
#define HX_DSBCAPS_CTRLFREQUENCY       0x00000020u
#define HX_DSBCAPS_CTRLPAN             0x00000040u
#define HX_DSBCAPS_CTRLVOLUME          0x00000080u
#define HX_DSBCAPS_CTRLPOSITIONNOTIFY  0x00000100u

#define HX_DSBPLAY_LOOPING             0x00000001u

#define HX_DSBLOCK_FROMWRITECURSOR     0x00000001u
#define HX_DSBLOCK_ENTIREBUFFER        0x00000002u

#define HX_DSBSTATUS_PLAYING           0x00000001u
#define HX_DSBSTATUS_LOOPING           0x00000004u

#define HX_DSBPN_OFFSETSTOP            0xFFFFFFFFu

#define HX_DSBVOLUME_MIN               (-10000)
#define HX_DSBVOLUME_MAX               0
#define HX_DSBPAN_LEFT                 (-10000)
#define HX_DSBPAN_RIGHT                10000

/* Win32 / WINMM constants */
#define HX_MEM_COMMIT                  0x00001000u
#define HX_MEM_RELEASE                 0x00008000u
#define HX_PAGE_READWRITE              0x00000004u
#define HX_LMEM_ZEROINIT               0x0040u
#define HX_WAVE_MAPPER                 0xFFFFFFFFu
#define HX_CALLBACK_EVENT              0x00050000u
#define HX_WHDR_DONE                   0x00000001u
#define HX_WHDR_PREPARED               0x00000002u
#define HX_THREAD_PRIORITY_HIGHEST     2
#define HX_WAIT_OBJECT_0               0x00000000u

/* Mixer architecture constants */
#define HX_DS_MAX_BUFFERS   64u
#define HX_DS_NUM_CHUNKS    4u
#define HX_DS_CHUNK_FRAMES  1024u  /* 4096 B @ 16-bit stereo (~23.2 ms @ 44.1 kHz) */
#define HX_DS_CHUNK_BYTES   4096u
#define HX_DS_MIN_FREQ      100u
#define HX_DS_MAX_FREQ      100000u

/* Shared PCM storage for zero-copy DuplicateSoundBuffer */
typedef struct hx_ds_pcm_data {
    uint8_t  *data;
    uint32_t  size;
    uint32_t  refcount;
    uint8_t   is_primary_dma;
    uint8_t   pad[3];
} hx_ds_pcm_data_t;

struct hx_dsobj;

typedef struct hx_dsb {
    const void             *vft;          /* offset 0: IDirectSoundBuffer vtable */
    const void             *vft_notify;   /* offset 4: IDirectSoundNotify vtable */
    uint32_t                refcount;
    struct hx_dsobj        *ds;
    uint32_t                ds_flags;
    uint8_t                 is_primary;
    uint8_t                 playing;
    uint8_t                 looping;
    uint8_t                 pad0;
    HX_WAVEFORMATEX         wfx;
    uint16_t                pad1;
    hx_ds_pcm_data_t       *pcm;
    uint32_t                freq_hz;
    int32_t                 volume_mb;    /* -10000..0 */
    int32_t                 pan_mb;       /* -10000..10000 */
    uint32_t                gain_l_q15;   /* 0..32768 */
    uint32_t                gain_r_q15;   /* 0..32768 */
    uint64_t                pos_fp16;     /* sample frames << 16 */
    uint32_t                notify_count;
    HX_DSBPOSITIONNOTIFY   *notifies;
} hx_dsb_t;

typedef struct hx_dsobj {
    const void       *vft;                /* IDirectSound vtable */
    uint32_t          refcount;
    uint32_t          hwnd;
    uint32_t          coop_level;
    uint32_t          flags;
    uint32_t          speaker_cfg;
    HX_WAVEFORMATEX   primary_wfx;
    uint16_t          pad0;
    hx_dsb_t         *primary_buf;
    hx_dsb_t         *buffers[HX_DS_MAX_BUFFERS];
    void             *hwo;
    void             *hEvent;
    void             *hThread;
    volatile uint32_t stop_thread;
    uint8_t           mixer_running;
    uint8_t           sse1_enabled;
    uint16_t          pad1;
    uint32_t          cs_storage[16];     /* 64 B storage for Win32 CRITICAL_SECTION */
    HX_WAVEHDR        chunks[HX_DS_NUM_CHUNKS];
    uint8_t           chunk_pcm[HX_DS_NUM_CHUNKS][HX_DS_CHUNK_BYTES] __attribute__((aligned(16)));
} hx_dsobj_t;

/* Win32 / WINMM stdcall imports (dkrnl32.lib + winmm.lib) */
extern void *   HX_STDCALL CreateEventA(void *lpAttr, HX_BOOL bManualReset, HX_BOOL bInitialState, const char *lpName);
extern HX_BOOL  HX_STDCALL SetEvent(void *hEvent);
extern HX_BOOL  HX_STDCALL ResetEvent(void *hEvent);
extern HX_BOOL  HX_STDCALL CloseHandle(void *hObject);
extern void *   HX_STDCALL CreateThread(void *lpAttr, uint32_t dwStackSize, uint32_t (HX_STDCALL *lpStart)(void *), void *lpParam, uint32_t dwFlags, uint32_t *lpThreadId);
extern HX_BOOL  HX_STDCALL SetThreadPriority(void *hThread, int32_t nPriority);
extern uint32_t HX_STDCALL WaitForSingleObject(void *hHandle, uint32_t dwMs);
extern void     HX_STDCALL InitializeCriticalSection(void *lpCS);
extern void     HX_STDCALL EnterCriticalSection(void *lpCS);
extern void     HX_STDCALL LeaveCriticalSection(void *lpCS);
extern void     HX_STDCALL DeleteCriticalSection(void *lpCS);
extern void *   HX_STDCALL VirtualAlloc(void *lpAddr, uint32_t dwSize, uint32_t flType, uint32_t flProtect);
extern HX_BOOL  HX_STDCALL VirtualFree(void *lpAddr, uint32_t dwSize, uint32_t dwFreeType);
extern void *   HX_STDCALL LocalAlloc(uint32_t uFlags, uint32_t uBytes);
extern void *   HX_STDCALL LocalFree(void *hMem);
extern void     HX_STDCALL Sleep(uint32_t dwMs);

extern uint32_t HX_STDCALL waveOutGetNumDevs(void);
extern uint32_t HX_STDCALL waveOutGetDevCapsA(uint32_t uDeviceID, HX_WAVEOUTCAPSA *pwoc, uint32_t cbwoc);
extern uint32_t HX_STDCALL waveOutOpen(void **phwo, uint32_t uDeviceID, const HX_WAVEFORMATEX *pwfx, uint32_t dwCallback, uint32_t dwInstance, uint32_t fdwOpen);
extern uint32_t HX_STDCALL waveOutClose(void *hwo);
extern uint32_t HX_STDCALL waveOutPrepareHeader(void *hwo, HX_WAVEHDR *pwh, uint32_t cbwh);
extern uint32_t HX_STDCALL waveOutUnprepareHeader(void *hwo, HX_WAVEHDR *pwh, uint32_t cbwh);
extern uint32_t HX_STDCALL waveOutWrite(void *hwo, HX_WAVEHDR *pwh, uint32_t cbwh);
extern uint32_t HX_STDCALL waveOutReset(void *hwo);
extern uint32_t HX_STDCALL waveOutGetPosition(void *hwo, HX_MMTIME *pmmt, uint32_t cbmmt);

/* Internal shared helpers */
static inline int32_t hx_guid_eq(const hx_guid_t *a, const hx_guid_t *b) {
    const uint32_t *pa = (const uint32_t *)a;
    const uint32_t *pb = (const uint32_t *)b;
    return (pa[0] == pb[0] && pa[1] == pb[1] && pa[2] == pb[2] && pa[3] == pb[3]) ? 1 : 0;
}

static inline void hx_ds_zero_bytes(void *ptr, uint32_t n) {
    uint8_t *p = (uint8_t *)ptr;
    for (uint32_t i = 0u; i < n; i++) p[i] = 0u;
}

static inline void hx_ds_copy_bytes(void *dst, const void *src, uint32_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0u; i < n; i++) d[i] = s[i];
}

/* hx_dsound.c */
HX_NO_SSE uint32_t hx_ds_start_mixer(hx_dsobj_t *ds);
HX_NO_SSE void     hx_ds_stop_mixer(hx_dsobj_t *ds);
HX_NO_SSE void     hx_ds_unlink_buffer(hx_dsobj_t *ds, hx_dsb_t *buf);

/* hx_dsound_buf.c */
HX_NO_SSE uint32_t hx_dsb_create(hx_dsobj_t *ds, const HX_DSBUFFERDESC *desc, hx_dsb_t **out_buf);
HX_NO_SSE uint32_t hx_dsb_duplicate(hx_dsobj_t *ds, hx_dsb_t *src, hx_dsb_t **out_buf);
HX_NO_SSE void     hx_dsb_fire_stop_notifies(hx_dsb_t *b);
HX_NO_SSE uint32_t hx_dsb_release_internal(hx_dsb_t *b);

/* hx_dsound_mix.c */
HX_NO_SSE uint8_t  hx_ds_detect_sse1(void);
HX_NO_SSE void     hx_ds_recalc_gains(hx_dsb_t *b);
HX_NO_SSE void     hx_ds_mix_chunk(hx_dsobj_t *ds, uint8_t *out_bytes, uint32_t chunk_bytes);

#endif /* HXDOSX_DSOUND_MIX_H */
