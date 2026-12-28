#include "dsound_mix.h"

/* COM GUIDs matching SrcEmu/DSOUND/DSBUFFER.ASM & FACTORY.ASM */
static const hx_guid_t kIID_IUnknown = {
    0x00000000u, 0x0000u, 0x0000u, { 0xC0u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x46u }
};
static const hx_guid_t kIID_IDirectSoundBuffer = {
    0x279AFA85u, 0x4981u, 0x11CEu, { 0xA5u, 0x21u, 0x00u, 0x20u, 0xAFu, 0x0Bu, 0xE5u, 0x60u }
};
static const hx_guid_t kIID_IDirectSoundNotify = {
    0xB0210783u, 0x89CDu, 0x11D0u, { 0xAFu, 0x08u, 0x00u, 0xA0u, 0xC9u, 0x25u, 0xCDu, 0x16u }
};

HX_NO_SSE void hx_dsb_fire_stop_notifies(hx_dsb_t *b) {
    if (!b || b->notify_count == 0u || !b->notifies) {
        return;
    }
    for (uint32_t i = 0u; i < b->notify_count; i++) {
        if (b->notifies[i].dwOffset == HX_DSBPN_OFFSETSTOP && b->notifies[i].hEventNotify) {
            (void)SetEvent(b->notifies[i].hEventNotify);
        }
    }
}

HX_NO_SSE static hx_dsb_t *dsb_from_notify(void *pNotify) {
    return (hx_dsb_t *)((uint8_t *)pNotify - __builtin_offsetof(hx_dsb_t, vft_notify));
}

/* --- IDirectSoundBuffer vtable methods (21) --- */

