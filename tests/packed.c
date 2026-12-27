// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <lz4.h>

// Exercise the onboard bounds checks with the host liblz4 raw decoder.
static size_t lz4raw_decode_buffer(uint8_t *dst, size_t capacity,
                                   const uint8_t *src, size_t size, void *work)
{
    assert(!work);
    int n=LZ4_decompress_safe((const char *)src,(char *)dst,(int)size,(int)capacity);
    return n>0 ? (size_t)n : 0;
}

#include "../drivers/coral_packed.h"

int main(void)
{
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
