#include "dsound_mix.h"

/* COM GUIDs matching SrcEmu/DSOUND/DSOBJ.ASM */
static const hx_guid_t kIID_IUnknown = {
    0x00000000u, 0x0000u, 0x0000u, { 0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x46u }
};

/* Exported GUID symbol referenced by external DirectSound clients */
const hx_guid_t IID_IDirectSound = {
    0x279AFA83u, 0x4981u, 0x11CEu, { 0xA5u, 0x21u, 0x00u, 0x20u, 0xAFu, 0x0Bu, 0xE5u, 0x60u }
};

/* Ring-3 multi-voice mixer thread (runs under M1.5 FXSAVE/FXRSTOR protection) */
HX_NO_SSE static uint32_t HX_STDCALL ds_mixer_thread(void *param) {
    hx_dsobj_t *ds = (hx_dsobj_t *)param;
    while (!ds->stop_thread) {
        (void)WaitForSingleObject(ds->hEvent, 15u);
        if (ds->stop_thread) {
            break;
        }
        uint32_t mixed = 0u;
        for (uint32_t i = 0u; i < HX_DS_NUM_CHUNKS; i++) {
            HX_WAVEHDR *wh = &ds->chunks[i];
            if ((wh->dwFlags & HX_WHDR_DONE) && !ds->stop_thread) {
                hx_ds_mix_chunk(ds, wh->lpData, wh->dwBufferLength);
                (void)waveOutWrite(ds->hwo, wh, sizeof(HX_WAVEHDR));
                mixed++;
            }
        }
        if (mixed == 0u && !ds->stop_thread && ds->hwo) {
            HX_MMTIME mmt;
            mmt.wType = 4u; /* TIME_BYTES */
            (void)waveOutGetPosition(ds->hwo, &mmt, (uint32_t)sizeof(mmt));
            for (uint32_t i = 0u; i < HX_DS_NUM_CHUNKS; i++) {
                HX_WAVEHDR *wh = &ds->chunks[i];
                if ((wh->dwFlags & HX_WHDR_DONE) && !ds->stop_thread) {
                    hx_ds_mix_chunk(ds, wh->lpData, wh->dwBufferLength);
                    (void)waveOutWrite(ds->hwo, wh, sizeof(HX_WAVEHDR));
                }
            }
        }
    }
    return 0u;
}

HX_NO_SSE uint32_t hx_ds_start_mixer(hx_dsobj_t *ds) {
    if (ds->mixer_running) {
        return HX_DS_OK;
    }

    ds->hEvent = CreateEventA(HX_NULL, HX_FALSE, HX_FALSE, HX_NULL);
    if (!ds->hEvent) {
        return HX_DSERR_OUTOFMEMORY;
    }

    uint32_t rc = waveOutOpen(&ds->hwo,
                              HX_WAVE_MAPPER,
                              &ds->primary_wfx,
                              (uint32_t)(uintptr_t)ds->hEvent,
                              0u,
                              HX_CALLBACK_EVENT);
    if (rc != 0u || !ds->hwo) {
        (void)CloseHandle(ds->hEvent);
        ds->hEvent = HX_NULL;
        ds->hwo    = HX_NULL;
        return HX_DSERR_ALLOCATED;
    }

    uint32_t fb = (uint32_t)ds->primary_wfx.nBlockAlign;
    if (fb == 0u) fb = 4u;
    uint32_t chunk_bytes = HX_DS_CHUNK_FRAMES * fb;
    if (chunk_bytes > HX_DS_CHUNK_BYTES) {
        chunk_bytes = HX_DS_CHUNK_BYTES - (HX_DS_CHUNK_BYTES % fb);
    }

    ds->stop_thread = 0u;
    for (uint32_t i = 0u; i < HX_DS_NUM_CHUNKS; i++) {
        HX_WAVEHDR *wh = &ds->chunks[i];
        hx_ds_zero_bytes(wh, sizeof(HX_WAVEHDR));
        wh->lpData         = ds->chunk_pcm[i];
        wh->dwBufferLength = chunk_bytes;
        hx_ds_zero_bytes(ds->chunk_pcm[i], chunk_bytes);
        (void)waveOutPrepareHeader(ds->hwo, wh, sizeof(HX_WAVEHDR));
        (void)waveOutWrite(ds->hwo, wh, sizeof(HX_WAVEHDR));
    }

    uint32_t tid = 0u;
    ds->hThread = CreateThread(HX_NULL, 0u, &ds_mixer_thread, ds, 0u, &tid);
    if (!ds->hThread) {
        (void)waveOutReset(ds->hwo);
        for (uint32_t i = 0u; i < HX_DS_NUM_CHUNKS; i++) {
            (void)waveOutUnprepareHeader(ds->hwo, &ds->chunks[i], sizeof(HX_WAVEHDR));
        }
        (void)waveOutClose(ds->hwo);
        (void)CloseHandle(ds->hEvent);
        ds->hwo    = HX_NULL;
        ds->hEvent = HX_NULL;
        return HX_DSERR_OUTOFMEMORY;
    }
    (void)SetThreadPriority(ds->hThread, HX_THREAD_PRIORITY_HIGHEST);
    ds->mixer_running = 1u;
    return HX_DS_OK;
}

