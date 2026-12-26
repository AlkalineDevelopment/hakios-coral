// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Keep host libc (and sanitizer internals) separate from the loader.
#define memcpy loader_copy
#define memset loader_fill
#define memcmp loader_compare
#define memchr loader_find
#define strnlen loader_nlength
#define strlen loader_length
#define strrchr loader_last
#include "../loader/string.c"
#undef memcpy
#undef memset
#undef memcmp

static void check(size_t n, unsigned skip, unsigned pad)
{
    unsigned char *src=malloc(skip+n+1);
    unsigned char *dst=malloc(pad+n+1);
    unsigned char *ref=malloc(pad+n+1);
    assert(src && dst && ref);
    for (size_t k=0;k<=skip+n;k++) src[k]=(unsigned char)(11+37*k);
    memset(dst,17,pad+n+1);
    memset(ref,17,pad+n+1);
    memcpy(ref+pad,src+skip,n);
    assert(loader_copy(dst+pad,src+skip,n)==dst+pad);
    assert(!memcmp(ref,dst,pad+n+1));
    for (int b=-1; b<=259; b+=65) {
        memset(ref+pad,b,n);
        assert(loader_fill(dst+pad,b,n)==dst+pad);
        assert(!memcmp(ref,dst,pad+n+1));
    }
    free(src);
    free(dst);
    free(ref);
}

int main(void)
{
    for (unsigned from=0;from<16;++from) {
        for (unsigned to=0;to<16;++to) {
            for (unsigned n=0;n<129;++n) check(n,from,to);
            check(4096+from,to,from);
        }
    }
    check(4u<<20,8,0);
    check(21u<<20,0,0);
    puts("PASS loader memory operations: 33282 sizes/offsets, tails and large spans");
}
