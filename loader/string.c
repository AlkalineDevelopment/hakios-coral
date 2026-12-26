// SPDX-License-Identifier: MIT
#include <stdint.h>
#include <string.h>

// Entry from ABL has no stage-1 translation or data cache. Never issue a
// wide access on an unaligned address. The payload entries start on 8-byte
// boundaries, as do the large Mach-O segments and APFS target.
typedef uint64_t word __attribute__((may_alias));

void *memset(void *dest, int value, size_t n)
{
    uint8_t *d = dest;
    if (n >= 32) {
        while ((uintptr_t)d & 7) { *d++=(uint8_t)value; --n; }
        const word w=UINT64_C(0x0101010101010101)*(uint8_t)value;
        while (n >= 32) {
            word *to=(word *)d;
            to[0]=w; to[1]=w; to[2]=w; to[3]=w;
            d+=32;
            n-=32;
        }
    }
    while (n--) *d++ = (uint8_t)value;
    return dest;
}

void *memcpy(void *dest, const void *source, size_t n)
{
    uint8_t *d = dest;
    const uint8_t *s = source;
    if (n >= 32 && !(((uintptr_t)d ^ (uintptr_t)s) & 7)) {
        while ((uintptr_t)d & 7) { *d++=*s++; --n; }
        while (n >= 32) {
            const word *from=(const word *)s;
            word *to=(word *)d;
            word a=from[0], b=from[1], c=from[2], e=from[3];
            to[0]=a; to[1]=b; to[2]=c; to[3]=e;
            d+=32;
            s+=32;
            n-=32;
        }
    }
    while (n--) *d++ = *s++;
    return dest;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *p = a, *q = b;
    while (n--) {
        int cmp = (int)*p++ - (int)*q++;
        if (cmp) return cmp;
    }
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const uint8_t *p = s;
    for (size_t i = 0; i < n; ++i) if (p[i] == (uint8_t)c) return (void *)(p+i);
    return NULL;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}

size_t strnlen(const char *s, size_t limit)
{
    const char *end = memchr(s, 0, limit);
    return end ? (size_t)(end-s) : limit;
}

char *strrchr(const char *s, int c)
{
    const char *found = NULL;
    do {
        if (*s == (char)c) found = s;
    } while (*s++);
    return (char *)found;
}
