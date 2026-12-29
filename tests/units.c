// SPDX-License-Identifier: MIT
// Eight logical units behind the register model. Only TEST UNIT READY, READ
// CAPACITY and READ(10) may arrive, and data only from the modem's partitions.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_units.h"

static void dsu_hash(const uint8_t *b,size_t n,uint8_t out[32]) { (void)b; (void)n; (void)out; abort(); }
#define WORK 0x80094000u
#define R(r) regs[(r)/4]
enum fault { GOOD,WRONG_LUN,CORRUPT_LUN,STUCK,BAD_TABLE,TWICE,GUARD,SHORT_READ };
static enum fault fault;
static _Alignas(16384) uint32_t dma[CORAL_POOL/4];
static uint32_t regs[64],attention,rings;
static uint64_t ticks;
static struct coral_port port;
static struct coral_units units;
static bool opened;                     // after the scan: only the partitions' blocks

static struct unit { uint32_t last; uint8_t *bytes; } unit[8];
static const struct { unsigned lun; const char *name; uint32_t first,blocks; } layout[]={
    {0,"persist",8,32},{0,"modem_a",40,64},{0,"modem_b",104,64},{5,"modemst1",16,8},
    {5,"modemst2",24,8},{5,"fsg",32,8},{5,"fsc",40,1},{5,"persist2",41,4},{4,"modem_az",16,4}
};

static void put(uint8_t *p,uint64_t v,unsigned n) { for (unsigned i=0;i<n;i++) p[i]=(uint8_t)(v>>(8*i)); }
static uint32_t crc(const uint8_t *p,unsigned n)
{
    uint32_t c=~0u;
    for (unsigned i=0;i<n;i++) { c^=p[i]; for (unsigned b=0;b<8;b++) c=c>>1^(c&1 ? 0xedb88320u : 0); }
    return ~c;
}
static uint8_t content(unsigned lun,uint32_t lba,unsigned at) { return (uint8_t)(lun*31+lba*7+at/64+at); }

static void make(void)
{
    for (unsigned lun=0;lun<8;lun++) {
        free(unit[lun].bytes);
        unit[lun]=(struct unit){0};
        if (lun==3 || lun>5) continue;                          // Not there
        const uint32_t last=lun==0 ? 199 : 79;
        uint8_t *b=calloc(last+1,4096),*h=b+4096,*e=b+8192;
        for (uint32_t lba=6;lba<=last;lba++) for (unsigned i=0;i<4096;i++) b[lba*4096+i]=content(lun,lba,i);
        unit[lun]=(struct unit){last,b};
        if (lun==1) continue;                                   // No table
        unsigned slot=lun==5 ? 30 : 0;                          // Also across a table block
        for (unsigned i=0;i<sizeof(layout)/sizeof(*layout);i++) if (layout[i].lun==lun) {
            uint8_t *p=e+128*slot++;
            memset(p,1,16);
            p[16]=(uint8_t)(i+1);
            p[17]=9;
            put(p+32,layout[i].first,8);
            put(p+40,layout[i].first+layout[i].blocks-1,8);
            const char *name=fault==TWICE && !strcmp(layout[i].name,"persist2") ? "modem_a" : layout[i].name;
            for (unsigned j=0;name[j];j++) p[56+2*j]=(uint8_t)name[j];
        }
        memcpy(h,"EFI PART",8);
        put(h+8,0x10000,4);
        put(h+12,92,4);
        put(h+24,1,8);
        put(h+32,last,8);
        put(h+40,6,8);
        put(h+48,last-5,8);
        memset(h+56,7,16);
        put(h+72,2,8);
        put(h+80,64,4);
        put(h+84,128,4);
        put(h+88,crc(e,64*128),4);
        put(h+16,crc(h,92),4);
        if (fault==BAD_TABLE && lun==5) e[30*128+33]^=1;
    }
}

static void coral_fence(void)
{
    if (fault==CORRUPT_LUN && !R(HC_DB) && port.lun) ((uint8_t *)(dma+256))[2]=0;
}
static uint64_t coral_ticks(void) { return ticks+=9600000; }
static uint32_t coral_reg(struct coral_port *p,unsigned off) { (void)p; return R(off); }
static void coral_run_queue(struct coral_port *p,uint32_t run) { (void)p; R(HC_RUN)=run; }
static void coral_queue_address(struct coral_port *p,uint32_t addr) { (void)p; R(HC_LIST)=addr; }