HX_NO_SSE void hx_ds_stop_mixer(hx_dsobj_t *ds) {
    if (!ds->mixer_running) {
        return;
    }
    ds->stop_thread = 1u;
    if (ds->hEvent) {
        (void)SetEvent(ds->hEvent);
    }
    if (ds->hwo) {
        (void)waveOutReset(ds->hwo);
    }
    if (ds->hThread) {
        (void)WaitForSingleObject(ds->hThread, 1000u);
        (void)CloseHandle(ds->hThread);
        ds->hThread = HX_NULL;
    }
    if (ds->hwo) {
        for (uint32_t i = 0u; i < HX_DS_NUM_CHUNKS; i++) {
            if (ds->chunks[i].dwFlags & HX_WHDR_PREPARED) {
                (void)waveOutUnprepareHeader(ds->hwo, &ds->chunks[i], sizeof(HX_WAVEHDR));
            }
        }
        (void)waveOutClose(ds->hwo);
        ds->hwo = HX_NULL;
    }
    if (ds->hEvent) {
        (void)CloseHandle(ds->hEvent);
        ds->hEvent = HX_NULL;
    }
    ds->mixer_running = 0u;
}

HX_NO_SSE static int32_t ds_register_buffer(hx_dsobj_t *ds, hx_dsb_t *buf) {
    EnterCriticalSection(ds->cs_storage);
    for (uint32_t i = 0u; i < HX_DS_MAX_BUFFERS; i++) {
        if (!ds->buffers[i]) {
            ds->buffers[i] = buf;
            LeaveCriticalSection(ds->cs_storage);
            return 1;
        }
    }
    LeaveCriticalSection(ds->cs_storage);
    return 0;
}

HX_NO_SSE void hx_ds_unlink_buffer(hx_dsobj_t *ds, hx_dsb_t *buf) {
    for (uint32_t i = 0u; i < HX_DS_MAX_BUFFERS; i++) {
        if (ds->buffers[i] == buf) {
            ds->buffers[i] = HX_NULL;
        }
    }
}

/* --- IDirectSound vtable methods (11) --- */

