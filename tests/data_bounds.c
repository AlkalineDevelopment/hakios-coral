// SPDX-License-Identifier: MIT
// Device safety only. No live media. Only fresh, live, disjoint DSU
// metadata may authorize a write, and every issued DMA bit is checked.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <CommonCrypto/CommonDigest.h>
#include "../drivers/coral_data_request.h"

static void dsu_hash(const uint8_t *p,size_t n,uint8_t out[32])
{
    CC_SHA256(p,(CC_LONG)n,out);
}

static uint8_t disk[24][4096],dsu_sector[65536],dsu_window[DSU_TABLE_ROOM];
static struct { struct coral_map map; } port;
static unsigned dsu_metadata(unsigned page,unsigned n,uint8_t *out)
{
    if (page>=24 || n!=1) return 26;
    memcpy(out,disk[page],4096);
    return 0;
}
#include "../drivers/coral_dsu_live.h"
static void u16(uint8_t *p,uint16_t v) { memcpy(p,&v,2); }
static void u32(uint8_t *p,uint32_t v) { memcpy(p,&v,4); }
static void u64(uint8_t *p,uint64_t v) { memcpy(p,&v,8); }
static void inode(unsigned ino,unsigned first,unsigned size,bool dir)
{
    uint8_t *i=disk[4]+(ino-1)*256;
    u16(i,dir?0040700:0100600); u32(i+4,size); u16(i+26,1);
    u32(i+32,0x80000); u16(i+40,0xf30a); u16(i+42,1); u16(i+44,4);
    u16(i+56,(size+4095)/4096); u32(i+60,first);
}
static void entry(unsigned dir,unsigned slot,unsigned ino,const char *name,const char *value,int last)
{
    uint8_t *e=disk[dir]+slot*64;
    u32(e,ino); u16(e+4,last?4096-slot*64:64); e[6]=(uint8_t)strlen(name);
    memcpy(e+8,name,e[6]);
    if (value) {
        inode(ino,ino+4,(unsigned)strlen(value),false);
        memcpy(disk[ino+4],value,strlen(value));
    }
}
static void seal(void)
{
    uint8_t *h=disk[15];
    dsu_hash(h+256,312,h+48);
    memset(h+12,0,32);dsu_hash(h,256,h+12);
}
static void layout(void)
{
    uint8_t *s=disk[0]+1024;
    u32(s,4096); u32(s+4,4096); u32(s+24,2); u32(s+32,32768);
    u32(s+40,4096); u16(s+56,0xef53);u16(s+58,1);u16(s+88,256);
    u32(disk[1],2);u32(disk[1]+4,3);u32(disk[1]+8,4);
    memset(disk[2],255,3);memset(disk[3],255,2);
    for (unsigned i=2;i<=5;i++) inode(i,i+4,4096,true);
    entry(6,0,3,"gsi",NULL,1); entry(7,0,4,"dsu",NULL,1);
    entry(8,0,5,"dsu",NULL,0); entry(8,1,6,"active","dsu",0);
    entry(8,2,7,"install_status","disabled",1);
    entry(9,0,8,"complete","OK",0);entry(9,1,9,"install_dir","/data/gsi/dsu/dsu/",0);
    entry(9,2,10,"lp_metadata",NULL,1);inode(10,14,4096+256+312,false);
    uint8_t *g=disk[14],*h=disk[15],*t=h+256;
    u32(g,DSU_MAGIC);u32(g+4,52);u32(g+40,DSU_TABLE_ROOM);u32(g+44,1);u32(g+48,4096);
    dsu_hash(g,52,g+8);
    u32(h,0x414c5030);u16(h+4,10);u16(h+6,2);u32(h+8,256);u32(h+44,312);
    uint32_t desc[]={0,2,52,104,4,24,200,1,48,248,1,64};
    memcpy(h+80,desc,sizeof(desc));
    memcpy(t,"system_gsi",11);u32(t+36,1);u32(t+44,2);
    memcpy(t+52,"userdata_gsi",13);u32(t+92,2);u32(t+96,2);
    uint32_t first[]={5000,7000,5000000,6000000},n[]={7,DSU_PAGES-7,9,CORAL_VAR_PAGES-9};
    for (unsigned i=0;i<4;i++) {
        u64(t+104+i*24,8*n[i]);u64(t+116+i*24,8*first[i]);
    }
    u64(t+248,2048);u64(t+264,(uint64_t)DSU_DATA_PAGES*4096);memcpy(t+272,"userdata",9);
    seal();
}
static void command(unsigned page,unsigned n,bool owner)
{
    struct trd tr;
    struct ucd uc;
    uint32_t cmd=0x80094400,data=0x80095000;
    struct coral_map *m=&coral_data_map;
    assert(coral_var_prepare(&tr,&uc,m,page,n,cmd,data));
    assert(coral_var_allowed(&tr,&uc,m,page,n,cmd,data,owner));
    assert(!coral_var_allowed(&tr,&uc,m,page,n,cmd,data,!owner));
    assert(!coral_var_allowed(&tr,&uc,m,page+1,n,cmd,data,owner));
    for (unsigned i=0;i<sizeof(tr)+sizeof(uc);i++) {
        if (i>=sizeof(tr)+512 && i<sizeof(tr)+1024) continue;
        uint8_t *p=i<sizeof(tr)?(uint8_t *)&tr+i:(uint8_t *)&uc+(i-sizeof(tr));
        for (unsigned bit=0;bit<8;++bit) {
            *p^=1u<<bit;
            assert(!coral_var_allowed(&tr,&uc,m,page,n,cmd,data,owner));
            *p^=1u<<bit;
        }
    }
}

