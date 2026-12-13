#ifndef HXDOSX_X86_IO_H
#define HXDOSX_X86_IO_H

#include "types.h"

/* Hardware port I/O primitives (strictly 32-bit x86 / Katmai safe). */
static inline uint8_t hx_inb(uint16_t port) {
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void hx_outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" :: "a"(val), "Nd"(port));
}

static inline uint16_t hx_inw(uint16_t port) {
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void hx_outw(uint16_t port, uint16_t val) {
    __asm__ volatile("outw %0, %1" :: "a"(val), "Nd"(port));
}

static inline uint32_t hx_inl(uint16_t port) {
    uint32_t val;
    __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static inline void hx_outl(uint16_t port, uint32_t val) {
    __asm__ volatile("outl %0, %1" :: "a"(val), "Nd"(port));
}

static inline void hx_io_wait(void) {
    hx_outb(0x80u, 0x00u);
}

/* Safely checks whether CPUID is supported by toggling EFLAGS.ID (bit 21). */
static inline int32_t hx_has_cpuid(void) {
    uint32_t before, after;
    __asm__ volatile(
        "pushfl\n\t"
        "popl %0\n\t"
        "movl %0, %1\n\t"
        "xorl $0x00200000, %1\n\t"
        "pushl %1\n\t"
        "popfl\n\t"
        "pushfl\n\t"
        "popl %1\n\t"
        "pushl %0\n\t"
        "popfl\n\t"
        : "=&r"(before), "=&r"(after)
        :
        : "cc"
    );
    return ((before ^ after) & 0x00200000u) != 0u;
}

static inline void hx_cpuid(uint32_t leaf,
                            uint32_t *eax_out,
                            uint32_t *ebx_out,
                            uint32_t *ecx_out,
                            uint32_t *edx_out) {
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid"
                     : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                     : "a"(leaf), "c"(0));
    if (eax_out) *eax_out = a;
    if (ebx_out) *ebx_out = b;
    if (ecx_out) *ecx_out = c;
    if (edx_out) *edx_out = d;
}

/* Reads the 64-bit time-stamp counter (RDTSC). */
static inline uint64_t hx_rdtsc(void) {
    uint64_t tsc;
    __asm__ volatile("rdtsc" : "=A"(tsc));
    return tsc;
}

/* Katmai-safe serialized RDTSC using CPUID leaf 0 (never uses SSE2 lfence). */
static inline uint64_t hx_rdtsc_serialized(void) {
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid"
                     : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                     : "a"(0)
                     : "memory");
    (void)a;
    (void)b;
    (void)c;
    (void)d;
    return hx_rdtsc();
}

/*
 * Two-step 64-bit unsigned by 32-bit unsigned division using x86 `divl`.
 * Avoids #DE overflow when (num >> 32) >= den and avoids libgcc __udivdi3.
 */
static inline uint64_t hx_udiv64_32(uint64_t num, uint32_t den) {
    uint32_t hi = (uint32_t)(num >> 32);
    uint32_t lo = (uint32_t)num;
    uint32_t q_hi = 0;
    uint32_t rem = hi;

    if (hi >= den) {
        __asm__("divl %2"
                : "=a"(q_hi), "=d"(rem)
                : "r"(den), "a"(hi), "d"(0));
    }

    uint32_t q_lo, r_lo;
    __asm__("divl %2"
            : "=a"(q_lo), "=d"(r_lo)
            : "r"(den), "a"(lo), "d"(rem));

    (void)r_lo;
    return ((uint64_t)q_hi << 32) | (uint64_t)q_lo;
}

#endif /* HXDOSX_X86_IO_H */
