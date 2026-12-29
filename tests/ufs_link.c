// SPDX-License-Identifier: MIT
// UniPro model behind the UIC registers. Host attributes take effect only
// through a power mode change. Reject any store outside the UIC command
// block and the two acknowledged status bits.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_ufs_link.h"

#define ORIGINAL 0x93000000u
#define WORK 0x80094000u
#define SECOND 19200000ull
#define R(r) regs[(r)/4]
enum fault { GOOD,DESCHEDULED,REFUSE,SILENT,NOT_READY,DEAD,NO_EVENT,REJECTED,KEEP_LANES,
             GEAR_DROP,SERIES_DROP,MODE_DROP,LANE_LOST,LINK_LOST,BELL,STUCK_EVENT };
static enum fault fault;
static unsigned at,status,commands,sets,powers;   // fault on command number `at`
static uint32_t regs[64],host[0x2000],peer[0x2000],staged[2];
static _Alignas(16384) uint32_t dma[CORAL_POOL/4];
static uint32_t due;                              // events not yet visible
static unsigned polls;
static uint64_t ticks;
static struct coral_port port;

static void dsu_hash(const uint8_t *p,size_t n,uint8_t out[32]) { (void)p;(void)n;(void)out; }
static uint32_t coral_reg(struct coral_port *p,unsigned off)
{
    assert(p==&port && off<sizeof(regs) && !(off&3));
    if (off==HC_IS && fault==DEAD && commands>=at) return UINT32_MAX;
    if (off==HC_IS && due && fault!=DESCHEDULED && ++polls==3) { R(HC_IS)|=due; due=0; }
    return R(off);
}
static uint64_t coral_ticks(void)
{
    if (fault==DESCHEDULED && due) { R(HC_IS)|=due; due=0; ticks+=9*SECOND; }
    return ticks+=(fault==SILENT || fault==NO_EVENT || fault==NOT_READY) ? SECOND/8 : 100;
}
static void coral_fence(void) {}
static void coral_ring_slot_zero(struct coral_port *p) { (void)p; assert(0); }
static void coral_ring_reads(struct coral_port *p,uint32_t m) { (void)p;(void)m; assert(0); }
static void coral_run_queue(struct coral_port *p,uint32_t run) { assert(p==&port); R(HC_RUN)=run; }
static void coral_queue_address(struct coral_port *p,uint32_t a)
{
    assert(p==&port && (a==WORK || a==ORIGINAL) && !R(HC_RUN));
    R(HC_LIST)=a;
}

static void power_change(void)
{
    ++powers;
    if (fault==NO_EVENT) return;
    due|=1u<<4;
    if (fault==LINK_LOST) due|=1u<<7;
    if (fault==BELL) R(HC_DB)=2;
    R(HC_HCS)=(R(HC_HCS)&~0x700u)|(fault==REJECTED ? status : 1u)<<8;
    if (fault==REJECTED || fault==KEEP_LANES) return;
    host[0x1560]=staged[0];
    host[0x1580]=fault==LANE_LOST ? 1 : staged[1];
    if (fault==GEAR_DROP) host[0x1583]=1;
    if (fault==SERIES_DROP) host[0x156a]=1;
    if (fault==MODE_DROP) host[0x1571]=0x55;
}

