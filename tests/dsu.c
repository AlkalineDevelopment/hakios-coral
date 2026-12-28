// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_dsu_request.h"
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif

static void dsu_hash(const uint8_t *data,size_t size,uint8_t out[32])
{
#ifdef __APPLE__
    CC_SHA256(data,(CC_LONG)size,out);
#else
    SHA256(data,size,out);
#endif
}

static void commands(void)
{
    struct trd tr;
    struct ucd uc;
    const uintptr_t cmd=0x80094400u,data=0x80095000u;
    for (unsigned count=1;count<=16;count++) {
        struct dsu_location r={2482176+32768,count};
        assert(dsu_prepare(&tr,&uc,r,cmd,data));
        assert(dsu_permitted(&tr,&uc,r,cmd,data));
        assert(uc.command[16]==0x28 && uc.command[24]==count && uc.last_byte==4096*count-1);
        for (unsigned i=0;i<sizeof(tr)+sizeof(uc);i++) {
            if (i>=sizeof(tr)+512 && i<sizeof(tr)+1024) continue;
            unsigned char *p=i<sizeof(tr) ? (uint8_t *)&tr+i : (uint8_t *)&uc+(i-sizeof(tr));
            for (unsigned b=0;b<8;b++) {
                *p^=1u<<b;
                assert(!dsu_permitted(&tr,&uc,r,cmd,data));
                *p^=1u<<b;
            }
        }
    }
    const struct dsu_location bad[]={{0,1},{1,1},{2,0},{3,17},{CORAL_UFS_LAST-4,1},
        {CORAL_UFS_LAST-5,2},{UINT32_MAX,1}};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        assert(!dsu_prepare(&tr,&uc,bad[i],cmd,data));
        assert(!dsu_permitted(&tr,&uc,bad[i],cmd,data));
    }
}

int main(void)
{
    static uint8_t bytes[4096];
    static struct coral_map map;
    commands();
    int want;
    while ((want=getchar())!=EOF) {
        assert(fread(bytes,1,sizeof(bytes),stdin)==sizeof(bytes));
        assert(dsu_geometry(bytes)==(want!=100));
        if (want==100) continue;
        unsigned why=dsu_parse_table(bytes+64,sizeof(bytes)-64,&map);
        if (why!=(unsigned)want) fprintf(stderr,"wanted %u, got %u\n",want,why);
        assert(why==(unsigned)want);
        if (why) { assert(!map.n); continue; }
        uint32_t off;
        assert(dsu_run(&map,0,16,&off)==7 && off==5000);
        assert(dsu_run(&map,6,5,&off)==1 && off==5006);
        assert(dsu_run(&map,7,16,&off)==16 && off==7000);
        assert(dsu_run(&map,DSU_PAGES-1,1,&off)==1 && off==7000+DSU_PAGES-8);
        assert(!dsu_run(&map,DSU_PAGES,1,&off));
        assert(!dsu_run(&map,DSU_PAGES-2,3,&off));
        assert(!dsu_run(&map,UINT32_MAX,1,&off));
    }
    return 0;
}
