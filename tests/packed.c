// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <lz4.h>
#include <zlib.h>

// Exercise the same input and output accounting with host zlib.
struct libdeflate_decompressor { unsigned calls; };
#define LIBDEFLATE_SUCCESS Z_OK
static int libdeflate_zlib_decompress_ex(struct libdeflate_decompressor *d, const uint8_t *src,
        size_t len, uint8_t *out, size_t cap, size_t *used, size_t *written)
{
    unsigned long n=len, m=cap;
    d->calls++;
    int result=uncompress2(out,&m,src,&n);
    *used=n;
    *written=m;
    return result;
}

// Exercise the onboard bounds checks with the host liblz4 raw decoder.
static size_t lz4raw_decode_buffer(uint8_t *dst, size_t capacity,
                                   const uint8_t *src, size_t size, void *work)
{
    assert(!work);
    int n=LZ4_decompress_safe((const char *)src,(char *)dst,(int)size,(int)capacity);
    return n>0 ? (size_t)n : 0;
}

#include "../drivers/coral_packed.h"

static void test_group(void)
{
    struct coral_group_cache cache={0};
    uint8_t data[65538], original[65536], out[CORAL_PAGE];
    uint32_t entries[CORAL_GROUP];
    uint32_t entry=CORAL_SHARED|1;
    for (unsigned i=0; i<CORAL_GROUP; i++) {
        entries[i]=entry;
        memset(original+i*CORAL_PAGE,(int)(43+i),CORAL_PAGE);
    }
    int n=LZ4_compress_default((const char *)original,(char *)data+2,sizeof(original),65535);
    assert(n>2 && n<65536);
    data[0]=(uint8_t)n;
    data[1]=(uint8_t)(n>>8);
    const uint8_t *table=(const uint8_t *)entries;
    for (unsigned i=0; i<CORAL_GROUP; i++) {
        assert(coral_group_read(&cache,table,16,data,n+2,entry,i,0,out,CORAL_PAGE));
        assert(!memcmp(out,original+i*CORAL_PAGE,CORAL_PAGE));
        assert(coral_group_read(&cache,table,16,data,n+2,entry,i,4000,out,96));
        assert(!memcmp(out,original+i*CORAL_PAGE+4000,96));
    }
    assert(!coral_group_read(&cache,table,16,data,n+2,entry,16,0,out,1));
    assert(!coral_group_read(&cache,table,16,data,n+2,entry,0,4095,out,2));
    assert(!coral_group_read(&cache,table,16,data,n+2,entry,0,0,out,0));
    cache.offset=0;
    assert(!coral_group_read(&cache,table,15,data,n+2,entry,0,0,out,1));
    assert(!coral_group_read(&cache,table,16,data,n+2,CORAL_SHARED,0,0,out,1));
    assert(!coral_group_read(&cache,table,16,data,n+2,UINT32_MAX,0,0,out,1));
    for (int len=0; len<n+2; len++)
        assert(!coral_group_read(&cache,table,16,data,len,entry,0,0,out,1));
    entries[15]=0;
    assert(!coral_group_read(&cache,table,16,data,n+2,entry,0,0,out,1));
    entries[15]=entry;
    data[0]=1;
    data[1]=0;
    assert(!coral_group_read(&cache,table,16,data,n+2,entry,0,0,out,1));
    assert(cache.offset==0);
    struct libdeflate_decompressor decoder={0};
    cache.zlib=&decoder;
    unsigned long len=65535;
    assert(compress2(data+2,&len,original,sizeof(original),5)==Z_OK && len<65535);
    data[0]=(uint8_t)len;
    data[1]=(uint8_t)(len>>8);
    for (unsigned i=0;i<CORAL_GROUP;i++) {
        assert(coral_group_read(&cache,table,16,data,len+2,entry,i,9,out,3072));
        assert(!memcmp(out,original+i*CORAL_PAGE+9,3072));
    }
    assert(decoder.calls==1);
    cache.offset=0;
    data[len+1]^=1;
    assert(!coral_group_read(&cache,table,16,data,len+2,entry,0,0,out,1));
    data[len+1]^=1;
    data[0]=(uint8_t)(len+1);
    data[1]=(uint8_t)((len+1)>>8);
    data[len+2]=0;
    assert(!coral_group_read(&cache,table,16,data,len+3,entry,0,0,out,1));
    assert(cache.offset==0);
}

int main(void)
{
    test_group();
    uint8_t data[CORAL_PAGE+3]={0}, out[CORAL_PAGE], raw[CORAL_PAGE];
    memset(raw,0x3a,sizeof(raw));
    int n=LZ4_compress_default((const char *)raw,(char *)data+3,CORAL_PAGE,CORAL_PAGE-1);
    assert(n>0 && (unsigned)n<CORAL_PAGE);
    data[1]=(uint8_t)n;
    data[2]=(uint8_t)(n>>8);
    assert(coral_unpack(data,n+3,2,out));
    assert(!memcmp(out,raw,sizeof(raw)));
    for (unsigned len=0; len<(unsigned)n+3; len++) assert(!coral_unpack(data,len,2,out));
    assert(!coral_unpack(data,sizeof(data),0,out));
    assert(!coral_unpack(data,sizeof(data),UINT32_MAX,out));
    assert(!coral_unpack(data,sizeof(data),sizeof(data),out));
    data[1]=data[2]=0;
    assert(!coral_unpack(data,sizeof(data),2,out));
    data[1]=data[2]=255;
    assert(!coral_unpack(data,sizeof(data),2,out));
    data[1]=0;
    data[2]=16;
    memcpy(data+3,raw,sizeof(raw));
    assert(!coral_unpack(data,sizeof(data)-1,2,out));
    assert(coral_unpack(data,sizeof(data),2,out));
    assert(!memcmp(out,raw,sizeof(raw)));
    return 0;
}