HX_NO_SSE static uint32_t HX_STDCALL ds_AddRef(hx_dsobj_t *ds) {
    return ++ds->refcount;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_QueryInterface(hx_dsobj_t *ds, const hx_guid_t *riid, void **ppv) {
    if (!ppv || !riid) {
        return HX_DSERR_INVALIDPARAM;
    }
    if (hx_guid_eq(riid, &IID_IDirectSound) || hx_guid_eq(riid, &kIID_IUnknown)) {
        *ppv = ds;
        (void)ds_AddRef(ds);
        return HX_DS_OK;
    }
    *ppv = HX_NULL;
    return HX_DSERR_NOINTERFACE;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_Release(hx_dsobj_t *ds) {
    if (ds->refcount == 0u) return 0u;
    ds->refcount--;
    if (ds->refcount != 0u) {
        return ds->refcount;
    }

    hx_ds_stop_mixer(ds);

    for (uint32_t i = 0u; i < HX_DS_MAX_BUFFERS; i++) {
        hx_dsb_t *b = ds->buffers[i];
        if (b) {
            b->ds = HX_NULL;
            ds->buffers[i] = HX_NULL;
            (void)hx_dsb_release_internal(b);
        }
    }
    DeleteCriticalSection(ds->cs_storage);
    (void)LocalFree(ds);
    return 0u;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_CreateSoundBuffer(hx_dsobj_t *ds,
                                                          const HX_DSBUFFERDESC *lpDesc,
                                                          hx_dsb_t **ppDSB,
                                                          void *pUnkOuter) {
    (void)pUnkOuter;
    if (!lpDesc || !ppDSB) {
        return HX_DSERR_INVALIDPARAM;
    }
    if (lpDesc->dwSize != 20u && lpDesc->dwSize != 36u) {
        return HX_DSERR_INVALIDPARAM;
    }

    hx_dsb_t *buf = HX_NULL;
    uint32_t rc = hx_dsb_create(ds, lpDesc, &buf);
    if (rc != HX_DS_OK) {
        return rc;
    }
    if (!ds_register_buffer(ds, buf)) {
        (void)hx_dsb_release_internal(buf);
        return HX_DSERR_OUTOFMEMORY;
    }
    *ppDSB = buf;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_GetCaps(hx_dsobj_t *ds, HX_DSCAPS *lpCaps) {
    (void)ds;
    if (!lpCaps || lpCaps->dwSize < sizeof(HX_DSCAPS)) {
        return HX_DSERR_INVALIDPARAM;
    }
    HX_WAVEOUTCAPSA woc;
    (void)waveOutGetDevCapsA(0u, &woc, sizeof(woc));

    uint32_t sz = lpCaps->dwSize;
    hx_ds_zero_bytes(lpCaps, sz);
    lpCaps->dwSize = sz;
    lpCaps->dwFlags = HX_DSCAPS_PRIMARYMONO | HX_DSCAPS_PRIMARYSTEREO |
                      HX_DSCAPS_PRIMARY8BIT | HX_DSCAPS_PRIMARY16BIT |
                      HX_DSCAPS_SECONDARYMONO | HX_DSCAPS_SECONDARYSTEREO |
                      HX_DSCAPS_SECONDARY8BIT | HX_DSCAPS_SECONDARY16BIT |
                      HX_DSCAPS_CONTINUOUSRATE;
    lpCaps->dwMinSecondarySampleRate = HX_DS_MIN_FREQ;
    lpCaps->dwMaxSecondarySampleRate = 44100u;
    lpCaps->dwPrimaryBuffers         = 1u;
    lpCaps->dwTotalHwMemBytes        = HX_DMABUF_SIZE;
    lpCaps->dwFreeHwMemBytes         = HX_DMABUF_SIZE;
    lpCaps->dwMaxContigFreeHwMemBytes = HX_DMABUF_SIZE;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_DuplicateSoundBuffer(hx_dsobj_t *ds,
                                                             hx_dsb_t *lpSrc,
                                                             hx_dsb_t **ppDst) {
    if (!lpSrc || !ppDst) {
        return HX_DSERR_INVALIDPARAM;
    }
    hx_dsb_t *dup = HX_NULL;
    uint32_t rc = hx_dsb_duplicate(ds, lpSrc, &dup);
    if (rc != HX_DS_OK) {
        return rc;
    }
    if (!ds_register_buffer(ds, dup)) {
        (void)hx_dsb_release_internal(dup);
        return HX_DSERR_OUTOFMEMORY;
    }
    *ppDst = dup;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_SetCooperativeLevel(hx_dsobj_t *ds, uint32_t hwnd, uint32_t dwLevel) {
    ds->hwnd = hwnd;
    ds->coop_level = dwLevel;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_Compact(hx_dsobj_t *ds) {
    (void)ds;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_GetSpeakerConfig(hx_dsobj_t *ds, uint32_t *pdwCfg) {
    if (!pdwCfg) return HX_DSERR_INVALIDPARAM;
    *pdwCfg = ds->speaker_cfg;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_SetSpeakerConfig(hx_dsobj_t *ds, uint32_t dwCfg) {
    ds->speaker_cfg = dwCfg;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL ds_Initialize(hx_dsobj_t *ds, const hx_guid_t *pGuid) {
    (void)pGuid;
    if (ds->flags & 1u) {
        return HX_DSERR_ALREADYINITIALIZED;
    }
    ds->flags |= 1u;
    return HX_DS_OK;
}

static const void *const g_ds_vft[11] = {
    (const void *)&ds_QueryInterface,
    (const void *)&ds_AddRef,
    (const void *)&ds_Release,
    (const void *)&ds_CreateSoundBuffer,
    (const void *)&ds_GetCaps,
    (const void *)&ds_DuplicateSoundBuffer,
    (const void *)&ds_SetCooperativeLevel,
    (const void *)&ds_Compact,
    (const void *)&ds_GetSpeakerConfig,
    (const void *)&ds_SetSpeakerConfig,
    (const void *)&ds_Initialize
};

/* --- Public Export: DirectSoundCreate (DSOUND.DEF @1) --- */

HX_NO_SSE uint32_t HX_STDCALL DirectSoundCreate(const hx_guid_t *pGuid,
                                                void **ppDS,
                                                void *pUnkOuter) {
    (void)pGuid;
    (void)pUnkOuter;
    if (!ppDS) {
        return HX_DSERR_INVALIDPARAM;
    }
    *ppDS = HX_NULL;

    if (waveOutGetNumDevs() == 0u) {
        return HX_DSERR_NODRIVER;
    }

    hx_dsobj_t *ds = (hx_dsobj_t *)LocalAlloc(HX_LMEM_ZEROINIT, sizeof(hx_dsobj_t));
    if (!ds) {
        return HX_DSERR_OUTOFMEMORY;
    }

    ds->vft                        = (const void *)g_ds_vft;
    ds->refcount                   = 1u;
    ds->coop_level                 = HX_DSSCL_NORMAL;
    ds->speaker_cfg                = HX_DSSPEAKER_STEREO;
    ds->primary_wfx.wFormatTag     = HX_WAVE_FORMAT_PCM;
    ds->primary_wfx.nChannels      = 2u;
    ds->primary_wfx.nSamplesPerSec = 44100u;
    ds->primary_wfx.wBitsPerSample = 16u;
    ds->primary_wfx.nBlockAlign    = 4u;
    ds->primary_wfx.nAvgBytesPerSec = 44100u * 4u;
    ds->primary_wfx.cbSize         = 0u;
    ds->sse1_enabled               = hx_ds_detect_sse1();

    InitializeCriticalSection(ds->cs_storage);
    *ppDS = ds;
    return HX_DS_OK;
}
