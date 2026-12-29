// SPDX-License-Identifier: MIT
// Host register model: only LUN 0 READ(10) against an in-memory DSU.
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "../drivers/coral_dsu_queue.h"
#include "../drivers/coral_io_stats.h"
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif

#define DSU_CHUNK (DSU_GROUP*DSU_PAGE)
#define ORIGINAL 0x93000000u
#define WORK 0x80094000u
#define DATA 2482176u
#define START 4000u
static uint8_t coral_hashes[DSU_PAGES/DSU_GROUP][32],dsu_sector[DSU_CHUNK];
static struct coral_port port;
static bool dsu_available;
static struct coral_io_stats dsu_stats;
static void dsu_hash(const uint8_t *b,size_t n,uint8_t out[32])
{
#ifdef __APPLE__
    CC_SHA256(b,(CC_LONG)n,out);
#else
    SHA256(b,n,out);
#endif
}
#include "../drivers/coral_dsu_digest.h"
static struct coral_digest_choice dsu_digest;
static uint32_t coral_sha2_mask(void) { return 0xff; }
#define coral_arm_digest dsu_hash
#ifdef CORAL_REWRITE
// RETAB on both sides of the edge between groups 66 and 67, and a hash in
// two groups. Group 2 shares a cache line with group 66 and has no entry.
#include "../drivers/coral_rewrite.h"
#define WORD(group,offset) ((group)*16384u+(offset)/4)
static const struct coral_code_run test_runs[]={{WORD(66,64),2},{WORD(66,65532),2}};
static const uint8_t test_hash[32]={9,8,7,6,5,4,3,2,1,[16]=77,[31]=78};
static const struct coral_patch_run test_patch[]={{69ull*65536-16,32,0}};
static const struct coral_rewrite_table dsu_rewrite_table={test_runs,test_patch,test_hash,2,1,32};
#endif
#include "../drivers/coral_dsu_reads.h"

// Inject providers only into the selection model. Check that an
// unsupported core, incomplete join or small request stays on the
// standard path and that neither provider can mask a failed check.
static unsigned standard_calls,arm_calls;
static void count_standard(const uint8_t *data,size_t bytes,uint8_t digest[32])
{
    standard_calls++;
    dsu_hash(data,bytes,digest);
}

static void count_arm(const uint8_t *data,size_t bytes,uint8_t digest[32])
{
    arm_calls++;
    dsu_hash(data,bytes,digest);
}

static void bad_result(const uint8_t *data,size_t bytes,uint8_t digest[32])
{
    dsu_hash(data,bytes,digest);
    digest[1]^=1;
}

static void test_digest_choice(void)
{
    uint32_t full=0;
    struct coral_digest_choice choice={0};
    uint8_t expected[32];
    for (unsigned i=0;i<8;i++) {
        assert(coral_sha2_flag(i,1ULL<<12)==(1u<<i));
        assert(coral_sha2_flag(i,2ULL<<12)==(1u<<i));
        full|=coral_sha2_flag(i,(1ULL+(i%2))<<12);
    }
    assert(full==255 && coral_sha2_flag(8,1ULL<<12)==(1u<<31));
    for (unsigned i=0;i<16;i++) if (i!=1 && i!=2)
        assert(coral_sha2_flag(0,(uint64_t)i<<12)==(1u<<31));
    dsu_hash(dsu_sector,DSU_CHUNK,expected);
    assert(coral_group_digest(&choice,full,dsu_sector,DSU_CHUNK,expected,count_standard,count_arm));
    choice.enabled=true;
    for (unsigned i=0;i<8;i++)
        assert(coral_group_digest(&choice,full^(1u<<i),dsu_sector,DSU_CHUNK,expected,count_standard,count_arm));
    assert(coral_group_digest(&choice,full|(1u<<31),dsu_sector,DSU_CHUNK,expected,count_standard,count_arm));
    assert(standard_calls==10 && !arm_calls && !choice.checks);
    assert(!coral_group_digest(&choice,full,dsu_sector,DSU_CHUNK,expected,count_standard,bad_result));
    assert(!coral_group_digest(&choice,full,dsu_sector,DSU_CHUNK,expected,bad_result,count_arm));
    assert(!choice.checks && !arm_calls);
    standard_calls=0;
    for (unsigned i=0;i<CORAL_SHA2_CROSSCHECKS+1;i++)
        assert(coral_group_digest(&choice,full,dsu_sector,DSU_CHUNK,expected,count_standard,count_arm));
    assert(choice.checks==CORAL_SHA2_CROSSCHECKS && standard_calls==choice.checks &&
           arm_calls==choice.checks+1);
    assert(!coral_group_digest(&choice,full,dsu_sector,DSU_CHUNK,expected,count_standard,bad_result));
    dsu_hash(dsu_sector,4096,expected);
    assert(coral_group_digest(&choice,full,dsu_sector,4096,expected,count_standard,bad_result));
    assert(standard_calls==choice.checks+1);
}

