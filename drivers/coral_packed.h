// SPDX-License-Identifier: MIT
// Read a record only after the caller has checked the complete payload extent.
// A zero index denotes an omitted block. On disk each present entry is a
// one-based byte offset to a little-endian length and a 4 KiB page, raw or LZ4.
#pragma once
#define CORAL_PACKED_MAGIC "CORALSPARSE2\0\0\0"
#define CORAL_GROUP_MAGIC "CORALSPARSE3\0\0\0"
#define CORAL_DEFLATE_MAGIC "CORALSPARSE4\0\0\0"
#define CORAL_ZSTD_MAGIC "CORALSPARSE5\0\0\0"
#define CORAL_PAGE 4096u
#define CORAL_GROUP 16u
#define CORAL_SHARED 0x80000000u

static inline bool coral_unpack(const uint8_t *data, uint64_t size, uint32_t entry, uint8_t *page)
{
    if (!entry || entry>size || size-entry<1) return false;
    const uint8_t *record=data+(entry-1u);
    uint32_t n=(uint32_t)record[0] | ((uint32_t)record[1]<<8);
    if (n==0 || n>CORAL_PAGE || n>size-entry-1) return false;
    if (n==CORAL_PAGE) {
        memcpy(page,record+2,CORAL_PAGE);
        return true;
    }
    return lz4raw_decode_buffer(page,CORAL_PAGE,record+2,n,NULL)==CORAL_PAGE;
}

// V3 through V5 share a record only if all 16 consecutive page entries
// are present. Uncompressed and isolated pages use the original V2 layout.
// The caller serializes access and keeps the underlying disk immutable.
struct coral_group_cache {
    uint32_t offset;
    uint64_t first;
    // A V4 reader supplies a decompressor allocated at device registration.
    struct libdeflate_decompressor *zlib;
    bool zstd;
    uint8_t bytes[CORAL_GROUP * CORAL_PAGE];
};

static inline bool coral_group_read(struct coral_group_cache *cache,
    const uint8_t *table, uint64_t count, const uint8_t *data, uint64_t size,
    uint32_t entry, uint64_t block, uint32_t skew, uint8_t *out, size_t length)
{
    uint64_t first=block & ~(uint64_t)(CORAL_GROUP-1);
    uint32_t pos=entry & ~CORAL_SHARED;
    if (!(entry & CORAL_SHARED) || !pos || pos>size || size-pos<1 ||
        first>=count || count-first<CORAL_GROUP ||
        skew>=CORAL_PAGE || !length || length>CORAL_PAGE-skew) return false;
    if (cache->offset!=pos || cache->first!=first) {
        for (unsigned i=0; i<CORAL_GROUP; ++i) {
            uint32_t peer;
            memcpy(&peer,table+(first+i)*4,sizeof(peer));
            if (peer!=entry) return false;
        }
        const uint8_t *record=data+pos-1;
        uint32_t n=record[0] | ((uint32_t)record[1]<<8);
        if (!n || n>size-pos-1) return false;
        // A failed decoder may already have changed the destination.
        cache->offset=0;
        if (cache->zstd) {
#ifdef CORAL_ZSTD_READER
            if (cache->zlib || !coral_zstd_read(record+2,n,cache->bytes,sizeof(cache->bytes)))
                return false;
#else
            return false;
#endif
        } else if (cache->zlib) {
            size_t used=0, written=0;
            if (libdeflate_zlib_decompress_ex(cache->zlib,record+2,n,cache->bytes,
                    sizeof(cache->bytes),&used,&written)!=LIBDEFLATE_SUCCESS ||
                used!=n || written!=sizeof(cache->bytes)) return false;
        } else if (lz4raw_decode_buffer(cache->bytes,sizeof(cache->bytes),record+2,n,NULL)
                   !=sizeof(cache->bytes)) return false;
        cache->first=first;
        cache->offset=pos;
    }
    memcpy(out,cache->bytes+(block-first)*CORAL_PAGE+skew,length);
    return true;
}
