// SPDX-License-Identifier: MIT
#include <stdint.h>
#include <string.h>

void *memset(void *dest, int value, size_t n)
{
    uint8_t *d = dest;
    while (n--) *d++ = (uint8_t)value;
    return dest;
}

void *memcpy(void *dest, const void *source, size_t n)
{
    uint8_t *d = dest;
    const uint8_t *s = source;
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