enum fault { GOOD,BAD_CDB,BAD_PRDT,BAD_RESPONSE,FOREIGN,STUCK,GUARD,WRONG_TAG,
             SHORT_READ,BAD_STATUS,DATA_ERROR,LOST,ERROR_CODE,WRONG_LUN,
             DESCHEDULED,SLOW };
static enum fault fault;
static _Alignas(16384) uint32_t dma[CORAL_POOL/4];
static uint32_t regs[64], rings, last_mask;
static uint64_t ticks,rung;
static bool polled;
#define R(r) regs[(r)/4]

static bool plant;
static void model_data(void *dst,unsigned group)
{
    memset(dst,(int)(group%251),DSU_CHUNK);
    memcpy(dst,&group,sizeof(group));
    // Data in the source, not only an expected result, for the rewrite test.
    static const uint32_t retab=0xd65f0fff;
    if (plant) {
        memcpy((uint8_t *)dst+4,&retab,4);
        memcpy((uint8_t *)dst+64,&retab,4);
        memcpy((uint8_t *)dst+65532,&retab,4);
        memcpy(dst,&retab,4);
    }
}

static void finish_slot(unsigned slot)
{
    unsigned i=slot ? slot-1 : 0;
    unsigned base=i*CORAL_QSTRIDE, tag=slot ? slot : 3, cmd=base+(slot ? 2560 : 1024);
    struct trd tr;
    struct ucd uc;
    coral_dma_in(&tr,dma+8*slot,sizeof(tr));
    coral_dma_in(&uc,dma+cmd/4,sizeof(uc));
    uint32_t lba=coral_capacity_word(uc.command+18);
    assert(lba>=DATA+START && (lba-DATA-START)%16==0);
    unsigned g=(lba-DATA-START)/16;
    struct dsu_location r={lba,16};
    assert(g<DSU_PAGES/16 && dsu_slot_permitted(&tr,&uc,r,WORK+cmd,WORK+base+4096,tag));
    assert(uc.command[16]==0x28 && !uc.command[2] && uc.command[24]==16);
    uint8_t *data=(uint8_t *)dma+base+4096;
    model_data(data,g);
    dsu_hash(data,DSU_CHUNK,coral_hashes[g]);
    tr.status=0;
    uc.response[0]=0x21;
    uc.response[3]=(uint8_t)tag;
    if (slot==2) {
        if (fault==WRONG_TAG) uc.response[3]=1;
        if (fault==WRONG_LUN) uc.response[2]=1;
        if (fault==GUARD) data[DSU_CHUNK]^=1;
        if (fault==SHORT_READ) uc.response[15]=1;
        if (fault==BAD_STATUS) uc.response[7]=0x28;
        if (fault==DATA_ERROR) data[59]^=1;
        if (fault==ERROR_CODE) tr.status=9;
    }
    coral_dma_out(dma+slot*8,&tr,sizeof(tr));
    coral_dma_out(dma+cmd/4,&uc,sizeof(uc));
}

static void finish_all(void)
{
    for (unsigned n=0;n<32;n++) if (R(HC_DB)&(1u<<n)) finish_slot(n);
    R(HC_DB)=0;
}

static uint32_t coral_reg(struct coral_port *p,unsigned off)
{
    assert(p==&port && off<sizeof(regs) && off%4==0);
    if (off==HC_DB && R(HC_DB)) polled=true;
    if (fault==SLOW && ticks-rung>=3*19200000u) finish_all();
    if (off==HC_DB && R(HC_DB) && fault!=STUCK && fault!=FOREIGN && fault<DESCHEDULED) {
        unsigned n=31u-(unsigned)__builtin_clz(R(HC_DB));
        finish_slot(n); // intentionally finish the last command first
        R(HC_DB)&=~(1u<<n);
    }
    return R(off);
}

