// SPDX-License-Identifier: MIT
// Synchronous batches on one locked Coral UFS controller. This interface
// accepts full logical groups of system_gsi, never caller-supplied LBAs.
#pragma once
#include "coral_ufs_io.h"

_Static_assert(CORAL_QMAX==31 && (CORAL_QMAX+1)*sizeof(struct trd)==1024,"UFS list");
_Static_assert(sizeof(struct ucd)+2560+4<=DSU_PAGE,"command and guard fit");
_Static_assert(CORAL_QSTRIDE==(DSU_GROUP+1)*DSU_PAGE,"inbound allocation");
_Static_assert(CORAL_POOL>=CORAL_QMAX*CORAL_QSTRIDE+4,"tail guard");

static void coral_ring_reads(struct coral_port *p,uint32_t mask);

static bool dsu_group_range(const struct coral_port *p,unsigned group,struct dsu_location *r)
{
    if (group>=DSU_PAGES/DSU_GROUP || p->report.data_first!=2482176 ||
        p->report.data_last!=31209466 || !p->report.extents || p->report.extents!=p->map.n)
        return false;
    unsigned page=0;
    if (dsu_run(&p->map,group*DSU_GROUP,DSU_GROUP,&page)!=DSU_GROUP ||
        page>DSU_DATA_PAGES-DSU_GROUP) return false;
    r->lba=p->report.data_first+page;
    r->count=DSU_GROUP;
    return r->lba+DSU_GROUP-1<=p->report.data_last && dsu_valid(*r);
}

// All slot offsets are derived here, never from the completion.
static inline const void *coral_batch_data(const struct coral_port *p,unsigned i)
{
    return (const void *)(p->dma+(i*CORAL_QSTRIDE+4096)/4);
}

static unsigned coral_queue_read(struct coral_port *p,const unsigned *groups,unsigned n)
{
    if (!n || n>CORAL_QMAX || !groups || !p->initialized || p->report.result ||
        p->report.matched!=15 || p->report.mirrors!=1 || !p->dma ||
        (p->physical&16383) || p->physical<0x80000000u || p->physical>0x84500000u-CORAL_POOL ||
        coral_reg(p,HC_CAP)!=0x1587031f || !coral_queue_is(p,p->physical) || !coral_ready(p))
        return 35;
    const uint32_t mask=(UINT32_MAX>>(CORAL_QMAX-n))&~1u;
    const uint32_t guard=0x3db1c706;
    struct trd tr;
    struct ucd uc;
    unsigned end=n*CORAL_QSTRIDE+4;
    if (p->used<end) p->used=end;
    for (unsigned i=0;i<n;++i) {
        const unsigned offset=i*CORAL_QSTRIDE;
        struct dsu_location r;
        if (!dsu_group_range(p,groups[i],&r)) return 36;
        for (unsigned j=0;j<i;++j) if (groups[i]==groups[j]) return 36;
        // Keep the firmware-style slot zero command separate. Use the
        // polled transfer flags of the HakiOS native UFS reader.
        if (!dsu_prepare(&tr,&uc,r,p->physical+offset+2560,p->physical+offset+4096)) return 37;
        tr.control=0x14000000;
        uc.command[3]=(uint8_t)(i+1);
        coral_dma_out(p->dma+8*(i+1),&tr,sizeof(tr));
        coral_dma_out(p->dma+(offset+2560)/4,&uc,sizeof(uc));
        p->dma[(offset+2560+sizeof(uc))/4]=guard^i;
        p->dma[(offset+CORAL_QSTRIDE)/4]=guard^i;
    }
    coral_fence();
    // Check every descriptor after the last write and before one doorbell.
    for (unsigned i=0;i<n;++i) {
        const unsigned offset=i*CORAL_QSTRIDE;
        struct dsu_location r;
        coral_dma_in(&tr,p->dma+8*(i+1),sizeof(tr));
        coral_dma_in(&uc,p->dma+(offset+2560)/4,sizeof(uc));
        if (!dsu_group_range(p,groups[i],&r) ||
            !dsu_slot_permitted(&tr,&uc,r,p->physical+offset+2560,p->physical+offset+4096,i+1))
            return 38;
        for (unsigned j=0;j<sizeof(uc.response);++j) if (uc.response[j]) return 38;
    }
    if (!coral_ready(p) || !coral_queue_is(p,p->physical)) return 39;
    p->report.issued=mask;
    uint64_t start=coral_ticks();
    coral_ring_reads(p,mask);
    p->report.commands+=n;
    // Slots may finish in any order. Never reuse a slot on timeout.
    for (;;) {
        uint32_t db=coral_reg(p,HC_DB);
        if (!db) break;
        if ((db&~mask) || coral_ticks()-start>=19200000u) {
            p->report.pending=db;
            p->report.hc_status=coral_reg(p,HC_HCS);
            p->report.hc_events=coral_reg(p,HC_IS);
            return 13;
        }
    }
    coral_fence();
    p->doorbell_ticks+=coral_ticks()-start;
    if (!coral_queue_is(p,p->physical) || !coral_ready(p)) return 40;
    for (unsigned i=0;i<n;++i) {
        const unsigned offset=i*CORAL_QSTRIDE;
        if (p->dma[(offset+2560+sizeof(uc))/4]!=(guard^i) ||
            p->dma[(offset+CORAL_QSTRIDE)/4]!=(guard^i)) return 41;
        coral_dma_in(&tr,p->dma+8*(i+1),sizeof(tr));
        coral_dma_in(&uc,p->dma+(offset+2560)/4,sizeof(uc));
        unsigned rc=coral_slot_completion(&tr,&uc,i+1);
        if (rc) return rc;
    }
    return 0;
}
