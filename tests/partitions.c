// SPDX-License-Identifier: MIT
#include "../loader/gpt.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// Consume only synthetic data via stdin. Deliberately unalign both buffers.
int main(void)
{
    _Alignas(16) uint8_t bytes[1+GPT_BLOCK*(GPT_PAGES+1)];
    const uint8_t *block=bytes+1, *table=block+GPT_BLOCK;
    uint32_t args[2];
    struct gpt_header h;
    struct match_result m;
    assert(!primary(NULL, 33554431, &h));
    assert(!partitions(NULL,0,&h,&m));
    while (fread(args, sizeof(args), 1, stdin)==1) {
        assert(fread(bytes+1,sizeof(bytes)-1,1,stdin)==1);
        assert(args[1]<=GPT_BLOCK*GPT_PAGES);
        memset(&m, 0, sizeof(m));
        bool valid=primary(block,args[0],&h);
        bool entries=valid && partitions(table,args[1],&h,&m);
        printf("%d %d %u %u %u %u %u %u\n", valid,entries,m.used,m.matched,
               m.mismatched,m.boot_blocks,m.super_blocks,m.data_blocks);
    }
    assert(feof(stdin));
    return 0;
}