static void coral_ring_reads(struct coral_port *p,uint32_t mask)
{
    assert(p==&port && mask && !(mask&1) && R(HC_RUN)==1 && R(HC_LIST)==WORK);
    assert(!R(HC_DB) && !R(HC_TM_DB));
    ++rings;
    last_mask=mask;
    R(HC_DB)=mask;
    if (fault==LOST) R(HC_LIST)=ORIGINAL;
    if (fault==FOREIGN) R(HC_DB)|=1;
    rung=ticks;
    ticks+=40000;
}

static void coral_fence(void)
{
    if (dma[8]!=0x14000000) return;
    if (fault==BAD_CDB) dma[640+4]=0x2a;
    if (fault==BAD_PRDT) dma[640+256]^=4;
    if (fault==BAD_RESPONSE) dma[640+128]^=1;
}
static uint64_t coral_ticks(void)
{
    // The poller loses its CPU for nine seconds between a busy doorbell and
    // the clock. The controller finishes everything in the meantime.
    if (fault==DESCHEDULED && polled && R(HC_DB)) {
        finish_all();
        ticks+=9*19200000ull;
    }
    return ticks+=fault==STUCK || fault==SLOW ? 10000000 : 100;
}
static void coral_ring_slot_zero(struct coral_port *p)
{
    assert(p==&port && R(HC_LIST)==WORK && !R(HC_DB));
    ++rings;
    R(HC_DB)=1;
    rung=ticks;
    ticks+=40000;
}
static void coral_run_queue(struct coral_port *p,uint32_t run)
{
    assert(p==&port && !R(HC_DB) && !R(HC_TM_DB) && run!=R(HC_RUN));
    R(HC_RUN)=run;
}
static void coral_queue_address(struct coral_port *p,uint32_t addr)
{
    assert(p==&port && !R(HC_RUN) && !R(HC_DB) && (addr==WORK || addr==ORIGINAL));
    R(HC_LIST)=addr;
}

static void reset(void)
{
    memset(regs,0,sizeof(regs));
    memset(&port,0,sizeof(port));
    memset(dma,0x43,sizeof(dma));
    dsu_select_cache(NULL);
    memset(dsu_pending,0,sizeof(dsu_pending));
    memset(&dsu_probe,0,sizeof(dsu_probe));
    ticks=0;
    rings=0;
    polled=false;
    fault=GOOD;
    port.dma=dma;
    port.physical=WORK;
    port.regs=regs;
    port.report.data_first=DATA;
    port.report.data_last=31209466;
    port.report.matched=15;
    port.report.mirrors=1;
    port.report.extents=port.map.n=1;
    port.map.runs[0]=(struct coral_extent){0,START,DSU_PAGES};
    R(HC_HCE)=R(HC_RUN)=1;
    R(HC_HCS)=0x10f;
    R(HC_LIST)=ORIGINAL;
    R(HC_CAP)=0x1587031f;
    R(HC_VER)=0x300;
    uint32_t saved=0;
    assert(coral_acquire(&port,&saved) && saved==ORIGINAL);
    for (unsigned i=0;i<CORAL_POOL/4;++i) assert(!dma[i]);
}

// Model the copy loop in dsu_strategy. Verify the contents of the final
// group too, even if a request only crosses into it by one byte.
static void read_span(unsigned first,unsigned last)
{
    for (unsigned g=first;g<=last;g++) {
        struct dsu_line *line=&dsu_cache[g%DSU_LINES];
        if (line->tag!=g+1) assert(!dsu_demand(g,(last-g)*DSU_CHUNK+1));
        model_data(dsu_sector,g);
        assert(line->tag==g+1 && !memcmp(dsu_sector,line->bytes,DSU_CHUNK));
        if (port.measure) coral_cache_use(&dsu_probe,g);
    }
}

