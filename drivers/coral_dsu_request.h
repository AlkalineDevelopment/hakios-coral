// SPDX-License-Identifier: MIT
#pragma once
#include "coral_dsu.h"
#include "request.h"

// Build only READ(10) in the same aligned slot as the metadata commands.
// The address must come from dsu_location(), never a raw I/O interface.
struct dsu_location { uint32_t lba, count; };

static inline bool dsu_valid(struct dsu_location r)
{
    return r.lba>1 && r.count && r.count<=DSU_GROUP && r.lba<CORAL_UFS_LAST-4 &&
           r.count<=CORAL_UFS_LAST-4-r.lba;
}

static inline bool dsu_prepare(struct trd *tr,struct ucd *uc,struct dsu_location r,
                               uintptr_t cmd,uintptr_t data)
{
    if (!dsu_valid(r) || !prepare_request(tr,uc,2,cmd,data) ||
        data>UINT32_MAX-r.count*DSU_PAGE) return false;
    uint8_t *b=uc->command;
    const uint32_t bytes=r.count*DSU_PAGE;
    b[13]=(uint8_t)(bytes>>16);
    b[14]=(uint8_t)(bytes>>8);
    for (unsigned j=0;j<4;++j) b[18+j]=(uint8_t)(r.lba>>(24-j*8));
    b[24]=(uint8_t)r.count;
    uc->last_byte=bytes-1;
    return true;
}

static inline bool dsu_slot_permitted(const struct trd *tr,const struct ucd *uc,struct dsu_location r,
                                      uintptr_t cmd,uintptr_t data,unsigned tag)
{
    if (!tag || tag>31 || !dsu_valid(r) || data>UINT32_MAX-r.count*DSU_PAGE || !cmd || cmd>UINT32_MAX-sizeof(*uc) ||
        !data || (data&4095) || (cmd&127) ||
        !(cmd+sizeof(*uc)<=data || data+r.count*DSU_PAGE<=cmd)) return false;
    const uint8_t *p=uc->command;
    uint32_t expected=(cmd&4095u)==2560u ? 0x14000000u : 0x15000000u;
    if (tr->control!=expected || tr->reserved || tr->status!=15 || tr->reserved2 ||
        tr->ucd_lo!=cmd || tr->ucd_hi || tr->response!=0x00800080 || tr->prdt!=0x01000001 ||
        uc->data_lo!=data || uc->data_hi || uc->reserved || uc->last_byte!=r.count*4096-1 ||
        p[0]!=1 || p[1]!=0x40 || p[2] || p[3]!=tag || p[16]!=0x28 || p[24]!=r.count) return false;
    uint32_t address=(uint32_t)p[18]<<24 | (uint32_t)p[19]<<16 | (uint32_t)p[20]<<8 | p[21];
    if (address!=r.lba || (p[13]*65536u+p[14]*256u)!=4096*r.count) return false;
    for (unsigned i=4;i<512;i++)
        if (i!=13 && i!=14 && i!=16 && (i<18 || i>21) && i!=24 && p[i]) return false;
    return true;
}

static inline bool dsu_permitted(const struct trd *tr,const struct ucd *uc,struct dsu_location r,
                                 uintptr_t cmd,uintptr_t data)
{
    return dsu_slot_permitted(tr,uc,r,cmd,data,3);
}
