// SPDX-License-Identifier: MIT
#include "../loader/request.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct trd desc;
static struct ucd packet;
static const uintptr_t command = 0x80080400, data = 0x80081000;
static unsigned checked;

static void corrupt(uint8_t *p, size_t n, unsigned step)
{
    for (size_t i = 0; i < n; ++i) {
        for (unsigned bit = 1; bit <= 128; bit <<= 1) {
            p[i] ^= bit;
            assert(!permitted(&desc, &packet, step, command, data));
            p[i] ^= bit;
            ++checked;
        }
    }
}

static void requests(unsigned step)
{
    memset(&packet, 0xee, sizeof(packet));
    memset(&desc, 0xdd, sizeof(desc));
    assert(prepare_request(&desc, &packet, step, command, data));
    assert(permitted(&desc, &packet, step, command, data));
    // Check independently that only non-writing CDBs are present.
    const uint8_t *p = packet.command;
    assert(p[2] == 0 && p[3] == step+1);
    assert(p[16] == (step == 0 ? 0 : step == 1 ? 0x25 : 0x28));
    if (step >= 2) {
#if defined(CORAL_UFS_DRIVER) && CORAL_UFS_DRIVER
        uint32_t lba=(uint32_t)p[18]<<24 | (uint32_t)p[19]<<16 | (uint32_t)p[20]<<8 | p[21];
        assert(lba==(step<4 ? step-1 : 0x01dc37ffu-(step-4)) && !p[23] && p[24]==1);
#else
        assert(p[18] == 0 && p[19] == 0 && p[20] == 0 && p[21] == step-1);
        assert(p[21] >= 1 && p[21] <= 5 && p[23] == 0 && p[24] == 1);
#endif
    }
    for (unsigned s=0; s<=LAST_STEP+1; ++s)
        assert(permitted(&desc,&packet,s,command,data) == (s == step));
    corrupt((uint8_t *)&desc, sizeof(desc), step);
    corrupt(packet.command, sizeof(packet.command), step);
    corrupt((uint8_t *)&packet + offsetof(struct ucd,data_lo), 16, step);
    assert(permitted(&desc,&packet,step,command,data));
    assert(!permitted(&desc,&packet,step,command+128,data));
    if (step) assert(!permitted(&desc,&packet,step,command,data+4096));
}

static void bad_address(uintptr_t cmd, uintptr_t buf)
{
    for (unsigned s=0; s<=LAST_STEP; ++s) {
        assert(prepare_request(&desc,&packet,s,command,data));
        assert(!permitted(&desc,&packet,s,cmd,buf));
        assert(!prepare_request(&desc,&packet,s,cmd,buf));
    }
}

static void replies(void)
{
    uint8_t *p=packet.response;
    memset(&desc,0,sizeof(desc));
    memset(&packet,0,sizeof(packet));
    p[0]=0x21;
    p[3]=1;
    assert(!completion(&desc,&packet,0));
    assert(completion(&desc,&packet,1)==15);
    for (unsigned i=0; i<16; ++i) {
        if (i > 3 && i < 10 && i != 6 && i != 7) continue;
        p[i]^=0x40;
        assert(completion(&desc,&packet,0));
        p[i]^=0x40;
    }
    desc.status=15;
    assert(completion(&desc,&packet,0)==0x10f);
    desc.status=0;
    p[6]=1;
    assert(completion(&desc,&packet,0)==15);
    p[7]=2;
    assert(completion(&desc,&packet,0)==0x202);
    p[11]=20; p[33]=18; p[34]=0x70; p[36]=6;
    assert(completion(&desc,&packet,0)==UNIT_ATTENTION);
    p[34]=0x72; p[36]=0; p[35]=6;
    assert(completion(&desc,&packet,0)==UNIT_ATTENTION);
    p[33]=19;
    assert(completion(&desc,&packet,0)==0x202);
    p[33]=18; p[3]=3;
    assert(completion(&desc,&packet,2)==0x202);
}

int main(void)
{

    for (unsigned step=0; step<=LAST_STEP; ++step) requests(step);
    assert(!prepare_request(&desc,&packet,LAST_STEP+1,command,data));
    assert(!prepare_request(&desc,&packet,UINT32_MAX,command,data));
    bad_address(0,data);
    bad_address(command,0);
    bad_address(command+1,data);
    bad_address(command,data+4);
    bad_address(data-1024,data);
    bad_address(data+128,data);
    bad_address(0xffffff80,data);
    bad_address(command,0xfffff000);
    bad_address(UINTPTR_MAX-127,data);
    bad_address(command,UINTPTR_MAX-4095);
    replies();
    printf("PASS %u UFS requests, %u bit mutations, DMA addresses, response checks\n",LAST_STEP+1,checked);
    return 0;
}