static void test_cache_conflicts(unsigned depth,unsigned index,bool waiting_hit)
{
    reset();
    dsu_depth=depth;
    unsigned hit=DSU_LINES+index, conflict=hit+DSU_LINES;
    read_span(hit,hit);
    // The first waiter misses in the exact line holding the cached hit.
    // That hit belongs to either our own span or the second waiter.
    unsigned b=dsu_join((uint64_t)conflict*DSU_CHUNK,1);
    unsigned other=waiting_hit ? hit : hit+9;
    unsigned c=dsu_join((uint64_t)other*DSU_CHUNK,1);
    read_span(hit-1,waiting_hit ? hit-1 : hit);
    assert(dsu_pending[b]==conflict+1 && dsu_pending[c]==((other+1)|DSU_HANDLED));
    assert(dsu_cache[index].tag==hit+1);
    dsu_leave(c);
    read_span(other,other);
    dsu_leave(b);
    read_span(conflict,conflict);
    unsigned unique=waiting_hit ? 3 : 4;
    assert(port.report.commands==unique && port.report.verified==unique);
    assert(coral_release(&port,ORIGINAL));
}

static void test_range_hints(void)
{
    const uint64_t end=(uint64_t)DSU_PAGES*DSU_PAGE;
    reset();
    dsu_depth=31;
    assert(dsu_join(end-1,2)==CORAL_QMAX && dsu_join(end,1)==CORAL_QMAX);
    assert(dsu_join(0,0)==CORAL_QMAX && dsu_join(UINT64_MAX,16)==CORAL_QMAX);
    unsigned a=dsu_join(7*DSU_CHUNK,DSU_CHUNK);
    unsigned b=dsu_join(8*DSU_CHUNK-1,DSU_CHUNK+2);
    unsigned c=dsu_join(end-1,1);
    assert(dsu_hint_count(dsu_pending[a])==1 && dsu_hint_count(dsu_pending[b])==3 &&
           dsu_hint_count(dsu_pending[c])==1);
    read_span(11,11);
    assert(port.report.commands==5 && rings==1);
    assert(dsu_pending[a]&DSU_HANDLED);
    assert((dsu_pending[b]>>24)==7 && (dsu_pending[c]>>24)==1);
    dsu_leave(a);dsu_leave(b);dsu_leave(c);
    read_span(7,9);
    read_span(DSU_PAGES/DSU_GROUP-1,DSU_PAGES/DSU_GROUP-1);
    assert(rings==1 && coral_release(&port,ORIGINAL));

    // Nine 128 KiB waiters plus the caller. No overlap between their
    // cache lines. At depth 31, issue all 20 commands in one batch.
    for (unsigned depth=4;depth<=31;depth+=27) {
        reset();
        dsu_depth=depth;
        unsigned slots[9];
        for (unsigned i=0;i<9;i++) slots[i]=dsu_join(2*i*DSU_CHUNK,2*DSU_CHUNK);
        read_span(18,19);
        if (depth==4) {
            assert(dsu_cache[0].tag==1 && dsu_cache[2].tag==3);
            assert(!dsu_cache[1].tag && !dsu_cache[3].tag);
        }
        for (unsigned i=0;i<9;i++) {
            dsu_leave(slots[i]);
            read_span(2*i,2*i+1);
        }
        assert(port.report.commands==20 && port.report.verified==20);
        assert(rings==(depth==31 ? 1u : 5u));
        assert(coral_release(&port,ORIGINAL));
    }

    // A cached tail of a pending request beats an earlier alias, even
    // when the first group was a miss. Leave unselected work pending.
    reset();
    dsu_depth=4;
    read_span(9,9);
    a=dsu_join(73*DSU_CHUNK,1);
    b=dsu_join(8*DSU_CHUNK,2*DSU_CHUNK);
    read_span(6,6);
    assert(dsu_cache[9].tag==10 && dsu_cache[8].tag==9);
    assert(dsu_pending[a]==74 && dsu_pending[b]>>24==3);
    dsu_leave(b);
    read_span(11,11);
    assert(dsu_cache[9].tag==74 && dsu_pending[a]>>24==1);
    dsu_leave(a);
    assert(coral_release(&port,ORIGINAL));

    reset();
    dsu_depth=31;
    a=dsu_join(0,128*DSU_CHUNK);
    assert(dsu_hint_count(dsu_pending[a])==DSU_HINT_MAX);
    read_span(12,12);
    assert(dsu_pending[a]>>24==255 && port.report.commands==1+DSU_HINT_MAX);
    dsu_leave(a);
    assert(coral_release(&port,ORIGINAL));

    // Reject an error in the speculative second slot before publishing
    // either the primary group's tag or a waiter's tag.
    reset();
    dsu_depth=31;
    a=dsu_join(8*DSU_CHUNK,2*DSU_CHUNK);
    fault=DATA_ERROR;
    port.report.result=dsu_demand(2,DSU_CHUNK);
    assert(port.report.result==33 && !port.report.verified);
    assert(!dsu_cache[2].tag && !dsu_cache[8].tag && !dsu_cache[9].tag);
    dsu_leave(a);
    assert(!coral_release(&port,ORIGINAL));
}

