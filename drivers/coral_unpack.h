// SPDX-License-Identifier: APSL-2.0
// The phone's own firmware inside the kernel, packed by tools/firmware_pack.py.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct coral_packed_file { const char *name; uint32_t at,packed,bytes,sum; };
extern size_t lz4raw_decode_buffer(uint8_t *to,size_t room,const uint8_t *from,size_t bytes,void *work);   // osfmk/vm/lz4.c

// One file into room for f->bytes. False if they are not the bytes that were packed.
static inline int coral_unpack_file(const struct coral_packed_file *f,const uint8_t *image,uint8_t *to)
{
    uint32_t sum=0;
    if (!f->bytes || lz4raw_decode_buffer(to,f->bytes,image+f->at,f->packed,NULL)!=f->bytes) return 0;
    for (uint32_t i=0;i<f->bytes;i++) sum=sum*31+to[i];
    return sum==f->sum;
}
