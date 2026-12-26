/*
 * Copyright (C) 2026 Zigbee RX external app authors
 *
 * Self-contained libc/libgcc shims for the Zigbee RX external app.
 *
 * The external app section only captures input sections whose names match
 * "*ui*external_app*zigbee_rx*" (see the generated external.ld), and the
 * loader relocates/copies only the resulting .external_app_zigbee_rx section.
 * Anything the app references from the main .text (libc/libgcc archive
 * members, weak template instantiations) would be called at THIS build's
 * flash addresses, which differ from the flashed (stock) firmware - causing
 * wild jumps on the device. Therefore every libc/libgcc symbol this app
 * needs is implemented HERE and pinned into the app section via section
 * attributes matching the capture pattern.
 */

#include <stddef.h>
#include <stdint.h>
#include <ch.h>

#define ZB_SECTION __attribute__((section(".text._ZN2ui16external_app8zigbee_rx10libc_shimEv")))
#define ZB_USED __attribute__((used))

/* ---------------- string ---------------- */

ZB_USED ZB_SECTION
void* memcpy(void* dst, const void* src, size_t n) {
    volatile uint8_t* d = (volatile uint8_t*)dst;
    const volatile uint8_t* s = (const volatile uint8_t*)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

ZB_USED ZB_SECTION
void* memset(void* dst, int c, size_t n) {
    volatile uint8_t* d = (volatile uint8_t*)dst;
    while (n--) {
        *d++ = (uint8_t)c;
    }
    return dst;
}

ZB_USED ZB_SECTION
void* memmove(void* dst, const void* src, size_t n) {
    volatile uint8_t* d = (volatile uint8_t*)dst;
    const volatile uint8_t* s = (const volatile uint8_t*)src;
    if (d < s) {
        while (n--) {
            *d++ = *s++;
        }
    } else {
        d += n;
        s += n;
        while (n--) {
            *--d = *--s;
        }
    }
    return dst;
}

ZB_USED ZB_SECTION
size_t strlen(const char* s) {
    const char* p = s;
    while (*p) {
        ++p;
    }
    return (size_t)(p - s);
}

ZB_USED ZB_SECTION
int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

ZB_USED ZB_SECTION
int strncmp(const char* a, const char* b, size_t n) {
    while (n && *a && *a == *b) {
        --n;
        ++a;
        ++b;
    }
    return n ? ((int)(uint8_t)*a - (int)(uint8_t)*b) : 0;
}

ZB_USED ZB_SECTION
char* strcpy(char* dst, const char* src) {
    char* d = dst;
    while ((*d++ = *src++)) {
    }
    return dst;
}

ZB_USED ZB_SECTION
char* strncpy(char* dst, const char* src, size_t n) {
    char* d = dst;
    while (n && *src) {
        *d++ = *src++;
        --n;
    }
    while (n--) {
        *d++ = 0;
    }
    return dst;
}

/* ---------------- division helpers (libgcc) ---------------- */

ZB_USED ZB_SECTION
uint32_t __aeabi_uidiv(uint32_t num, uint32_t den) {
    uint32_t q = 0;
    if (den == 0) {
        return 0;
    }
    while (num >= den) {
        uint32_t bit = 1;
        uint32_t shifted = den;
        while (num >= (shifted << 1) && (shifted << 1) >= shifted) {
            shifted <<= 1;
            bit <<= 1;
        }
        num -= shifted;
        q += bit;
    }
    return q;
}

/* AAPCS two-result routine: quotient in r0, remainder in r1 = u64 return. */
ZB_USED ZB_SECTION
uint64_t __aeabi_uidivmod(uint32_t num, uint32_t den) {
    uint32_t r = num;
    uint32_t q = 0;
    if (den == 0) {
        return 0;
    }
    while (r >= den) {
        uint32_t bit = 1;
        uint32_t shifted = den;
        while (r >= (shifted << 1) && (shifted << 1) >= shifted) {
            shifted <<= 1;
            bit <<= 1;
        }
        r -= shifted;
        q += bit;
    }
    return (uint64_t)q | ((uint64_t)r << 32);
}

ZB_USED ZB_SECTION
int32_t __aeabi_idiv(int32_t num, int32_t den) {
    if (den == 0) {
        return 0;
    }
    const bool neg = (num < 0) != (den < 0);
    uint32_t un = (num < 0) ? (uint32_t)(-num) : (uint32_t)num;
    uint32_t ud = (den < 0) ? (uint32_t)(-den) : (uint32_t)den;
    uint32_t q = __aeabi_uidiv(un, ud);
    return neg ? -(int32_t)q : (int32_t)q;
}

ZB_USED ZB_SECTION
uint64_t __aeabi_idivmod(int32_t num, int32_t den) {
    if (den == 0) {
        return (uint64_t)(uint32_t)num;
    }
    const bool neg = (num < 0) != (den < 0);
    uint32_t un = (num < 0) ? (uint32_t)(-num) : (uint32_t)num;
    uint32_t ud = (den < 0) ? (uint32_t)(-den) : (uint32_t)den;
    uint32_t q = __aeabi_uidiv(un, ud);
    uint32_t rem = un - q * ud;
    const int32_t sq = neg ? -(int32_t)q : (int32_t)q;
    const int32_t sr = (num < 0) ? -(int32_t)rem : (int32_t)rem;
    return (uint64_t)(uint32_t)sq | ((uint64_t)(uint32_t)sr << 32);
}

/* ---------------- newlib reentrancy (Debian newlib pulls these) ---------------- */

ZB_USED ZB_SECTION
void* _sbrk_r(void* reent, int incr) {
    (void)reent;
    (void)incr;
    return (void*)0; /* this image must not use the C heap */
}

ZB_USED ZB_SECTION
void _exit(int code) {
    (void)code;
    while (1) {
    }
}
