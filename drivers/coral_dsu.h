// SPDX-License-Identifier: MIT
// Android 13 liblp image-file format. Only an unambiguous, complete
// system_gsi on the measured userdata device can supply system bytes.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "coral_disk_size.h"

#define DSU_GROUP 16u
#define DSU_MAX 4096u
#define DSU_TABLE_ROOM (256u*1024u)
#define DSU_MAGIC 0x616c4467u
#define DSU_DATA_PAGES 28727291u
#define DSU_PAGE 4096u

struct coral_extent { uint32_t logical, physical, count; };
struct coral_map {
    uint32_t n;
    struct coral_extent runs[DSU_MAX];
};

// Unaligned little-endian fields, including 64-bit sector offsets.
static inline uint32_t dsu_u32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static inline uint64_t dsu_u64(const uint8_t *p)
{
    return dsu_u32(p) | (uint64_t)dsu_u32(p+4)<<32;
}

static void dsu_hash(const uint8_t *,size_t,uint8_t [32]);

static bool dsu_check_header(const uint8_t *p,unsigned len,unsigned offset)
{
    uint8_t copy[256],expected[32];
    if (len>sizeof(copy) || offset>len || len-offset<32) return false;
    memcpy(copy,p,len);
    memset(copy+offset,0,32);
    dsu_hash(copy,len,expected);
    return !memcmp(expected,p+offset,32);
}

static bool dsu_geometry(const uint8_t *g)
{
    return dsu_u32(g)==DSU_MAGIC && dsu_u32(g+4)==52 &&
        dsu_u32(g+40)==DSU_TABLE_ROOM && dsu_u32(g+44)==1 &&
        dsu_u32(g+48)==DSU_PAGE && dsu_check_header(g,52,8);
}

// Only canonical serialized tables from liblp. No overlap, padding,
// unknown entry sizes, virtual targets or references to another device.
static unsigned dsu_parse_table(const uint8_t *h,size_t room,struct coral_map *out)
{
    out->n=0;
    if (room<128 || dsu_u32(h)!=0x414c5030 || h[4]!=10 || h[5] || h[6]>2 || h[7]) return 1;
    unsigned hs=dsu_u32(h+8),bytes=dsu_u32(h+44);
    if (hs!=(h[6]==2 ? 256u : 128u) || hs>room || bytes>room-hs ||
        bytes>DSU_TABLE_ROOM-hs || !dsu_check_header(h,hs,12)) return 2;
    const uint8_t *t=h+hs;
    uint8_t sha[32];
    dsu_hash(t,bytes,sha);
    if (memcmp(sha,h+48,32)) return 3;
    const unsigned widths[]={52,24,48,64};
    unsigned counts[4],pos=0;
    const uint8_t *table[4];
    for (unsigned i=0;i<4;i++) {
        const uint8_t *d=h+80+12*i;
        counts[i]=dsu_u32(d+4);
        if (dsu_u32(d)!=pos || dsu_u32(d+8)!=widths[i] || !counts[i] ||
            counts[i]>(bytes-pos)/widths[i]) return 4;
        table[i]=t+pos;
        pos+=counts[i]*widths[i];
    }
    if (pos!=bytes || counts[3]!=1 || counts[0]>64) return 5;
    const uint8_t *dev=table[3];
    if (dsu_u64(dev+16)!=(uint64_t)DSU_DATA_PAGES*DSU_PAGE || dsu_u32(dev+60)) return 6;
    const uint8_t *system=NULL;
    for (unsigned i=0;i<counts[0];++i) {
        const uint8_t *p=table[0]+52*i;
        if (memcmp(p,"system_gsi",11)) continue;
        if (system) return 7;
        system=p;
    }
    if (!system) return 8;
    unsigned begin=dsu_u32(system+40),n=dsu_u32(system+44);
    if (!(dsu_u32(system+36)&1) || dsu_u32(system+48)>=counts[2] ||
        !n || n>DSU_MAX || begin>counts[1] || n>counts[1]-begin) return 9;
    uint32_t done=0;
    for (unsigned i=0;i<n;++i) {
        const uint8_t *e=table[1]+(begin+i)*24;
        uint64_t count=dsu_u64(e),sector=dsu_u64(e+12);
        if (dsu_u32(e+8) || dsu_u32(e+20) || !count || !sector || ((sector|count)&7) ||
            sector<dsu_u64(dev) || sector/8>=DSU_DATA_PAGES ||
            count/8>DSU_DATA_PAGES-sector/8 || count/8>DSU_PAGES-done) return 10;
        struct coral_extent r={done,(uint32_t)(sector/8),(uint32_t)(count/8)};
        for (unsigned j=0;j<i;++j) {
            struct coral_extent a=out->runs[j];
            if (a.physical<r.physical+r.count && r.physical<a.physical+a.count) return 11;
        }
        out->runs[i]=r;
        done+=r.count;
    }
    if (done!=DSU_PAGES) return 12;
    out->n=n;
    return 0;
}

// Return a run up to the end of this extent. Never combine non-contiguous
// extents or round a request outwards to include another file.
static unsigned dsu_run(const struct coral_map *map,uint32_t logical,unsigned wanted,uint32_t *physical)
{
    if (!map->n || map->n>DSU_MAX || logical>=DSU_PAGES ||
        !wanted || wanted>DSU_PAGES-logical) return 0;
    unsigned lo=0,hi=map->n;
    while (lo+1<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (map->runs[mid].logical<=logical) lo=mid;
        else hi=mid;
    }
    struct coral_extent r=map->runs[lo];
    uint32_t delta=logical-r.logical;
    if (delta>=r.count || r.physical>=DSU_DATA_PAGES || r.count>DSU_DATA_PAGES-r.physical) return 0;
    *physical=r.physical+delta;
    return wanted<r.count-delta ? wanted : r.count-delta;
}