static void coral_link_store(struct coral_port *p,unsigned off,uint32_t value)
{
    assert(p==&port && R(HC_LIST)==WORK && R(HC_RUN)==1 && !R(HC_DB) && !R(HC_TM_DB));
    if (off==0x20) {
        assert(value==1u<<4 || value==1u<<10);
        if (fault!=STUCK_EVENT || commands<at) R(HC_IS)&=~value;
        return;
    }
    assert(off>=0x90 && off<=0x9c);
    R(off)=value;
    if (off!=0x90) return;
    assert((R(HC_HCS)&15)==15 && !(R(HC_IS)&(1u<<10)) && !due && !(R(0x94)&65535) && !R(0x98));
    unsigned n=++commands,attr=R(0x94)>>16;
    polls=0;
    if (n==at && fault==SILENT) return;
    due=1u<<10;
    if (n==at && fault==NOT_READY) R(HC_HCS)&=~8u;
    if (n==at && fault==REFUSE) { R(0x98)=3; return; }
    if (value==1) R(0x9c)=host[attr];
    else if (value==3) R(0x9c)=peer[attr];
    else {
        assert(value==2);
        ++sets;
        if (attr==0x1560 || attr==0x1580) {
            assert(R(0x9c)==2);
            staged[attr==0x1580]=2;
        } else {
            assert(attr==0x1571 && R(0x9c)==host[0x1571] && staged[0]==2 && staged[1]==2);
            assert(!(R(HC_IS)&(1u<<4)));
            power_change();
        }
    }
}

static void reset(enum fault f,unsigned n)
{
    memset(regs,0,sizeof(regs));
    memset(host,0,sizeof(host));
    memset(peer,0,sizeof(peer));
    memset(&port,0,sizeof(port));
    port.dma=dma; port.regs=regs; port.physical=WORK;
    R(HC_HCE)=R(HC_RUN)=1; R(HC_HCS)=0x10f; R(HC_LIST)=ORIGINAL;
    R(HC_CAP)=0x1587031f; R(HC_VER)=0x300;
    R(HC_IS)=1u<<4|1u<<10|1u;      // stale completions from the bootloader
    // HS-G3, series B, fast both ways, one of two lanes. As read on relish.
    host[0x1560]=host[0x1580]=1;
    host[0x1561]=host[0x1581]=peer[0x1561]=peer[0x1581]=2;
    host[0x1568]=host[0x1583]=3;
    host[0x156a]=2;
    host[0x1571]=0x11;
    staged[0]=staged[1]=0;
    fault=f; at=n;
    due=commands=sets=powers=polls=0;
    ticks=0;
    uint32_t saved=0;
    assert(coral_acquire(&port,&saved) && saved==ORIGINAL);
}

// Finish as dsu_prepare_disk does. Return whether the queue was handed back.
static bool finish(unsigned rc)
{
    port.report.result=rc;
    bool ok=coral_release(&port,ORIGINAL);
    assert(ok==!rc);
    if (rc) {
        uint32_t saved;
        assert(!coral_acquire(&port,&saved));
        assert(R(HC_LIST)==WORK && R(HC_RUN)==1);
    } else assert(R(HC_LIST)==ORIGINAL);
    return ok;
}

static unsigned lanes(uint32_t link) { return (link&7)*10+((link>>3)&7); }
static void unchanged(unsigned note)
{
    assert(!coral_link_setup(&port,true) && !sets && !powers);
    assert(port.report.link_note==note && port.report.link==port.report.link_was);
    assert(finish(0));
}
static void lost(unsigned want)
{
    unsigned rc=coral_link_setup(&port,true);
    if (rc!=want) fprintf(stderr,"fault %d at %u: %u, not %u\n",fault,at,rc,want);
    assert(rc==want && coral_quarantined(rc));
    unsigned n=commands;
    fault=GOOD;
    (void)finish(rc);
    assert(n==commands);
}