int main(void)
{
    layout();
    assert(!coral_live_maps());
    uint8_t *t=disk[15]+256;
    // The same valid table is present, but no longer reachable as a live file.
    disk[9][128+8]^=1; assert(coral_live_maps());disk[9][128+8]^=1;
    disk[11][0]^=1;assert(coral_live_maps());disk[11][0]^=1;
    disk[0][1024+96]|=4;assert(coral_live_maps());disk[0][1024+96]=0;
    disk[3][1]^=2;assert(coral_live_maps());disk[3][1]^=2;
    disk[15][30]^=1;assert(coral_live_maps());disk[15][30]^=1;
    const unsigned fields[]={36,52,88,92,96,160,172,272};
    for (unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);i++) {
        t[fields[i]]^=1;seal();assert(coral_live_maps() && !coral_data_map.n);
        t[fields[i]]^=1;
    }
    const uint64_t unsafe[]={0,5000,7001,6000001,DSU_DATA_PAGES-8,UINT64_MAX/8};
    for (unsigned i=0;i<sizeof(unsafe)/sizeof(unsafe[0]);i++) {
        u64(t+164,8*unsafe[i]);seal();assert(coral_live_maps() && !coral_data_map.n);
    }
    u64(t+164,8*5000000);seal();assert(!coral_live_maps());
    uint32_t lba;
    assert(coral_var_run(&coral_data_map,7,16,&lba)==2 && lba==CORAL_VAR_FIRST+5000007);
    assert(coral_var_run(&coral_data_map,9,16,&lba)==16 && lba==CORAL_VAR_FIRST+6000000);
    assert(!coral_var_run(&coral_data_map,CORAL_VAR_PAGES-1,2,&lba));
    assert(!coral_var_run(&coral_data_map,UINT32_MAX,1,&lba));
    struct trd tr;
    struct ucd uc;
    assert(!coral_var_prepare(&tr,&uc,&coral_data_map,8,2,0x80094400,0x80095000));
    command(0,0,false);command(0,1,true);command(1,8,false);
    command(9,16,false);command(CORAL_VAR_PAGES-1,1,false);
    puts("Data write protection passed: live metadata, disjoint extents, reserved owner, DMA and flush");
}
