// SPDX-License-Identifier: MIT
// Synchronous LUN 0 reads on an already initialized Coral controller.
// The caller owns the port and its uncached loader pages for this boot.
#pragma once
#include "coral_ufs_report.h"
#include "ufs_regs.h"
#include "request.h"
#if CORAL_DSU
#include "coral_dsu_request.h"
#define CORAL_POOL CORAL_DSU_POOL
#else
#define CORAL_POOL 16384u
#endif

struct coral_port {
    volatile uint32_t *regs;
    volatile uint32_t *dma;
    uint32_t physical;
    struct coral_ufs_report report;
    uint8_t pair[CORAL_UFS_PAIR], backup[GPT_BLOCK];
#if CORAL_DSU
    uint32_t metadata;
    uint64_t doorbell_ticks,clear_ticks,cleared;
    unsigned used;
    uint8_t lun;                // 0 but inside coral_units.h, for steps 0 to 3 and ranges
    bool initialized,measure;
    struct coral_map map;
#endif
};

// Accessors are supplied by the XNU driver or the host register model.
static uint32_t coral_reg(struct coral_port *,unsigned);
static void coral_fence(void);
static uint64_t coral_ticks(void);
static void coral_run_queue(struct coral_port *,uint32_t);
static void coral_queue_address(struct coral_port *,uint32_t);
static void coral_ring_slot_zero(struct coral_port *);

static bool coral_silent(struct coral_port *p)
{
    return !coral_reg(p,HC_DB) && !coral_reg(p,HC_TM_DB);
}

static bool coral_ready(struct coral_port *p)
{
    return coral_reg(p,HC_HCE)==1 && (coral_reg(p,HC_HCS)&15)==15 &&
        !coral_reg(p,HC_TM_RUN) && coral_silent(p);
}

static bool coral_queue_is(struct coral_port *p, uint32_t addr)
{
    return coral_reg(p,HC_RUN)==1 && coral_reg(p,HC_LIST)==addr &&
        !coral_reg(p,HC_LIST_HI) && coral_silent(p);
}

static bool coral_queue_change(struct coral_port *p,uint32_t addr)
{
    if (!coral_ready(p)) return false;
    coral_run_queue(p,0);
    if (coral_reg(p,HC_RUN) || !coral_silent(p)) return false;
    coral_queue_address(p,addr);
    if (coral_reg(p,HC_LIST)!=addr || coral_reg(p,HC_LIST_HI) || !coral_silent(p)) return false;
    coral_run_queue(p,1);
    return coral_queue_is(p,addr);
}

// Only aligned volatile words are used for the queue and descriptors.
static void coral_dma_clear(struct coral_port *p)
{
    unsigned bytes=CORAL_POOL;
#if CORAL_DSU
    // First ownership starts clean. On return, clear the complete
    // touched span once. No command may extend past that span.
    if (p->initialized) bytes=p->used;
    p->initialized=true;
    p->used=0;
    uint64_t start=p->measure && bytes ? coral_ticks() : 0;
#endif
    for (unsigned i=0;i<bytes/4;i++) p->dma[i]=0;
    coral_fence();
#if CORAL_DSU
    if (p->measure && bytes) {
        p->clear_ticks+=coral_ticks()-start;
        p->cleared+=bytes;
    }
#endif
}

static void coral_dma_out(volatile uint32_t *to,const void *from,unsigned bytes)
{
    for (unsigned i=0;i<bytes;i+=4) {
        uint32_t v;
        __builtin_memcpy(&v,(const uint8_t *)from+i,4);
        to[i/4]=v;
    }
}

static void coral_dma_in(void *to,const volatile uint32_t *from,unsigned bytes)
{
    for (unsigned i=0;i<bytes;i+=4) {
        uint32_t v=from[i/4];
        __builtin_memcpy((uint8_t *)to+i,&v,4);
    }
}

// The caller holds a mutex but stays preemptible. Read the clock before the
// doorbell on every pass. The last doorbell read then always follows the
// deadline, and a poller that lost its CPU still sees a finished command.
// Flash housekeeping can stall a read. Nonzero means the controller still
// owns the slots. Inline, so the linked timer audit sees each clock read.
#define CORAL_UFS_LIMIT (5u*19200000u)
static inline __attribute__((always_inline)) uint32_t
coral_doorbell_wait(struct coral_port *p,uint32_t mask,uint64_t start)
{
    bool late;
    uint32_t db;
    do {
        late=coral_ticks()-start>=CORAL_UFS_LIMIT;
        db=coral_reg(p,HC_DB);
        if (!db) return 0;
    } while (!late && !(db&~mask));
    p->report.issued=mask;
    p->report.pending=db;
    p->report.hc_status=coral_reg(p,HC_HCS);
    p->report.hc_events=coral_reg(p,HC_IS);
    return db;
}