// A power-of-two stride can thrash a direct map even with only 64
// distinct groups. No concurrent callers here, so depth cannot help.
static void test_alias_stride(void)
{
    const unsigned depths[]={1,4,CORAL_QMAX};
    for (unsigned i=0;i<3;i++) for (unsigned stride=63;stride<=65;stride++) {
        reset();
        port.measure=true;
        dsu_depth=depths[i];
        for (unsigned group=0;group<32;group++) for (unsigned rep=0;rep<4;rep++) {
            read_span(group,group);
            read_span(group+stride,group+stride);
        }
        unsigned expected=stride==64 ? 256 : 64;
        assert(port.report.commands==expected && port.report.verified==expected);
        struct coral_cache_sample s;
        coral_cache_snapshot(&dsu_probe,&s);
        assert(s.lookups==256 && s.direct==expected && s.unique==64 && s.repeats==expected-64);
        for (unsigned k=0;k<CORAL_SHADOW_SIZES;k++) assert(s.fills[k]==64);
        printf("serial depth %u stride %u commands %u fills %u\n",dsu_depth,stride,
               port.report.commands,port.report.verified);
        assert(coral_release(&port,ORIGINAL));
        assert(port.clear_ticks && port.cleared>=DSU_CHUNK);
    }
}

static void test_cache_stats(void)
{
    struct coral_cache_probe c={0};
    struct coral_cache_sample s;
    coral_cache_fill(&c,0,true);
    coral_cache_fill(&c,64,false); // unused hint evicted
    coral_cache_use(&c,64);
    coral_cache_fill(&c,0,true);
    coral_cache_use(&c,0);
    coral_cache_use(&c,0);
    coral_cache_fill(&c,CORAL_GROUPS-1,false);
    coral_cache_use(&c,CORAL_GROUPS-1);
    coral_cache_fill(&c,CORAL_GROUPS,true);
    coral_cache_use(&c,CORAL_GROUPS);
    coral_cache_snapshot(&c,&s);
    assert(s.hinted==2 && s.used==1 && s.unique==3 && s.repeats==1 && s.lookups==4);
    struct coral_cache_probe alias={0};
    coral_cache_fill(&alias,64,true);
    coral_cache_use(&alias,0); // a large-cache hit sharing only the staging slot
    assert(alias.stats.hinted==1 && !alias.stats.used);
    coral_cache_use(&alias,64);
    assert(alias.stats.used==1);
    assert(!s.requests[0] && !s.p95[1]);
    assert(!coral_wait_bin(0) && !coral_wait_bin(19) && coral_wait_bin(20)==1);
    assert(coral_wait_bin(38)==1 && coral_wait_bin(39)==2 && coral_wait_bin(UINT64_MAX)==23);
    for (unsigned i=0;i<100;i++)
        coral_cache_request(&c,false,i<95 ? 10 : i<99 ? 20 : 39,512,0,0);
    coral_cache_request(&c,true,UINT64_MAX,4096,70000,51);
    coral_cache_request(&c,true,17,0,0,0);
    coral_cache_snapshot(&c,&s);
    assert(s.requests[0]==100 && s.requests[1]==1 && s.p95[0]==1 && s.p99[0]==2);
    assert(s.p99[1]==UINT32_MAX && s.bytes==55296 && s.cleared==70000 && s.clear_ticks==51);
    // A hit moves a tag to the front. A ninth colliding tag evicts
    // the oldest, leaving group zero available in the small model.
    memset(&c,0,sizeof(c));
    for (unsigned i=0;i<8;i++) coral_cache_use(&c,i*8);
    coral_cache_use(&c,0);
    coral_cache_use(&c,64);
    coral_cache_use(&c,0);
    coral_cache_use(&c,8);
    coral_cache_snapshot(&c,&s);
    assert(s.fills[0]==10 && s.fills[1]==9 && s.direct==10);
}