HX_NO_SSE static uint32_t HX_STDCALL dsb_AddRef(hx_dsb_t *b) {
    return ++b->refcount;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_QueryInterface(hx_dsb_t *b, const hx_guid_t *riid, void **ppv) {
    if (!ppv || !riid) {
        return HX_DSERR_INVALIDPARAM;
    }
    if (hx_guid_eq(riid, &kIID_IDirectSoundBuffer) || hx_guid_eq(riid, &kIID_IUnknown)) {
        *ppv = b;
        (void)dsb_AddRef(b);
        return HX_DS_OK;
    }
    if (!b->is_primary && hx_guid_eq(riid, &kIID_IDirectSoundNotify)) {
        *ppv = (void *)&b->vft_notify;
        (void)dsb_AddRef(b);
        return HX_DS_OK;
    }
    *ppv = HX_NULL;
    return HX_DSERR_NOINTERFACE;
}

HX_NO_SSE uint32_t hx_dsb_release_internal(hx_dsb_t *b) {
    hx_dsobj_t *ds = b->ds;
    if (ds) {
        EnterCriticalSection(ds->cs_storage);
        b->playing = 0u;
        hx_ds_unlink_buffer(ds, b);
        if (ds->primary_buf == b) {
            ds->primary_buf = HX_NULL;
        }
        LeaveCriticalSection(ds->cs_storage);
    }

    if (b->notifies) {
        (void)LocalFree(b->notifies);
        b->notifies = HX_NULL;
        b->notify_count = 0u;
    }
    if (b->pcm) {
        b->pcm->refcount--;
        if (b->pcm->refcount == 0u) {
            if (!b->pcm->is_primary_dma && b->pcm->data) {
                (void)VirtualFree(b->pcm->data, 0u, HX_MEM_RELEASE);
            }
            (void)LocalFree(b->pcm);
        }
        b->pcm = HX_NULL;
    }
    (void)LocalFree(b);
    return 0u;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Release(hx_dsb_t *b) {
    if (b->refcount == 0u) return 0u;
    b->refcount--;
    if (b->refcount != 0u) {
        return b->refcount;
    }
    return hx_dsb_release_internal(b);
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetCaps(hx_dsb_t *b, HX_DSBCAPS *caps) {
    if (!caps || caps->dwSize < sizeof(HX_DSBCAPS)) {
        return HX_DSERR_INVALIDPARAM;
    }
    caps->dwFlags              = b->ds_flags;
    caps->dwBufferBytes        = b->pcm ? b->pcm->size : 0u;
    caps->dwUnlockTransferRate = 100000u;
    caps->dwPlayCpuOverhead    = b->is_primary ? 0u : 1u;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetCurrentPosition(hx_dsb_t *b,
                                                          uint32_t *pPlay,
                                                          uint32_t *pWrite) {
    if (!b->pcm || b->pcm->size == 0u) {
        if (pPlay) *pPlay = 0u;
        if (pWrite) *pWrite = 0u;
        return HX_DS_OK;
    }
    uint32_t size = b->pcm->size;
    uint32_t play = 0u;

    EnterCriticalSection(b->ds->cs_storage);
    if (b->is_primary) {
        play = (uint32_t)(b->pos_fp16 >> 16) % size;
    } else {
        uint32_t fb = (uint32_t)b->wfx.nBlockAlign;
        if (fb == 0u) fb = 1u;
        play = ((uint32_t)(b->pos_fp16 >> 16) * fb) % size;
    }
    LeaveCriticalSection(b->ds->cs_storage);

    if (pPlay) *pPlay = play;
    if (pWrite) {
        uint32_t lead = b->wfx.nAvgBytesPerSec >> 6; /* ~15.6 ms write cursor lead */
        if (lead == 0u) lead = HX_DS_CHUNK_BYTES;
        *pWrite = (play + lead) % size;
    }
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetFormat(hx_dsb_t *b,
                                                 HX_WAVEFORMATEX *pwfx,
                                                 uint32_t cbAlloc,
                                                 uint32_t *pcbWritten) {
    if (pwfx && cbAlloc > 0u) {
        uint32_t n = (cbAlloc < sizeof(HX_WAVEFORMATEX)) ? cbAlloc : (uint32_t)sizeof(HX_WAVEFORMATEX);
        hx_ds_copy_bytes(pwfx, b->is_primary ? &b->ds->primary_wfx : &b->wfx, n);
    }
    if (pcbWritten) {
        *pcbWritten = sizeof(HX_WAVEFORMATEX);
    }
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetVolume(hx_dsb_t *b, int32_t *plVol) {
    if (!plVol) return HX_DSERR_INVALIDPARAM;
    *plVol = b->volume_mb;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetPan(hx_dsb_t *b, int32_t *plPan) {
    if (!plPan) return HX_DSERR_INVALIDPARAM;
    *plPan = b->pan_mb;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetFrequency(hx_dsb_t *b, uint32_t *pdwFreq) {
    if (!pdwFreq) return HX_DSERR_INVALIDPARAM;
    *pdwFreq = b->is_primary ? b->ds->primary_wfx.nSamplesPerSec : b->freq_hz;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_GetStatus(hx_dsb_t *b, uint32_t *pdwStatus) {
    if (!pdwStatus) return HX_DSERR_INVALIDPARAM;
    uint32_t st = 0u;
    if (b->playing) {
        st |= HX_DSBSTATUS_PLAYING;
        if (b->looping) st |= HX_DSBSTATUS_LOOPING;
    }
    *pdwStatus = st;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Initialize(hx_dsb_t *b, void *lpDS, const void *lpDesc) {
    (void)b; (void)lpDS; (void)lpDesc;
    return HX_DSERR_ALREADYINITIALIZED;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Lock(hx_dsb_t *b,
                                            uint32_t dwWriteCursor,
                                            uint32_t dwWriteBytes,
                                            void **ppPtr1,
                                            uint32_t *pBytes1,
                                            void **ppPtr2,
                                            uint32_t *pBytes2,
                                            uint32_t dwFlags) {
    if (!b->pcm || !b->pcm->data || !ppPtr1 || !pBytes1) {
        return HX_DSERR_INVALIDPARAM;
    }
    uint32_t size = b->pcm->size;
    if (dwFlags & HX_DSBLOCK_FROMWRITECURSOR) {
        (void)dsb_GetCurrentPosition(b, HX_NULL, &dwWriteCursor);
    }
    if (dwFlags & HX_DSBLOCK_ENTIREBUFFER) {
        dwWriteBytes = size;
    }
    if (dwWriteCursor > size || dwWriteBytes > size) {
        return HX_DSERR_INVALIDPARAM;
    }
    if (dwWriteCursor == size) {
        dwWriteCursor = 0u;
    }

    uint32_t tail = size - dwWriteCursor;
    *ppPtr1 = b->pcm->data + dwWriteCursor;
    if (tail >= dwWriteBytes) {
        *pBytes1 = dwWriteBytes;
        if (ppPtr2) *ppPtr2 = HX_NULL;
        if (pBytes2) *pBytes2 = 0u;
    } else {
        *pBytes1 = tail;
        if (ppPtr2) *ppPtr2 = b->pcm->data;
        if (pBytes2) *pBytes2 = dwWriteBytes - tail;
    }
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Play(hx_dsb_t *b,
                                            uint32_t dwReserved1,
                                            uint32_t dwPriority,
                                            uint32_t dwFlags) {
    (void)dwReserved1;
    (void)dwPriority;
    if (!b->ds->mixer_running) {
        uint32_t rc = hx_ds_start_mixer(b->ds);
        if (rc != HX_DS_OK) {
            return rc;
        }
    }
    EnterCriticalSection(b->ds->cs_storage);
    b->looping = (dwFlags & HX_DSBPLAY_LOOPING) ? 1u : 0u;
    b->playing = 1u;
    LeaveCriticalSection(b->ds->cs_storage);
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_SetCurrentPosition(hx_dsb_t *b, uint32_t dwNewPos) {
    if (b->is_primary) {
        return HX_DSERR_INVALIDCALL;
    }
    if (!b->pcm || dwNewPos >= b->pcm->size) {
        return HX_DSERR_INVALIDPARAM;
    }
    uint32_t fb = (uint32_t)b->wfx.nBlockAlign;
    if (fb == 0u) fb = 1u;
    EnterCriticalSection(b->ds->cs_storage);
    b->pos_fp16 = (uint64_t)(dwNewPos / fb) << 16;
    LeaveCriticalSection(b->ds->cs_storage);
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_SetFormat(hx_dsb_t *b, const HX_WAVEFORMATEX *pwfx) {
    if (!b->is_primary || !pwfx) {
        return HX_DSERR_INVALIDCALL;
    }
    if (pwfx->wFormatTag != HX_WAVE_FORMAT_PCM) {
        return HX_DSERR_BADFORMAT;
    }
    if (pwfx->nChannels == 0u || pwfx->nChannels > 2u ||
        (pwfx->wBitsPerSample != 8u && pwfx->wBitsPerSample != 16u) ||
        pwfx->nSamplesPerSec < HX_DS_MIN_FREQ || pwfx->nSamplesPerSec > HX_DS_MAX_FREQ) {
        return HX_DSERR_BADFORMAT;
    }

    uint8_t was_running = b->ds->mixer_running;
    if (was_running) {
        hx_ds_stop_mixer(b->ds);
    }

    HX_WAVEFORMATEX wf = *pwfx;
    wf.nBlockAlign     = (uint16_t)(wf.nChannels * (wf.wBitsPerSample >> 3));
    wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
    wf.cbSize          = 0u;
    b->ds->primary_wfx = wf;
    b->wfx             = wf;

    if (was_running) {
        return hx_ds_start_mixer(b->ds);
    }
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_SetVolume(hx_dsb_t *b, int32_t lVolume) {
    if (lVolume < HX_DSBVOLUME_MIN) lVolume = HX_DSBVOLUME_MIN;
    if (lVolume > HX_DSBVOLUME_MAX) lVolume = HX_DSBVOLUME_MAX;
    EnterCriticalSection(b->ds->cs_storage);
    b->volume_mb = lVolume;
    hx_ds_recalc_gains(b);
    LeaveCriticalSection(b->ds->cs_storage);
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_SetPan(hx_dsb_t *b, int32_t lPan) {
    if (lPan < HX_DSBPAN_LEFT) lPan = HX_DSBPAN_LEFT;
    if (lPan > HX_DSBPAN_RIGHT) lPan = HX_DSBPAN_RIGHT;
    EnterCriticalSection(b->ds->cs_storage);
    b->pan_mb = lPan;
    hx_ds_recalc_gains(b);
    LeaveCriticalSection(b->ds->cs_storage);
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_SetFrequency(hx_dsb_t *b, uint32_t dwFreq) {
    if (b->is_primary) {
        return HX_DSERR_INVALIDCALL;
    }
    if (dwFreq == 0u) {
        dwFreq = b->wfx.nSamplesPerSec;
    } else if (dwFreq < HX_DS_MIN_FREQ || dwFreq > HX_DS_MAX_FREQ) {
        return HX_DSERR_INVALIDPARAM;
    }
    EnterCriticalSection(b->ds->cs_storage);
    b->freq_hz = dwFreq;
    LeaveCriticalSection(b->ds->cs_storage);
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Stop(hx_dsb_t *b) {
    uint8_t was_playing = 0u;
    EnterCriticalSection(b->ds->cs_storage);
    was_playing = b->playing;
    b->playing = 0u;
    LeaveCriticalSection(b->ds->cs_storage);
    if (was_playing) {
        hx_dsb_fire_stop_notifies(b);
    }
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Unlock(hx_dsb_t *b, void *p1, uint32_t s1, void *p2, uint32_t s2) {
    (void)b; (void)p1; (void)s1; (void)p2; (void)s2;
    return HX_DS_OK;
}

HX_NO_SSE static uint32_t HX_STDCALL dsb_Restore(hx_dsb_t *b) {
    (void)b;
    return HX_DS_OK;
}

/* --- IDirectSoundNotify vtable methods (4) --- */

HX_NO_SSE static uint32_t HX_STDCALL dsn_QueryInterface(void *pNotify, const hx_guid_t *riid, void **ppv) {
    return dsb_QueryInterface(dsb_from_notify(pNotify), riid, ppv);
}

HX_NO_SSE static uint32_t HX_STDCALL dsn_AddRef(void *pNotify) {
    return dsb_AddRef(dsb_from_notify(pNotify));
}

HX_NO_SSE static uint32_t HX_STDCALL dsn_Release(void *pNotify) {
    return dsb_Release(dsb_from_notify(pNotify));
}

HX_NO_SSE static uint32_t HX_STDCALL dsn_SetNotificationPositions(void *pNotify,
                                                                  uint32_t count,
                                                                  const HX_DSBPOSITIONNOTIFY *pos) {
    hx_dsb_t *b = dsb_from_notify(pNotify);
    if (b->playing) {
        return HX_DSERR_INVALIDCALL;
    }
    if (count > 0u && !pos) {
        return HX_DSERR_INVALIDPARAM;
    }
    for (uint32_t i = 0u; i < count; i++) {
        if (!pos[i].hEventNotify) {
            return HX_DSERR_INVALIDPARAM;
        }
        (void)ResetEvent(pos[i].hEventNotify);
    }

    HX_DSBPOSITIONNOTIFY *copy = HX_NULL;
    if (count > 0u) {
        copy = (HX_DSBPOSITIONNOTIFY *)LocalAlloc(HX_LMEM_ZEROINIT,
                                                  count * (uint32_t)sizeof(HX_DSBPOSITIONNOTIFY));
        if (!copy) {
            return HX_DSERR_OUTOFMEMORY;
        }
        hx_ds_copy_bytes(copy, pos, count * (uint32_t)sizeof(HX_DSBPOSITIONNOTIFY));
    }

    EnterCriticalSection(b->ds->cs_storage);
    if (b->notifies) {
        (void)LocalFree(b->notifies);
    }
    b->notifies = copy;
    b->notify_count = count;
    LeaveCriticalSection(b->ds->cs_storage);
    return HX_DS_OK;
}

static const void *const g_dsb_vft[21] = {
    (const void *)&dsb_QueryInterface,
    (const void *)&dsb_AddRef,
    (const void *)&dsb_Release,
    (const void *)&dsb_GetCaps,
    (const void *)&dsb_GetCurrentPosition,
    (const void *)&dsb_GetFormat,
    (const void *)&dsb_GetVolume,
    (const void *)&dsb_GetPan,
    (const void *)&dsb_GetFrequency,
    (const void *)&dsb_GetStatus,
    (const void *)&dsb_Initialize,
    (const void *)&dsb_Lock,
    (const void *)&dsb_Play,
    (const void *)&dsb_SetCurrentPosition,
    (const void *)&dsb_SetFormat,
    (const void *)&dsb_SetVolume,
    (const void *)&dsb_SetPan,
    (const void *)&dsb_SetFrequency,
    (const void *)&dsb_Stop,
    (const void *)&dsb_Unlock,
    (const void *)&dsb_Restore
};

static const void *const g_dsn_vft[4] = {
    (const void *)&dsn_QueryInterface,
    (const void *)&dsn_AddRef,
    (const void *)&dsn_Release,
    (const void *)&dsn_SetNotificationPositions
};

/* --- Internal Constructors --- */

HX_NO_SSE uint32_t hx_dsb_create(hx_dsobj_t *ds, const HX_DSBUFFERDESC *desc, hx_dsb_t **out_buf) {
    if (!desc || !out_buf) return HX_DSERR_INVALIDPARAM;
    *out_buf = HX_NULL;

    if (desc->dwFlags & HX_DSBCAPS_CTRL3D) {
        return HX_DSERR_UNSUPPORTED;
    }

    uint8_t is_primary = (desc->dwFlags & HX_DSBCAPS_PRIMARYBUFFER) ? 1u : 0u;
    if (is_primary) {
        if (desc->lpwfxFormat != HX_NULL || desc->dwBufferBytes != 0u) {
            return HX_DSERR_INVALIDPARAM;
        }
    } else {
        if (!desc->lpwfxFormat || desc->dwBufferBytes == 0u) {
            return HX_DSERR_INVALIDPARAM;
        }
        const HX_WAVEFORMATEX *wf = desc->lpwfxFormat;
        if (wf->wFormatTag != HX_WAVE_FORMAT_PCM ||
            wf->nChannels == 0u || wf->nChannels > 2u ||
            (wf->wBitsPerSample != 8u && wf->wBitsPerSample != 16u)) {
            return HX_DSERR_BADFORMAT;
        }
    }

    hx_dsb_t *b = (hx_dsb_t *)LocalAlloc(HX_LMEM_ZEROINIT, sizeof(hx_dsb_t));
    hx_ds_pcm_data_t *pcm = (hx_ds_pcm_data_t *)LocalAlloc(HX_LMEM_ZEROINIT, sizeof(hx_ds_pcm_data_t));
    if (!b || !pcm) {
        if (b) (void)LocalFree(b);
        if (pcm) (void)LocalFree(pcm);
        return HX_DSERR_OUTOFMEMORY;
    }

    uint32_t alloc_bytes = is_primary ? (HX_DS_CHUNK_BYTES * HX_DS_NUM_CHUNKS) : desc->dwBufferBytes;
    uint8_t *mem = (uint8_t *)VirtualAlloc(HX_NULL, alloc_bytes, HX_MEM_COMMIT, HX_PAGE_READWRITE);
    if (!mem) {
        (void)LocalFree(b);
        (void)LocalFree(pcm);
        return HX_DSERR_OUTOFMEMORY;
    }

    pcm->data           = mem;
    pcm->size           = alloc_bytes;
    pcm->refcount       = 1u;
    pcm->is_primary_dma = 0u;

    b->vft        = (const void *)g_dsb_vft;
    b->vft_notify = (const void *)g_dsn_vft;
    b->refcount   = 1u;
    b->ds         = ds;
    b->ds_flags   = desc->dwFlags;
    b->is_primary = is_primary;
    b->pcm        = pcm;
    b->volume_mb  = HX_DSBVOLUME_MAX;
    b->pan_mb     = 0;
    hx_ds_recalc_gains(b);

    if (is_primary) {
        b->wfx = ds->primary_wfx;
        b->freq_hz = ds->primary_wfx.nSamplesPerSec;
        ds->primary_buf = b;
    } else {
        b->wfx = *desc->lpwfxFormat;
        b->wfx.nBlockAlign     = (uint16_t)(b->wfx.nChannels * (b->wfx.wBitsPerSample >> 3));
        b->wfx.nAvgBytesPerSec = b->wfx.nSamplesPerSec * b->wfx.nBlockAlign;
        b->wfx.cbSize          = 0u;
        b->freq_hz             = b->wfx.nSamplesPerSec;
        if (b->wfx.wBitsPerSample == 8u) {
            for (uint32_t i = 0u; i < alloc_bytes; i++) {
                mem[i] = 0x80u;
            }
        }
    }

    *out_buf = b;
    return HX_DS_OK;
}

HX_NO_SSE uint32_t hx_dsb_duplicate(hx_dsobj_t *ds, hx_dsb_t *src, hx_dsb_t **out_buf) {
    if (!ds || !src || !out_buf || src->is_primary || !src->pcm) {
        return HX_DSERR_INVALIDPARAM;
    }
    *out_buf = HX_NULL;

    hx_dsb_t *b = (hx_dsb_t *)LocalAlloc(HX_LMEM_ZEROINIT, sizeof(hx_dsb_t));
    if (!b) {
        return HX_DSERR_OUTOFMEMORY;
    }

    EnterCriticalSection(ds->cs_storage);
    src->pcm->refcount++;
    LeaveCriticalSection(ds->cs_storage);

    b->vft        = (const void *)g_dsb_vft;
    b->vft_notify = (const void *)g_dsn_vft;
    b->refcount   = 1u;
    b->ds         = ds;
    b->ds_flags   = src->ds_flags;
    b->is_primary = 0u;
    b->playing    = 0u;
    b->looping    = 0u;
    b->wfx        = src->wfx;
    b->pcm        = src->pcm;
    b->freq_hz    = src->freq_hz;
    b->volume_mb  = src->volume_mb;
    b->pan_mb     = src->pan_mb;
    b->pos_fp16   = 0u;
    hx_ds_recalc_gains(b);

    *out_buf = b;
    return HX_DS_OK;
}