static uint32_t coral_transfer(struct coral_port *p,unsigned step,uint8_t *output
#if CORAL_DSU
                               ,const struct dsu_location *range
#endif
                               )
{
    const uint32_t cmd=p->physical+1024, data=p->physical+4096, guard=0x30baf14a;
    struct trd tr;
    struct ucd uc;
    unsigned bytes=step==0 ? 0 : step==1 ? 8 : GPT_BLOCK;
    unsigned sentinel=2048;
#if CORAL_DSU
    if (range) {
        if (step!=2 || !output || !dsu_valid(*range)) return 25;
        bytes=range->count*GPT_BLOCK;
        sentinel=1024+bytes/4;
    } else
#endif
    p->report.step=step;
#if CORAL_DSU
    if (p->lun>7 || (p->lun && step>3)) return 25;
#endif
    if (step>8 || (step>=4 && (p->report.last!=CORAL_UFS_LAST ||
        p->report.size!=GPT_BLOCK || p->report.matched!=15)) || !coral_queue_is(p,p->physical) || !coral_ready(p)) return 10;
#if CORAL_DSU
    if (range) {
        if (!dsu_prepare(&tr,&uc,*range,cmd,data)) return 11;
    } else
#endif
    {
        if (!prepare_request(&tr,&uc,step,cmd,data)) return 11;
        coral_dma_clear(p);
    }
#if CORAL_DSU
    uc.command[2]=p->lun;
    if (p->used<(sentinel+1)*4) p->used=(sentinel+1)*4;
#endif
    coral_dma_out(p->dma,&tr,sizeof(tr));
    coral_dma_out(p->dma+256,&uc,sizeof(uc));
    p->dma[256+sizeof(uc)/4]=guard;
    p->dma[sentinel]=guard;
    coral_fence();
    coral_dma_in(&tr,p->dma,sizeof(tr));
    coral_dma_in(&uc,p->dma+256,sizeof(uc));
    bool valid;
#if CORAL_DSU
    // The checks below want zero there.
    if (uc.command[2]!=p->lun) return 12;
    uc.command[2]=0;
    if (range) valid=dsu_permitted(&tr,&uc,*range,cmd,data);
    else
#endif
    valid=permitted(&tr,&uc,step,cmd,data);
    if (!valid || !coral_ready(p) ||
        !coral_queue_is(p,p->physical)) return 12;

    uint64_t start=coral_ticks();
    coral_ring_slot_zero(p);
    p->report.commands++;
    if (coral_doorbell_wait(p,1,start)) return 13;
    coral_fence();
#if CORAL_DSU
    if (range) p->doorbell_ticks+=coral_ticks()-start;
#endif
    if (!coral_queue_is(p,p->physical) || p->dma[256+sizeof(uc)/4]!=guard ||
        p->dma[sentinel]!=guard) return 14;
    coral_dma_in(&tr,p->dma,sizeof(tr));
    coral_dma_in(&uc,p->dma+256,sizeof(uc));
#if CORAL_DSU
    if (!(tr.status&255)) {
        if (uc.response[2]!=p->lun) return 15;
        uc.response[2]=0;
    }
#endif
    uint32_t rc=completion(&tr,&uc,step);
    if (!rc && step) {
#if CORAL_DSU
        // Ordinary non-cacheable data after DMA completion and dsb sy.
        // The exact request length never crosses the trailing canary.
        if (range) memcpy(output,(const void *)(p->dma+1024),bytes);
        else
#endif
        coral_dma_in(output,p->dma+1024,bytes);
    }
    return rc;
}

static uint32_t coral_xfer(struct coral_port *p,unsigned step,uint8_t *output)
{
#if CORAL_DSU
    return coral_transfer(p,step,output,NULL);
#else
    return coral_transfer(p,step,output);
#endif
}

static uint32_t coral_capacity_word(const uint8_t *b)
{
    return (uint32_t)b[0]<<24 | (uint32_t)b[1]<<16 | (uint32_t)b[2]<<8 | b[3];
}

