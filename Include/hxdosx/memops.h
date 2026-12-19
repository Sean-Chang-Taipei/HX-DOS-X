#ifndef HXDOSX_MEMOPS_H
#define HXDOSX_MEMOPS_H

#include "types.h"

/* Exported Win32 memory APIs implemented in C (hx_memops.c). */
void   HX_STDCALL RtlFillMemory(void *buffer, uint32_t count, uint32_t cChar);
void   HX_STDCALL RtlZeroMemory(void *buffer, uint32_t count);
void * HX_STDCALL RtlMoveMemory(void *dest, const void *src, uint32_t count);

/* Internal diagnostics / runtime dispatch query helper. */
uint32_t HX_CDECL hx_memops_sse1_active(void);

#endif /* HXDOSX_MEMOPS_H */
