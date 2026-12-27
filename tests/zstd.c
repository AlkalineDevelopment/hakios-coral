// SPDX-License-Identifier: MIT
// Build against the same standalone decoder as the timed phone kernel.
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <string.h>
#include "../drivers/coral_zstd.h"

int main(void)
{
    // libzstd, level 19, one checksummed frame of 65536 copies of 0x35.
    uint8_t record[] = {0x28,0xb5,0x2f,0xfd,0x64,0,0xff,0x4d,0,0,8,0x35,
                        1,0,0xfc,0x7f,0x1d,8,1,0xee,0x9f,0xc6,0xff,0};
    size_t n=sizeof(record)-1;
    static uint8_t out[65536];
    assert(!coral_zstd_read(record,n,out,sizeof(out)));
    assert(coral_zstd_ready());
    assert(coral_zstd_read(record,n,out,sizeof(out)));
    for (size_t i=0; i<sizeof(out); ++i) assert(out[i]==0x35);
    for (size_t i=0; i<n; ++i) assert(!coral_zstd_read(record,i,out,sizeof(out)));
    assert(!coral_zstd_read(record,n+1,out,sizeof(out)));
    assert(!coral_zstd_read(record,n,out,sizeof(out)-1));
    for (unsigned bit=0; bit<6; ++bit) {
        record[4]^=1u<<bit;
        assert(!coral_zstd_read(record,n,out,sizeof(out)));
        record[4]^=1u<<bit;
    }
    record[n-1]^=1;
    assert(!coral_zstd_read(record,n,out,sizeof(out)));
    record[n-1]^=1;
    assert(coral_zstd_read(record,n,out,sizeof(out)));
    return 0;
}