static uint32_t coral_read_pair(struct coral_port *p)
{
    uint8_t capacity[8];
    uint32_t rc=coral_xfer(p,0,NULL);
    if (rc==UNIT_ATTENTION) rc=coral_xfer(p,0,NULL);
    if (rc || (rc=coral_xfer(p,1,capacity))) return rc;
    p->report.last=coral_capacity_word(capacity);
    p->report.size=coral_capacity_word(capacity+4);
    if (p->report.last!=CORAL_UFS_LAST || p->report.size!=GPT_BLOCK) return 17;
    if ((rc=coral_xfer(p,2,p->pair))) return rc;
    struct gpt_header h;
    if (!primary(p->pair,CORAL_UFS_LAST,&h) || h.count>GPT_BLOCK/GPT_ENTRY) return 18;
    if ((rc=coral_xfer(p,3,p->pair+GPT_BLOCK))) return rc;
    struct match_result m;
    if (!partitions(p->pair+GPT_BLOCK,GPT_BLOCK,&h,&m)) return 20;
    p->report.matched=m.matched;
    if (m.used!=15 || m.matched!=15 || m.mismatched) return 21;
    const uint8_t *data=p->pair+GPT_BLOCK+14*GPT_ENTRY;
    // partitions() has already bounded the 64-bit LBAs by the 32-bit disk size.
    p->report.slots=h.count;
    p->report.usable_last=h.last;
    p->report.data_first=(uint32_t)data[32] | (uint32_t)data[33]<<8 |
        (uint32_t)data[34]<<16 | (uint32_t)data[35]<<24;
    p->report.data_last=p->report.data_first+m.data_blocks-1;
    if ((rc=coral_xfer(p,4,p->backup))) return rc;
    uint32_t entries=0;
    if (!backup_entries(p->pair,p->backup,CORAL_UFS_LAST,&entries)) return 23;
    p->report.backup_gap=CORAL_UFS_LAST-entries;
    if ((rc=coral_xfer(p,4+p->report.backup_gap,p->backup))) return rc;
    if (memcmp(p->pair+GPT_BLOCK,p->backup,h.count*GPT_ENTRY)) return 24;
    static const uint8_t zero[GPT_ENTRY];
    p->report.blank16=!memcmp(data+GPT_ENTRY,zero,GPT_ENTRY) &&
        !memcmp(p->backup+15*GPT_ENTRY,zero,GPT_ENTRY);
#if CORAL_DSU
    p->metadata=dsu_u32(p->pair+GPT_BLOCK+10*GPT_ENTRY+32);
#endif
    p->report.mirrors++;
    return 0;
}

// A failure poisons all further requests until reset. Do not touch DMA
// space or change the list on timeout, a busy doorbell or lost ownership.
static bool coral_acquire(struct coral_port *p,uint32_t *saved)
{
    struct coral_ufs_report *r=&p->report;
    if (r->result || r->rounds>=CORAL_UFS_ROUNDS) return false;
    r->result=1;

    if (!p->regs || !p->dma || p->physical<0x80000000u || p->physical>0x84500000u-CORAL_POOL ||
        (p->physical&16383) || coral_reg(p,HC_CAP)!=0x1587031f ||
        coral_reg(p,HC_VER)!=0x300 || !coral_ready(p)) return false;
    uint32_t original=coral_reg(p,HC_LIST);
    if (!original || (original&1023) || (original>=p->physical && original-p->physical<CORAL_POOL) ||
        !coral_queue_is(p,original) || !coral_ready(p)) return false;
    coral_dma_clear(p);
    r->result=2;
    if (!coral_queue_change(p,p->physical)) return false;
    *saved=original;
    r->result=0;
    return true;
}

// The controller can still own memory, or be inside a link change.
static bool coral_quarantined(uint32_t result)
{
    return result==13 || (result>=CORAL_LINK_UIC && result<=CORAL_LINK_READBACK);
}

static bool coral_release(struct coral_port *p,uint32_t original)
{
    struct coral_ufs_report *r=&p->report;
    if (!coral_quarantined(r->result) && coral_queue_is(p,p->physical) && coral_ready(p) &&
        coral_queue_change(p,original)) {
        ++r->restored;
        coral_dma_clear(p);
    } else if (!r->result) r->result=22;
    if (r->result) return false;
    return true;
}

static bool coral_ufs_read(struct coral_port *p)
{
    uint32_t original;
    if (!coral_acquire(p,&original)) return false;
    p->report.matched=0;
    p->report.result=coral_read_pair(p);
    if (!coral_release(p,original)) return false;
    ++p->report.rounds;
    return true;
}
