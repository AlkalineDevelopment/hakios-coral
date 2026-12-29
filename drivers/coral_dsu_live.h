// SPDX-License-Identifier: MIT
// Read only the live ext4 namespace in the 16 MiB Android metadata partition.
// A stale liblp buffer in its journal or a deleted file cannot confer write
// authority. Reject dirty filesystems, indirect paths and unallocated inodes.
#pragma once
#include "coral_data_map.h"

struct coral_meta_inode {
    unsigned size;
    uint8_t extent[60];
};
static struct coral_map coral_data_map;
static uint32_t meta_table,meta_inodes,meta_isize;
static uint8_t meta_alloc[DSU_PAGE],meta_nodes[DSU_PAGE];

static inline unsigned meta_u16(const uint8_t *p) { return p[0] | p[1]<<8; }

static inline bool meta_used(unsigned block)
{
    return block && block<4096 && (meta_alloc[block/8]&(1u<<(block%8)));
}

static bool meta_inode(unsigned ino,bool dir,struct coral_meta_inode *out)
{
    if (!ino || ino>meta_inodes || !(meta_nodes[(ino-1)/8]&(1u<<((ino-1)%8)))) return false;
    unsigned pos=(ino-1)*meta_isize,block=meta_table+pos/DSU_PAGE;
    if (!meta_used(block) || dsu_metadata(block,1,dsu_sector)) return false;
    const uint8_t *p=dsu_sector+pos%DSU_PAGE;
    if ((meta_u16(p)&0170000)!=(dir ? 0040000u : 0100000u) || !meta_u16(p+26) ||
        dsu_u32(p+20) || dsu_u32(p+108) || (dsu_u32(p+32)&0x10080800)!=0x80000) return false;
    out->size=dsu_u32(p+4);
    memcpy(out->extent,p+40,60);
    return out->size && out->size<=DSU_TABLE_ROOM+DSU_PAGE;
}

// These directories fit one leaf. The map may have more than four
// extents. Follow at most one level of the extent tree and reject holes.
static bool meta_read(const struct coral_meta_inode *file,unsigned page,uint8_t *dst)
{
    const uint8_t *p=file->extent;
    for (unsigned level=0;level<2;++level) {
        unsigned n=meta_u16(p+2),depth=meta_u16(p+6);
        if (meta_u16(p)!=0xf30a || !n || n>(level ? 340u : 4u) || depth>1-level ||
            n>meta_u16(p+4) || page>=((file->size+4095)/4096)) return false;
        const uint8_t *e=p+12;
        if (dsu_u32(e)>page) return false;
        for (unsigned i=1;i<n && dsu_u32(e+12)<=page;i++) e+=12;
        if (depth) {
            uint32_t index=dsu_u32(e+4);
            if (meta_u16(e+8) || !meta_used(index) || dsu_metadata(index,1,dsu_sector)) return false;
            p=dsu_sector;
            continue;
        }
        uint32_t off=page-dsu_u32(e),start=dsu_u32(e+8),len=meta_u16(e+4);
        if (meta_u16(e+6) || start>=4096 || len>4096-start || off>=len || !meta_used(start+off))
            return false;
        return !dsu_metadata(start+off,1,dst);
    }
    return false;
}

static unsigned meta_child(unsigned parent,const char *name)
{
    struct coral_meta_inode dir;
    if (!meta_inode(parent,true,&dir) || (dir.size%4096) || dir.size>16*4096) return 0;
    unsigned hit=0;
    for (unsigned i=0;i<dir.size/4096;++i) {
        if (!meta_read(&dir,i,dsu_sector)) return 0;
        for (unsigned off=0;off<4096;) {
            const uint8_t *ent=dsu_sector+off;
            if (off>4096-8) return 0;
            unsigned len=meta_u16(ent+4);
            if (len<8 || (len&3) || len>4096-off || ent[6]>len-8) return 0;
            if (dsu_u32(ent) && ent[6]==strlen(name) && !memcmp(ent+8,name,ent[6])) {
                if (hit) return 0;
                hit=dsu_u32(ent);
            }
            off+=len;
        }
    }
    return hit;
}

static bool meta_value(unsigned dir,const char *file,const char *want)
{
    struct coral_meta_inode node;
    return meta_inode(meta_child(dir,file),false,&node) && node.size==strlen(want) &&
        meta_read(&node,0,dsu_sector) && !memcmp(dsu_sector,want,node.size);
}

static unsigned coral_live_maps(void)
{
    if (dsu_metadata(0,1,dsu_sector)) return 50;
    const uint8_t *s=dsu_sector+1024;
    // Single group, 4 KiB blocks. No recovery, meta_bg, bigalloc or orphan list.
    if (meta_u16(s+56)!=0xef53 || meta_u16(s+58)!=1 || dsu_u32(s+4)!=4096 ||
        dsu_u32(s+20) || dsu_u32(s+24)!=2 || dsu_u32(s+32)<4096 ||
        (dsu_u32(s+96)&(4|16)) || (dsu_u32(s+100)&0x200) || dsu_u32(s+232) ||
        ((dsu_u32(s+96)&128) && dsu_u32(s+336))) return 51;
    meta_isize=meta_u16(s+88);
    meta_inodes=dsu_u32(s);
    if (!meta_inodes || meta_inodes>32768 || dsu_u32(s+40)<meta_inodes ||
        (meta_isize!=128 && meta_isize!=256 && meta_isize!=512)) return 52;
    if (dsu_metadata(1,1,dsu_sector)) return 53;
    unsigned bm=dsu_u32(dsu_sector),im=dsu_u32(dsu_sector+4);
    meta_table=dsu_u32(dsu_sector+8);
    if (bm<2 || im<2 || meta_table<2 || meta_table>=4096 || bm==im ||
        dsu_metadata(bm,1,meta_alloc) || !meta_used(bm) || !meta_used(im) ||
        !meta_used(meta_table) || dsu_metadata(im,1,meta_nodes)) return 53;
    unsigned gsi=meta_child(2,"gsi"),dsu=meta_child(gsi,"dsu");
    if (!dsu || !meta_value(dsu,"active","dsu")) return 54;
    if (!meta_value(dsu,"install_status","disabled")) return 55;
    unsigned slot=meta_child(dsu,"dsu");
    if (!slot || !meta_value(slot,"complete","OK")) return 56;
    if (!meta_value(slot,"install_dir","/data/gsi/dsu/dsu/") &&
        !meta_value(slot,"install_dir","/data/gsi/dsu/")) return 57;
    struct coral_meta_inode file;
    if (!meta_inode(meta_child(slot,"lp_metadata"),false,&file) || file.size<=DSU_PAGE ||
        !meta_read(&file,0,dsu_sector) || !dsu_geometry(dsu_sector)) return 58;
    for (unsigned page=1;page*DSU_PAGE<file.size;++page)
        if (!meta_read(&file,page,dsu_window+(page-1)*DSU_PAGE)) return 59;
    return coral_var_maps(dsu_window,file.size-DSU_PAGE,&port.map,&coral_data_map);
}
