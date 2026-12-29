// SPDX-License-Identifier: MIT
// One boot-specific Android DSU allocation. No sectors outside userdata_gsi
// can be submitted as a write. The first page belongs to the owner record.
#pragma once
#include "coral_dsu.h"

#define CORAL_VAR_PAGES 524288u
#define CORAL_VAR_FIRST 2482176u
#define CORAL_VAR_BLOCKS (CORAL_VAR_PAGES-1u)
#define CORAL_VAR_BYTES ((uint64_t)CORAL_VAR_BLOCKS*DSU_PAGE)

static bool coral_var_name(const uint8_t *field,const char *name)
{
    size_t n=strlen(name);
    if (n>=36 || memcmp(field,name,n)) return false;
    for (size_t i=n;i<36;i++) if (field[i]) return false;
    return true;
}

static bool coral_var_overlap(const struct coral_map *m,struct coral_extent r)
{
    for (unsigned j=0;j<m->n;j++) {
        struct coral_extent a=m->runs[j];
        if (a.physical<r.physical+r.count && r.physical<a.physical+a.count) return true;
    }
    return false;
}

// First validate the entire table, its checksums and the system disk using
// the existing reader. This profile admits exactly these two allocations.
static unsigned coral_var_maps(const uint8_t *h,size_t room,struct coral_map *system,
                               struct coral_map *data)
{
    data->n=0;
    unsigned rc=dsu_parse_table(h,room,system);
    if (rc) return 60+rc;
    const uint8_t *t=h+dsu_u32(h+8),*p=t,*s=t+52;
    if (dsu_u32(h+84)!=2) return 73;
    if (coral_var_name(p,"system_gsi")) { p=t+52; s=t; }
    if (!coral_var_name(s,"system_gsi") || dsu_u32(s+36)!=1 ||
        !coral_var_name(p,"userdata_gsi") || dsu_u32(p+36) ||
        dsu_u32(p+48)>=dsu_u32(h+108)) return 74;
    const uint8_t *ext=t+dsu_u32(h+92),*dev=t+dsu_u32(h+116);
    unsigned total=dsu_u32(h+96),first=dsu_u32(p+40),n=dsu_u32(p+44);
    if (!n || n>DSU_MAX || first>total || n>total-first || n+system->n!=total ||
        (first ? first!=system->n || dsu_u32(s+40) : dsu_u32(s+40)!=n)) return 75;
    // The block-device name is resolved by Android's libfiemap.
    if (!coral_var_name(dev+24,"userdata") && !coral_var_name(dev+24,"sda15")) return 76;
    uint32_t done=0;
    for (unsigned i=0;i<n;++i) {
        const uint8_t *e=ext+(first+i)*24;
        uint64_t count=dsu_u64(e),sector=dsu_u64(e+12);
        if (dsu_u32(e+8) || dsu_u32(e+20) || !count || !sector || ((sector|count)&7) ||
            sector<dsu_u64(dev) || sector/8>=DSU_DATA_PAGES ||
            count/8>DSU_DATA_PAGES-sector/8 || count/8>CORAL_VAR_PAGES-done) {
            data->n=0;
            return 77;
        }
        struct coral_extent r={done,(uint32_t)(sector/8),(uint32_t)(count/8)};
        if (coral_var_overlap(system,r) || coral_var_overlap(data,r)) {
            data->n=0;
            return 78;
        }
        data->runs[data->n++]=r;
        done+=r.count;
    }
    if (done!=CORAL_VAR_PAGES) { data->n=0; return 79; }
    return 0;
}

static inline unsigned coral_var_run(const struct coral_map *map,uint32_t logical,
                                     unsigned wanted,uint32_t *lba)
{
    if (logical>=CORAL_VAR_PAGES || wanted>CORAL_VAR_PAGES-logical) return 0;
    uint32_t physical=0;
    unsigned n=dsu_run(map,logical,wanted,&physical);
    if (!n || !physical || physical>=DSU_DATA_PAGES || n>DSU_DATA_PAGES-physical) return 0;
    *lba=CORAL_VAR_FIRST+physical;
    return n;
}
