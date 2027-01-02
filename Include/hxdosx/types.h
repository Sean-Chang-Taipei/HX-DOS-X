#ifndef HXDOSX_TYPES_H
#define HXDOSX_TYPES_H

/* Freestanding fixed-width integer types for 32-bit x86 HX-DOS-X DLLs. */
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef signed short       int16_t;
typedef unsigned short     uint16_t;
typedef signed int         int32_t;
typedef unsigned int       uint32_t;
typedef signed long long   int64_t;
typedef unsigned long long uint64_t;

typedef uint32_t           uintptr_t;
typedef int32_t            intptr_t;
typedef uint32_t           size_t;

_Static_assert(sizeof(int8_t) == 1, "int8_t must be 1 byte");
_Static_assert(sizeof(uint8_t) == 1, "uint8_t must be 1 byte");
_Static_assert(sizeof(int16_t) == 2, "int16_t must be 2 bytes");
_Static_assert(sizeof(uint16_t) == 2, "uint16_t must be 2 bytes");
_Static_assert(sizeof(int32_t) == 4, "int32_t must be 4 bytes");
_Static_assert(sizeof(uint32_t) == 4, "uint32_t must be 4 bytes");
_Static_assert(sizeof(int64_t) == 8, "int64_t must be 8 bytes");
_Static_assert(sizeof(uint64_t) == 8, "uint64_t must be 8 bytes");
_Static_assert(sizeof(uintptr_t) == 4, "uintptr_t must be 4 bytes on i386");
_Static_assert(sizeof(size_t) == 4, "size_t must be 4 bytes on i386");

/* Minimal Win32-compatible freestanding aliases. */
typedef int32_t  HX_BOOL;
typedef uint32_t HX_DWORD;
typedef uint64_t HX_QWORD;

#define HX_FALSE ((HX_BOOL)0)
#define HX_TRUE  ((HX_BOOL)1)
#define HX_NULL  ((void *)0)

typedef union hx_large_integer {
    struct {
        uint32_t LowPart;
        int32_t  HighPart;
    };
    struct {
        uint32_t LowPart;
        int32_t  HighPart;
    } u;
    int64_t QuadPart;
} HX_LARGE_INTEGER;

_Static_assert(sizeof(HX_LARGE_INTEGER) == 8, "HX_LARGE_INTEGER must be 8 bytes");

typedef struct hx_guid {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} hx_guid_t;

_Static_assert(sizeof(hx_guid_t) == 16, "hx_guid_t must be 16 bytes");

/* ABI, section, and compiler-barrier macros. */
#define HX_STDCALL       __attribute__((stdcall))
#define HX_CDECL         __attribute__((cdecl))
#define HX_NO_SSE        __attribute__((target("no-sse")))
#define HX_TARGET_SSE1   __attribute__((target("sse,no-sse2")))
#define HX_USED          __attribute__((used))
#define HX_SECTION(name) __attribute__((section(name)))

#define HX_COMPILER_BARRIER() __asm__ volatile("" ::: "memory")

#endif /* HXDOSX_TYPES_H */
