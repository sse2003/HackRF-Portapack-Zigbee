/*
 * Copyright (C) 2026 Zigbee RX external app authors
 *
 * Compact libc overrides for the FT8 baseband image only. The Debian-built
 * newlib pulls (memcpy/memset sizes and the malloc -> _sbrk_r -> ChibiOS
 * syscalls chain) are larger than with the official toolchain, which pushed
 * the ft8_rx external app over the 40 KiB m4_code budget. Object files take
 * precedence over archive members, so these definitions replace libc's
 * without touching any other image. Volatile pointers keep GCC from rewriting
 * the loops into memcpy/memset calls.
 */

#include <stddef.h>
#include <stdint.h>
#include <ch.h>

__attribute__((used))
void* memcpy(void* dst, const void* src, size_t n) {
    volatile uint8_t* d = (volatile uint8_t*)dst;
    const volatile uint8_t* s = (const volatile uint8_t*)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

__attribute__((used))
void* memset(void* dst, int c, size_t n) {
    volatile uint8_t* d = (volatile uint8_t*)dst;
    while (n--) {
        *d++ = (uint8_t)c;
    }
    return dst;
}

/* minimal heap on top of the ChibiOS default heap; keeps libc's malloc
 * machinery (and the _sbrk_r pull) out of the image */
__attribute__((used))
void* malloc(size_t n) {
    if (n == 0) {
        n = 1;
    }
    return chHeapAlloc(NULL, n);
}

__attribute__((used))
void free(void* p) {
    if (p) {
        chHeapFree(p);
    }
}