static void test_wide(void)
{
    reset();
    dsu_depth=31;
    uint8_t *slabs[DSU_SLABS];
    uint8_t *pool=malloc((size_t)DSU_SLABS*DSU_SLAB_BYTES);
    assert(pool);
    for (unsigned i=0;i<DSU_SLABS;i++) slabs[i]=pool+(size_t)i*DSU_SLAB_BYTES;
    dsu_select_cache(slabs);
    for (unsigned i=0;i<8;i++) {
        unsigned g=i*DSU_SETS;
        assert(!dsu_wide_hit(g,true));
        assert(!dsu_demand(g,4096));
        assert(!dsu_wide_hit(g,false));
        uint8_t *b=dsu_promote(g,4096);
        model_data(dsu_sector,g);
        assert(b && b==dsu_wide_hit(g,false) && !memcmp(b,dsu_sector,DSU_CHUNK));
    }
    assert(dsu_wide_hit(0,true));
    for (unsigned i=0;i<8;i++) assert(dsu_join((uint64_t)i*DSU_SETS*DSU_CHUNK,4096)==i);
    unsigned ninth=DSU_SETS*8;
    assert(!dsu_demand(ninth,4096) && dsu_promote(ninth,4096));
    assert(!dsu_wide_hit(ninth,false) && dsu_cache[0].tag==ninth+1);
    for (unsigned i=0;i<8;i++) dsu_leave(i);
    assert(dsu_promote(ninth,4096)==dsu_ways[0][0].bytes);
    assert(dsu_wide_hit(0,false) && !dsu_wide_hit(DSU_SETS,false));
    fault=DATA_ERROR;
    assert(dsu_demand(56,3*DSU_CHUNK));
    for (unsigned i=56;i<59;i++) assert(!dsu_wide_hit(i,false) && !dsu_promote(i,DSU_CHUNK));
    dsu_select_cache(NULL);
    free(pool);
    for (unsigned i=0;i<64;i++)
        assert(!dsu_cache[i].tag && dsu_cache[i].bytes==dsu_small[i]);
}

// Neither a preempted poller nor a slow flash read may disable storage. A
// doorbell that is still set after five seconds must, and keeps its pages.
static void test_waits(void)
{
    const enum fault ok[]={DESCHEDULED,SLOW};
    for (unsigned i=0;i<2;i++) for (unsigned n=1;n<=CORAL_QMAX;n+=30) {
        reset();
        fault=ok[i];
        dsu_depth=n;
        port.report.result=dsu_demand(70,n*DSU_CHUNK);
        assert(!port.report.result && port.report.verified==n && rings==1);
        assert(!R(HC_DB) && coral_release(&port,ORIGINAL) && R(HC_LIST)==ORIGINAL);
        uint32_t saved;
        assert(coral_acquire(&port,&saved) && coral_release(&port,saved));
    }
    for (unsigned n=1;n<=CORAL_QMAX;n+=30) {
        reset();
        fault=STUCK;
        dsu_depth=n;
        port.report.result=dsu_demand(70,n*DSU_CHUNK);
        assert(port.report.result==13 && ticks-rung>=5*19200000u && ticks-rung<6*19200000u);
        uint32_t mask=n==1 ? 1u : UINT32_MAX-1;
        assert(port.report.issued==mask && port.report.pending==mask && port.report.hc_status==0x10f);
        assert(!coral_release(&port,ORIGINAL) && R(HC_LIST)==WORK && R(HC_RUN)==1);
        uint32_t saved;
        assert(!coral_acquire(&port,&saved) && port.report.result==13);
    }
    dsu_batch_peak=dsu_extra_groups=0;
}

#ifdef CORAL_REWRITE
// What a reader must see. The phone's own order is fill, promote, copy.
static void expect_code(unsigned group,const uint8_t *bytes)
{
    static uint8_t want[DSU_CHUNK];
    static const uint32_t ret=0xd65f03c0;
    model_data(want,group);
    if (dsu_rewriting && group==66) memcpy(want+64,&ret,4);
    if (dsu_rewriting && group==66) memcpy(want+65532,&ret,4);
    if (dsu_rewriting && group==67) memcpy(want,&ret,4);
    if (dsu_rewriting && group==68) memcpy(want+65520,test_hash,16);
    if (dsu_rewriting && group==69) memcpy(want,test_hash+16,16);
    assert(!memcmp(want,bytes,DSU_CHUNK));
}