static void coral_ring_slot_zero(struct coral_port *p)
{
    struct trd tr;
    struct ucd uc;
    (void)p;
    rings++;
    coral_dma_in(&tr,dma,sizeof(tr));
    coral_dma_in(&uc,dma+256,sizeof(uc));
    const uint8_t *c=uc.command;
    const unsigned lun=c[2],op=c[16];
    const uint32_t lba=coral_capacity_word(c+18),count=c[24];
    assert(c[0]==1 && lun<8 && (op==0 || op==0x25 || op==0x28));  // Never a write
    assert(tr.control==(op ? 0x15000000u : 0x11000000u));       // Data only towards us
    if (fault==STUCK && lun==5) { R(HC_DB)=1; return; }
    uint8_t *r=uc.response;
    tr.status=0;
    r[0]=0x21;
    r[2]=(uint8_t)(fault==WRONG_LUN && lun ? 0 : lun);
    r[3]=c[3];
    if (attention>>lun&1) {
        attention&=~(1u<<lun);
        assert(!op);
        r[7]=2; r[11]=5; r[33]=3; r[34]=0x70; r[36]=6;
    } else if (!unit[lun].bytes) {
        r[7]=2; r[11]=5; r[33]=3; r[34]=0x70; r[36]=5;          // LOGICAL UNIT NOT SUPPORTED
    } else if (op==0x25) {
        uint8_t b[8]={0,0,0,(uint8_t)unit[lun].last,0,0,16,0};
        coral_dma_out(dma+1024,b,8);
    } else if (op==0x28) {
        assert(count && lba+count<=unit[lun].last+1);
        if (opened) {
            bool allowed=false;
            for (unsigned i=0;i<sizeof(layout)/sizeof(*layout);i++)
                if (layout[i].lun==lun && coral_part_index(layout[i].name)>=0 &&
                    lba>=layout[i].first && lba+count<=layout[i].first+layout[i].blocks) allowed=true;
            assert(allowed);
        } else assert(lba>=1 && lba+count<=6);                  // Nothing but the tables
        coral_dma_out(dma+1024,unit[lun].bytes+lba*4096,count*4096);
        if (fault==GUARD && lun==5) dma[1024+count*1024]^=1;
        if (fault==SHORT_READ && lun==5) r[1]=0x20;
    }
    coral_dma_out(dma,&tr,sizeof(tr));
    coral_dma_out(dma+256,&uc,sizeof(uc));
}

static uint32_t begin(enum fault f)
{
    fault=f;
    make();
    opened=false;
    rings=0;
    attention=0xff;
    memset(regs,0,sizeof(regs));
    memset(dma,0,sizeof(dma));
    memset(&units,0xa5,sizeof(units));
    port=(struct coral_port){.physical=WORK,.dma=dma,.regs=regs,.report={.step=8}};
    R(HC_CAP)=0x1587031f;
    R(HC_VER)=0x300;
    R(HC_HCE)=1;
    R(HC_HCS)=0x10f;
    R(HC_LIST)=0x93000000u;
    R(HC_RUN)=1;
    uint32_t saved;
    assert(coral_acquire(&port,&saved) && saved==0x93000000u);
    const uint32_t rc=coral_units_scan(&port,&units);
    assert(!port.lun && port.report.step==8 && units.scanned==!rc);
    if (rc!=13) assert(coral_release(&port,saved) && R(HC_LIST)==0x93000000u);
    return rc;
}

static void read_all(void)
{
    uint32_t saved;
    static uint8_t out[64*4096+8];
    assert(coral_acquire(&port,&saved));
    opened=true;
    for (unsigned i=0;i<sizeof(layout)/sizeof(*layout);i++) {
        const int k=coral_part_index(layout[i].name);
        if (k<0) continue;
        const uint32_t bytes=layout[i].blocks*4096;
        assert(units.part[k].blocks==layout[i].blocks && units.part[k].lun==layout[i].lun);
        static const uint32_t starts[]={0,1,511,4096,4097};
        for (unsigned s=0;s<5;s++) {
            uint32_t at=starts[s],done;
            if (at>=bytes) continue;
            memset(out,0xee,sizeof(out));
            while (at<bytes) {
                assert(!coral_unit_read(&port,&units,k,at,out+at,bytes-at,&done) && done && done<=CORAL_UNIT_CHUNK);
                at+=done;
            }
            for (uint32_t j=starts[s];j<bytes;j++)
                assert(out[j]==content(layout[i].lun,layout[i].first+j/4096,j%4096));
            for (unsigned j=0;j<8;j++) assert(out[bytes+j]==0xee);
        }
        uint32_t done=9;
        const uint32_t before=rings;
        assert(coral_unit_read(&port,&units,k,bytes,out,1,&done) && !done);
        assert(coral_unit_read(&port,&units,k,bytes-1,out,2,&done) && !done);
        assert(coral_unit_read(&port,&units,k,UINT64_MAX,out,2,&done) && !done);
        assert(coral_unit_read(&port,&units,k,0,out,0,&done) && !done && rings==before);
    }
    uint32_t done;
    assert(coral_unit_read(&port,&units,-1,0,out,1,&done) && coral_unit_read(&port,&units,CORAL_PARTS,0,out,1,&done));
    assert(!port.lun && coral_release(&port,saved));
}

int main(void)
{
    assert(begin(GOOD)==0 && units.seen==(1u<<0|1u<<2|1u<<4|1u<<5) && units.refused);
    read_all();
    assert(coral_part_index("persist")<0 && coral_part_index("modem")<0 && coral_part_index("")<0);
    // Only the damaged table's unit is left out.
    assert(begin(BAD_TABLE)==0 && !(units.seen&1u<<5) && !units.part[CORAL_PART_ST1].blocks &&
           units.part[CORAL_PART_MODEM_A].blocks);
    static const struct { enum fault f; uint32_t rc; } hard[]={
        {WRONG_LUN,15},{CORRUPT_LUN,12},{STUCK,13},{TWICE,26},{GUARD,14},{SHORT_READ,16}
    };
    for (unsigned i=0;i<sizeof(hard)/sizeof(*hard);i++) {
        uint32_t done;
        uint8_t b;
        assert(begin(hard[i].f)==hard[i].rc);
        const uint32_t before=rings;
        assert(coral_unit_read(&port,&units,CORAL_PART_MODEM_A,0,&b,1,&done)==27 && rings==before);
    }
    puts("PASS modem partitions by name on their own units, read only");
}
