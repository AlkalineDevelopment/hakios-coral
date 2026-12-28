// SPDX-License-Identifier: MIT
// Host-only controller model. Reject anything other than readiness,
// capacity, primary header and the first table block in this order.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_ufs_io.h"

enum fault { NONE, ATTENTION, CAPACITY, BAD_SIZE, HEADER, TABLE, UPIU, SHORT,
    STUCK, OVERRUN, LOST, STALE, RESTORE, MIRROR, COPY, CORRUPT };
static enum fault fail;
static uint32_t regs[64], writes, calls, stops, starts, lists;
static _Alignas(16384) uint32_t arena[4096];
static uint8_t image[8192], secondary[4096];
static unsigned gap;
static uint64_t timebase;
static struct coral_port port;
#define ORIGINAL 0x9a004000u
#define WORK 0x80094000u
#define R(x) regs[(x)/4]

static void coral_fence(void)
{
    if (fail==CORRUPT && arena[0]==0x15000000) arena[256+4]=0x2a;
}
static uint64_t coral_ticks(void) { return timebase+=9600000; }
static uint32_t coral_reg(struct coral_port *p,unsigned off)
{
    assert(p==&port && off%4==0 && off<sizeof(regs));
    return R(off);
}
static void coral_run_queue(struct coral_port *p,uint32_t run)
{
    assert(p==&port && !R(HC_DB) && !R(HC_TM_DB) && run==1-R(HC_RUN));
    writes++;
    if (run) ++starts; else ++stops;
    R(HC_RUN)=run;
}
static void coral_queue_address(struct coral_port *p,uint32_t addr)
{
    assert(p==&port && !R(HC_RUN) && !R(HC_DB) && !R(HC_TM_DB));
    assert(addr==(lists%2 ? ORIGINAL : WORK));
    writes++;
    lists++;
    if (fail!=RESTORE || addr!=ORIGINAL) R(HC_LIST)=addr;
}
static void coral_ring_slot_zero(struct coral_port *p)
{
    assert(p==&port && R(HC_LIST)==WORK && R(HC_RUN)==1 && !R(HC_DB));
    struct trd tr;
    struct ucd uc;
    coral_dma_in(&tr,p->dma,sizeof(tr));
    coral_dma_in(&uc,p->dma+256,sizeof(uc));
    unsigned step=(unsigned)uc.command[3]-1;
    assert(step<=8 && permitted(&tr,&uc,step,WORK+1024,WORK+4096));
    unsigned phase=fail==ATTENTION && calls==0 ? 0 : (calls-(fail==ATTENTION))%6;
    assert(step==(phase==5 ? 4+gap : phase));
    assert(!uc.command[2] && uc.command[16]==(step==0 ? 0 : step==1 ? 0x25 : 0x28));
    for (unsigned i=8;i<256;i++) assert(!arena[i]);
    ++calls;
    writes++;
    if (fail==STUCK) { R(HC_DB)=1; return; }
    if (fail==LOST) R(HC_LIST)=0;
    if (fail==STALE) R(HC_TM_DB)=1;
    if (fail==OVERRUN) arena[2048]^=1;
    tr.status=0;
    uint8_t *r=uc.response;
    r[0]=0x21;
    r[3]=uc.command[3];
    if (fail==ATTENTION && calls==1) {
        r[7]=2; r[11]=5; r[33]=3; r[34]=0x70; r[36]=6;
    }
    if (step==1) {
        uint8_t bytes[]={0x01,0xdc,0x37,0xff,0,0,16,0};
        if (fail==CAPACITY) bytes[3]=0;
        if (fail==BAD_SIZE) bytes[6]=4;
        coral_dma_out(arena+1024,bytes,sizeof(bytes));
    } else if (step>=4) {
        coral_dma_out(arena+1024,step==4 ? secondary : image+4096,4096);
        if ((fail==MIRROR && step==4) || (fail==COPY && step!=4)) arena[1024]^=1;
    } else if (step>=2) {
        coral_dma_out(arena+1024,image+4096*(step-2),4096);
        if ((fail==HEADER && step==2) || (fail==TABLE && step==3)) arena[1024]^=1;
        if (fail==UPIU) ++r[3];
        if (fail==SHORT) r[1]=0x20;
    }
    coral_dma_out(arena,&tr,sizeof(tr));
    coral_dma_out(arena+256,&uc,sizeof(uc));
}
static void reset(enum fault fault)
{
    fail=fault;
    writes=calls=stops=starts=lists=0;
    memset(regs,0,sizeof(regs));
    memset(arena,0,sizeof(arena));
    port=(struct coral_port){.physical=WORK,.dma=arena,.regs=regs};
    R(HC_CAP)=0x1587031f;
    R(HC_VER)=0x300;
    R(HC_HCE)=1;
    R(HC_HCS)=0x10f;
    R(HC_LIST)=ORIGINAL;
    R(HC_RUN)=1;
}
int main(void)
{
    assert(fread(image,1,sizeof(image),stdin)==sizeof(image));
    assert(fread(secondary,1,sizeof(secondary),stdin)==sizeof(secondary));
    gap=CORAL_UFS_LAST-(secondary[72] | (uint32_t)secondary[73]<<8 |
        (uint32_t)secondary[74]<<16 | (uint32_t)secondary[75]<<24);
    if (gap<1 || gap>4 || secondary[56]!=image[56]) {
        reset(NONE);
        assert(!coral_ufs_read(&port) && port.report.result==23 && calls==5);
        assert(port.report.restored==1);
        return 0;
    }
    for (int f=NONE;f<=ATTENTION;f++) {
        reset(f);
        for (unsigned i=1;i<=3;i++) {
            assert(coral_ufs_read(&port));
            assert(!memcmp(port.pair,image,sizeof(image)));
            assert(port.report.rounds==i && port.report.restored==i);
            assert(port.report.mirrors==i && port.report.backup_gap==gap && port.report.blank16);
            assert(calls==6*i+(f==ATTENTION) && port.report.commands==calls);
            assert(R(HC_LIST)==ORIGINAL && starts==2*i && stops==starts && lists==starts);
            for (unsigned j=0;j<4096;++j) assert(!arena[j]);
        }
        unsigned total=writes;
        assert(!coral_ufs_read(&port) && writes==total);
    }
    unsigned bad[][2]={{HC_CAP,0},{HC_VER,0x400},{HC_HCE,0},{HC_HCS,0},{HC_LIST_HI,1},
        {HC_RUN,0},{HC_DB,1},{HC_TM_RUN,1},{HC_TM_DB,1},{HC_LIST,0},{HC_LIST,WORK},
        {HC_LIST,WORK+0x400},{HC_LIST,ORIGINAL+1}};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        reset(NONE);
        R(bad[i][0])=bad[i][1];
        assert(!coral_ufs_read(&port) && !writes);
    }
    for (int f=CAPACITY;f<=CORRUPT;f++) {
        reset(f);
        assert(!coral_ufs_read(&port) && port.report.result && !port.report.rounds);
        unsigned total=writes;
        if (f==STUCK || f==STALE || f==LOST) assert(lists==1 && !port.report.restored);
        else if (f==RESTORE) assert(!port.report.restored);
        else assert(lists==2 && port.report.restored && R(HC_LIST)==ORIGINAL);
        if (f==CORRUPT) assert(calls==1 && port.report.result==12);
        assert(!coral_ufs_read(&port) && writes==total);
    }
    puts("PASS UFS repeated read, idle checks, transfer validation, timeout quarantine and restoration");
}