static void test_rewrite(void)
{
    assert(coral_rewrite_valid(&dsu_rewrite_table,(uint64_t)DSU_PAGES*DSU_PAGE));
    uint8_t *slabs[DSU_SLABS];
    uint8_t *pool=malloc((size_t)DSU_SLABS*DSU_SLAB_BYTES);
    assert(pool);
    for (unsigned i=0;i<DSU_SLABS;i++) slabs[i]=pool+(size_t)i*DSU_SLAB_BYTES;
    plant=true;
    for (unsigned on=0;on<2;on++) for (unsigned depth=1;depth<=31;depth+=15) {
        reset();
        dsu_rewriting=on;
        dsu_rewrite_groups=0;
        dsu_rewrite_words=dsu_rewrite_ticks=0;
        dsu_depth=depth;
        for (unsigned g=64;g<71;g++) {
            if (dsu_cache[g%DSU_LINES].tag!=g+1) assert(!dsu_demand(g,(71-g)*DSU_CHUNK));
            expect_code(g,dsu_cache[g%DSU_LINES].bytes);
        }
        assert(dsu_rewrite_words==(on ? 3 : 0) && dsu_rewrite_groups==(on ? 2 : 0));
        assert(!dsu_rewrite_ticks==!on);
        // An alias evicts the line. A second fill gives the same code again.
        assert(!dsu_demand(2,DSU_CHUNK) && !dsu_demand(66,DSU_CHUNK));
        expect_code(66,dsu_cache[2].bytes);
        // The large cache takes the finished buffer. Falling back to the
        // small one drops every tag, so nothing survives without a fill.
        dsu_select_cache(slabs);
        for (unsigned round=0;round<2;round++) for (unsigned g=64;g<71;g++) {
            uint8_t *bytes=dsu_wide_hit(g,true);
            assert(!round==!bytes);
            if (!bytes) {
                if (dsu_cache[g%DSU_LINES].tag!=g+1) assert(!dsu_demand(g,(71-g)*DSU_CHUNK));
                bytes=dsu_promote(g,(71-g)*DSU_CHUNK);
            }
            expect_code(g,bytes);
        }
        dsu_select_cache(NULL);
        assert(!dsu_demand(66,DSU_CHUNK));
        expect_code(66,dsu_cache[2].bytes);
        assert(coral_release(&port,ORIGINAL));
        // A bad digest never reaches the rewrite or a tag.
        reset();
        dsu_depth=31;
        fault=DATA_ERROR;
        uint64_t before=dsu_rewrite_words;
        assert(dsu_demand(65,3*DSU_CHUNK)==33 && dsu_rewrite_words==before);
        for (unsigned i=1;i<4;i++) assert(!dsu_cache[i].tag);
    }
    dsu_rewriting=false;
    plant=false;
    dsu_select_cache(NULL);
    free(pool);
    puts("PASS rewritten and original code through single and batched fills, both caches, eviction and a bad digest");
}
#endif

