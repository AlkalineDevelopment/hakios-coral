// SPDX-License-Identifier: MIT
// Private command grammar for the single DSU Data device. LUN 0 only.
#pragma once
#include "coral_data_map.h"
#include "coral_dsu_request.h"

static inline bool coral_var_prepare(struct trd *tr,struct ucd *uc,const struct coral_map *map,
                                     unsigned page,unsigned n,uint32_t cmd,uint32_t data)
{
    // A zero-length request means SYNCHRONIZE CACHE(10), never a write.
    if (!n) {
        if (page || !map->n || !cmd || (cmd&127)) return false;
        memset(tr,0,sizeof(*tr));
        memset(uc,0,sizeof(*uc));
        tr->control=0x11000000u;
        tr->status=15;
        tr->ucd_lo=cmd;
        tr->response=0x00800080;
        uc->command[0]=1;
        uc->command[3]=3;
        uc->command[16]=0x35;
        return true;
    }
    struct dsu_location r={.count=n};
    if (coral_var_run(map,page,n,&r.lba)!=n || !dsu_prepare(tr,uc,r,cmd,data)) return false;
    tr->control=0x13000000u;
    uc->command[1]=0x20;
    uc->command[16]=0x2a;
    return true;
}

// Independently decode the actual DMA descriptor immediately before issue.
// A request may never cross an extent, or reach the reserved first page
// via the mounted block device.
static bool coral_var_allowed(const struct trd *tr,const struct ucd *uc,
    const struct coral_map *map,unsigned page,unsigned n,uint32_t cmd,uint32_t data,bool owner)
{
    const uint8_t *b=uc->command;
    if (!map->n || map->n>DSU_MAX || !cmd || (cmd&4095)!=1024 ||
        cmd>UINT32_MAX-3072 || data!=cmd+3072 || data>UINT32_MAX-DSU_GROUP*4096 ||
        tr->reserved || tr->status!=15 || tr->reserved2 || tr->ucd_lo!=cmd || tr->ucd_hi ||
        tr->response!=0x00800080 || b[0]!=1 || b[2] || b[3]!=3 ||
        uc->data_hi || uc->reserved) return false;
    if (!n) {
        if (page || owner || tr->control!=0x11000000 || tr->prdt || uc->data_lo ||
            uc->last_byte || b[1] || b[16]!=0x35) return false;
    } else {
        if (n>DSU_GROUP || (owner ? page!=0 || n!=1 : page==0) ||
            page>=CORAL_VAR_PAGES || n>CORAL_VAR_PAGES-page) return false;
        uint32_t lba;
        if (coral_var_run(map,page,n,&lba)!=n || lba<CORAL_VAR_FIRST ||
            lba>CORAL_VAR_FIRST+DSU_DATA_PAGES-n) return false;
        uint32_t address=(uint32_t)b[18]<<24 | (uint32_t)b[19]<<16 | (uint32_t)b[20]<<8 | b[21];
        if (address!=lba || tr->control!=0x13000000 || tr->prdt!=0x01000001 ||
            uc->data_lo!=data || uc->last_byte!=n*4096-1 || b[1]!=0x20 ||
            b[16]!=0x2a || b[24]!=n || (b[13]*65536u+b[14]*256u)!=n*4096) return false;
    }
    for (unsigned i=4;i<sizeof(uc->command);i++) {
        if (i==16 || (n && (i==13 || i==14 || (i>=18 && i<=21) || i==24))) continue;
        if (b[i]) return false;
    }
    return true;
}