int main(void)
{
    (void)dsu_geometry; (void)dsu_parse_table; (void)coral_ufs_read; (void)coral_queue_read;
    (void)coral_batch_data;
    // Success, also when the thread loses its CPU inside every wait.
    unsigned reads=0;
    for (unsigned f=GOOD;f<=DESCHEDULED;f++) {
        reset(f,0);
        assert(!coral_link_setup(&port,true) && sets==3 && powers==1);
        assert(lanes(port.report.link_was)==11 && lanes(port.report.link)==22);
        assert(((port.report.link>>18)&7)==3 && ((port.report.link>>21)&7)==3);
        assert(((port.report.link>>24)&3)==2 && (port.report.link>>26)==9);
        assert(!port.report.link_note && port.report.link_us<=9500000);
        // The latched event of another owner stays latched.
        assert((R(HC_IS)&1) && !(R(HC_IS)&(1u<<4|1u<<10)));
        reads=(commands-3)/2;
        assert(finish(0));
        assert(coral_link_setup(&port,true)); // the queue is no longer ours
        assert(sets==3);
    }
    reset(GOOD,0);                            // readout only
    assert(!coral_link_setup(&port,false) && !sets && lanes(port.report.link)==11);
    assert(commands==reads && !port.report.link_note && finish(0));

    reset(GOOD,0);
    host[0x1560]=host[0x1580]=2;
    unchanged(0);
    assert(lanes(port.report.link)==22);
    const unsigned missing[]={0x1561,0x1581};
    for (unsigned side=0;side<2;side++) for (unsigned i=0;i<2;i++) {
        reset(GOOD,0);
        (side ? peer : host)[missing[i]]=1;
        unchanged(CORAL_LINK_SHAPE);
    }
    const uint32_t odd[][2]={{0x1580,2},{0x1560,0},{0x1571,0},{0x1571,0x22},{0x1571,0x41},
                            {0x1571,0x111},{0x156a,0},{0x156a,3},{0x1568,0},{0x1583,9}};
    for (unsigned i=0;i<sizeof(odd)/sizeof(*odd);i++) {
        reset(GOOD,0);
        host[odd[i][0]]=odd[i][1];
        unchanged(CORAL_LINK_SHAPE);
    }
    reset(GOOD,0);
    R(HC_AHIT)=0xc05;                         // the link can sleep under a command
    unchanged(CORAL_LINK_ASLEEP);
    assert(!commands && !port.report.link);
    reset(GOOD,0);
    R(HC_IS)|=1u<<16;
    unchanged(CORAL_LINK_EVENT);
    for (unsigned n=1;n<=reads;n++) {         // a refused read changed nothing
        reset(REFUSE,n);
        unchanged(CORAL_LINK_REFUSED);
        assert(commands==n);
    }

    // From here on the link is uncertain. Storage must stay off.
    for (unsigned n=1;n<=2*reads+3;n++) {
        reset(SILENT,n);
        lost(CORAL_LINK_UIC);
        assert(commands==n && ticks>=SECOND);
        reset(DEAD,n);
        lost(CORAL_LINK_UIC);
        reset(STUCK_EVENT,n);
        lost(CORAL_LINK_UIC);
        // The last command has no successor that waits for the UIC layer.
        reset(NOT_READY,n);
        lost(n==2*reads+3 ? CORAL_LINK_STATUS : CORAL_LINK_UIC);
    }
    for (unsigned n=reads+1;n<=reads+3;n++) {
        reset(REFUSE,n);
        lost(CORAL_LINK_SET);
        assert(!powers && lanes(port.report.link)==11);
    }
    for (unsigned n=reads+4;n<=2*reads+3;n++) {
        reset(REFUSE,n);
        lost(CORAL_LINK_READBACK);
    }
    reset(NO_EVENT,0);
    lost(CORAL_LINK_POWER);
    assert(powers==1 && ticks>=SECOND && commands==reads+3);
    for (status=0;status<8;status++) if (status!=1) {
        reset(REJECTED,0);
        lost(CORAL_LINK_STATUS);
        assert(commands==reads+3 && port.report.hc_status>>8==status);
    }
    for (unsigned f=KEEP_LANES;f<=LANE_LOST;f++) {
        reset(f,0);
        lost(CORAL_LINK_READBACK);
        assert(powers==1 && lanes(port.report.link_was)==11);
    }
    reset(LINK_LOST,0);
    lost(CORAL_LINK_STATUS);
    assert(port.report.hc_events&(1u<<7));
    reset(BELL,0);
    lost(CORAL_LINK_UIC);
    puts("PASS UniPro readout, one lane change, refusals, timeouts, readback and quarantine");
}