int main(void)
{
    (void)dsu_geometry;
    (void)dsu_parse_table;
    (void)coral_ufs_read;
    test_digest_choice();
    test_waits();
    test_wide();
    unsigned g[CORAL_QMAX];
    for (unsigned i=0;i<CORAL_QMAX;++i) g[i]=80+i*7;
    reset();
    assert(coral_queue_read(&port,g,0) && coral_queue_read(&port,g,32));
    assert(coral_queue_read(&port,NULL,3));
    unsigned save=g[1];
    g[1]=g[0];
    assert(coral_queue_read(&port,g,2) && !rings);
    g[1]=DSU_PAGES/DSU_GROUP;
    assert(coral_queue_read(&port,g,2) && !rings);
    g[1]=save;
    port.map.runs[0].count=16*g[1]+4;
    assert(coral_queue_read(&port,g,2) && !rings);
    port.map.runs[0].count=DSU_PAGES;
    for (unsigned n=1;n<=CORAL_QMAX;++n) {
        assert(!coral_queue_read(&port,g,n));
        assert(last_mask==(uint32_t)((1ULL<<(n+1))-2));
        for (unsigned i=0;i<n;++i) {
            model_data(dsu_sector,g[i]);
            assert(!memcmp(dsu_sector,coral_batch_data(&port,i),DSU_CHUNK));
        }
    }
    assert(coral_release(&port,ORIGINAL));
    for (unsigned i=0;i<CORAL_POOL/4;++i) assert(!dma[i]);
    // A clean reacquisition must not clear the buffer a second time.
    dma[1024]=0xdeadbeef;
    dma[CORAL_POOL/4-1]=0x4567;
    uint32_t saved=0;
    assert(coral_acquire(&port,&saved) && dma[1024]==0xdeadbeef);
    assert(!coral_queue_read(&port,g,1) && coral_release(&port,saved));
    assert(!dma[1024] && dma[CORAL_POOL/4-1]==0x4567);
    for (int f=BAD_CDB;f<=WRONG_LUN;++f) {
        reset();
        port.measure=true;
        fault=(enum fault)f;
        dsu_depth=31;
        unsigned rc=dsu_demand(2,DSU_CHUNK*4);
        assert(rc && (rings==0)==(f<=BAD_RESPONSE));
        if (f==DATA_ERROR) assert(rc==33);
        assert(!dsu_probe.stats.unique && !dsu_probe.stats.hinted && !dsu_probe.stats.repeats);
        for (unsigned i=0;i<DSU_LINES;++i) assert(!dsu_cache[i].tag);
        port.report.result=rc;
        assert(!coral_release(&port,ORIGINAL));
        if (f==STUCK || f==FOREIGN) assert(R(HC_LIST)==WORK && R(HC_DB));
        assert(!coral_acquire(&port,&saved));
    }
    reset();
    assert(!dsu_queue_check());
    assert(port.report.commands==8*CORAL_QMAX && port.report.verified==2*CORAL_QMAX);
    assert(!dsu_probe.stats.unique && !port.cleared);
    assert(dsu_bench_report && dsu_depth==31 && last_mask==2);
    dsu_available=true;
    port.measure=true;
    dsu_digest.enabled=true;
    unsigned a=dsu_join(4*DSU_CHUNK,1),b=dsu_join(68*DSU_CHUNK,1),c=dsu_join(13*DSU_CHUNK,1);
    assert(!dsu_demand(3,DSU_CHUNK+1));
    assert(last_mask==14 && dsu_cache[3].tag==4 && dsu_cache[4].tag==5 &&
           dsu_cache[13].tag==14);
    assert(dsu_batch_peak==3 && dsu_extra_groups==2);
    assert(dsu_probe.stats.unique==3 && dsu_probe.stats.hinted==1 && !dsu_probe.stats.used);
    read_span(13,13);
    assert(dsu_probe.stats.used==1);
    // Pending 4 and 68 alias the same cache line. Repeated unrelated
    // callers must not trigger alternating reads while they wait.
    for (unsigned i=20;i<32;i++) assert(!dsu_demand(i,DSU_CHUNK));
    assert(dsu_extra_groups==2 && dsu_cache[4].tag==5);
    dsu_leave(a);
    assert(!dsu_demand(32,DSU_CHUNK) && dsu_cache[4].tag==69 && dsu_extra_groups==3);
    assert(!dsu_demand(4,DSU_CHUNK) && !dsu_demand(33,DSU_CHUNK));
    assert(dsu_extra_groups==3 && dsu_cache[4].tag==5);
    a=dsu_join(36*DSU_CHUNK,1);
    assert(!dsu_demand(34,3*DSU_CHUNK) && dsu_cache[36].tag==37);
    dsu_leave(a);dsu_leave(b);dsu_leave(c);
    assert(coral_release(&port,ORIGINAL));
    for (unsigned i=0;i<DSU_LINES;i++) {
        test_cache_conflicts(4,i,false);
        test_cache_conflicts(4,i,true);
        test_cache_conflicts(31,i,false);
        test_cache_conflicts(31,i,true);
    }
    test_range_hints();
    test_alias_stride();
    test_cache_stats();
#ifdef CORAL_REWRITE
    test_rewrite();
#endif
    puts("PASS depth 1..31, reversed completions, guard/command faults, digest rejection, one scrub, demand batching, cached spans and waiting ranges");
    return 0;
}
