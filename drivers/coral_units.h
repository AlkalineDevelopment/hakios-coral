// SPDX-License-Identifier: MIT
// The modem's own partitions, read by name and never written. Its firmware is on
// logical unit 0, the four file systems with its calibration are on another unit.
// The caller holds the storage mutex and has acquired the controller.
#pragma once
#include "coral_ufs_io.h"

#define CORAL_UNITS 8u
#define CORAL_UNIT_CHUNK (DSU_GROUP*DSU_PAGE)
enum { CORAL_PART_MODEM_A, CORAL_PART_MODEM_B, CORAL_PART_ST1, CORAL_PART_ST2, CORAL_PART_FSG,
       CORAL_PART_FSC, CORAL_PARTS };
static const char *const coral_part_names[CORAL_PARTS]={"modem_a","modem_b","modemst1","modemst2","fsg","fsc"};

struct coral_units {
    struct { uint32_t first,blocks; uint8_t lun; } part[CORAL_PARTS];
    uint32_t seen,refused;              // units with a valid table, and the last soft refusal
    bool scanned;
    uint8_t bytes[CORAL_UNIT_CHUNK];
};

static int coral_part_index(const char *name)
{
    for (int i=0;i<CORAL_PARTS;i++) if (!strcmp(name,coral_part_names[i])) return i;
    return -1;
}

static int coral_part_label(const uint8_t *label)
{
    for (int i=0;i<CORAL_PARTS;i++) {
        const char *name=coral_part_names[i];
        unsigned j=0;
        while (j<36 && label[2*j]==(uint8_t)name[j] && !label[2*j+1] && name[j]) j++;
        if (j<36 && !name[j] && !label[2*j] && !label[2*j+1]) return i;
    }
    return -1;
}

// A unit that is not there, or has no table, answers with a status. Anything
// else says that the queue itself is no longer in order.
static bool coral_unit_soft(uint32_t rc) { return rc>=0x100; }

static uint32_t coral_unit_table(struct coral_port *p,struct coral_units *u)
{
    uint8_t capacity[8];
    uint32_t rc=UNIT_ATTENTION;
    for (unsigned i=0;i<3 && rc==UNIT_ATTENTION;i++) rc=coral_xfer(p,0,NULL);
    if (rc || (rc=coral_xfer(p,1,capacity))) return rc;
    const uint32_t last=coral_capacity_word(capacity);
    if (coral_capacity_word(capacity+4)!=GPT_BLOCK || last>CORAL_UFS_LAST) return 0x400;
    if ((rc=coral_xfer(p,2,u->bytes))) return rc;
    struct gpt_header h;
    struct match_result m;
    if (!primary(u->bytes,last,&h)) return 0x401;
    const struct dsu_location table={2,(h.count*GPT_ENTRY+GPT_BLOCK-1)/GPT_BLOCK};
    if ((rc=coral_transfer(p,2,u->bytes,&table))) return rc;
    if (!partitions(u->bytes,table.count*GPT_BLOCK,&h,&m)) return 0x402;
    u->seen|=1u<<p->lun;
    for (unsigned i=0;i<h.count;i++) {
        const uint8_t *e=u->bytes+i*GPT_ENTRY;
        const int k=coral_part_label(e+56);
        if (k<0 || !(dsu_u64(e) | dsu_u64(e+8))) continue;
        if (u->part[k].blocks) return 26;               // Two of one name
        u->part[k].first=dsu_u32(e+32);
        u->part[k].blocks=dsu_u32(e+40)-dsu_u32(e+32)+1;
        u->part[k].lun=p->lun;
    }
    return 0;
}

static uint32_t coral_units_scan(struct coral_port *p,struct coral_units *u)
{
    const uint32_t step=p->report.step;
    uint32_t rc=0;
    memset(u->part,0,sizeof(u->part));
    u->seen=u->refused=0;
    for (unsigned lun=0;lun<CORAL_UNITS;lun++) {
        p->lun=(uint8_t)lun;
        rc=coral_unit_table(p,u);
        if (rc && !coral_unit_soft(rc)) break;
        if (rc) u->refused=rc;
        rc=0;
    }
    p->lun=0;
    p->report.step=step;
    memset(u->bytes,0,sizeof(u->bytes));
    u->scanned=!rc;
    return rc;
}

// At most one chunk. Offset and length in bytes, inside the partition.
static uint32_t coral_unit_read(struct coral_port *p,struct coral_units *u,int part,uint64_t offset,
                                uint8_t *out,uint32_t length,uint32_t *done)
{
    *done=0;
    if (!u->scanned || part<0 || part>=CORAL_PARTS || !u->part[part].blocks) return 27;
    const uint64_t bytes=(uint64_t)u->part[part].blocks*GPT_BLOCK;
    if (!length || offset>=bytes || length>bytes-offset) return 27;
    const uint32_t skip=(uint32_t)(offset%GPT_BLOCK);
    if (length>CORAL_UNIT_CHUNK-skip) length=CORAL_UNIT_CHUNK-skip;
    const struct dsu_location r={u->part[part].first+(uint32_t)(offset/GPT_BLOCK),
                                 (skip+length+GPT_BLOCK-1)/GPT_BLOCK};
    p->lun=u->part[part].lun;
    const uint32_t rc=coral_transfer(p,2,u->bytes,&r);
    p->lun=0;
    if (rc) return rc;
    memcpy(out,u->bytes+skip,length);
    *done=length;
    return 0;
}
