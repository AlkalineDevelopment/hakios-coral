// SPDX-License-Identifier: MIT
// The private build supplies Meta's unmodified standalone decoder under
// the BSD license. No dynamic allocation or external dictionary is used.
#pragma once
#define ZSTD_DEPS_MALLOC
#define ZSTD_malloc(n) ((void) (n), (void *)0)
#define ZSTD_calloc(n,s) ((void) (n), (void) (s), (void *)0)
#define ZSTD_free(p) ((void) (p))
#define XXH_NO_STDLIB
#define XXH_VECTOR 0
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-prototypes"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#include "coral_zstd_src.h"
#pragma clang diagnostic pop

// All four group slots share the existing packed-disk lock.
static uint64_t coral_zstd_storage[16384];
static ZSTD_DCtx *coral_zstd_decoder;

static bool coral_zstd_ready(void)
{
    if (ZSTD_estimateDCtxSize()>sizeof(coral_zstd_storage)) return false;
    coral_zstd_decoder=ZSTD_initStaticDCtx(coral_zstd_storage,sizeof(coral_zstd_storage));
    return coral_zstd_decoder!=NULL;
}

static bool coral_zstd_read(const uint8_t *source,size_t n,uint8_t *dest,size_t bytes)
{
    ZSTD_frameHeader h;
    // Single segment, checksum present, no reserved flags or dictionary field.
    if (!coral_zstd_decoder || bytes!=65536 || n<5 || n>=bytes || (source[4]&0x3f)!=0x24 ||
        ZSTD_getFrameHeader(&h,source,n)!=0 || h.frameType!=ZSTD_frame ||
        h.frameContentSize!=bytes || h.windowSize>bytes || h.dictID || !h.checksumFlag ||
        ZSTD_findFrameCompressedSize(source,n)!=n) return false;
    return ZSTD_decompressDCtx(coral_zstd_decoder,dest,bytes,source,n)==bytes;
}
