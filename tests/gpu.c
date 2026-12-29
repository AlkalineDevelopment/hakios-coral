// SPDX-License-Identifier: MIT
// The survey's gates and database lookup against a register file that aborts
// on any access the hardware could not answer. With a tree, print its check.
#include "../loader/gpu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RUNS=1, OFF=0x80000000 };
static struct {
    uint32_t ahb,memnoc,snoc,axi,cx,root,cc_ahb,cc_cxo,cc_gmu;
} hw;
static unsigned reads[5];
static uint32_t database[0x1148/4];

static uint32_t reg(uintptr_t base,unsigned off)
{
    assert(!(off&3));
    if (base==CORAL_GPU_GCC) {
        ++reads[0];
        if (off==0x71004) return hw.ahb;
        if (off==0x7100c) return hw.memnoc;
        if (off==0x71018) return hw.snoc;
        assert(off==0x71154);
        return hw.axi;
    }
    if (base==CORAL_GPU_FUSE) {
        ++reads[2];
        assert(!off);
        return 0x20000000;
    }
    if (base==(uintptr_t)database) {
        assert(off<sizeof(database));
        return database[off/4];
    }
    // Real silicon stops here for good unless the block in front is running.
    assert(hw.ahb==RUNS);
    if (base==CORAL_GPU_CC) {
        ++reads[1];
        switch (off) {
        case 0x106c: return hw.cx;
        case 0x1120: return hw.root;
        case 0x1078: return hw.cc_ahb;
        case 0x109c: return hw.cc_cxo;
        case 0x1098: return hw.cc_gmu;
        case 0x1540: case 0x100c: case 0x1124: case 0x1064: return 0x5a000000|off;
        }
        abort();
    }
    assert((hw.cx>>31) && !(hw.cx&1) && !(hw.root>>31) &&
           hw.cc_ahb==RUNS && hw.cc_cxo==RUNS && hw.cc_gmu==RUNS);
    if (base==CORAL_GPU_GMU) {
        ++reads[3];
        assert(off==0x14000 || off==0x14070 || off==0x143b0);
        return off;
    }
    assert(base==CORAL_GPU_SMMU && hw.memnoc==RUNS && hw.snoc==RUNS);
    ++reads[4];
    assert(off==0 || off==0x20 || off==0x24);
    return off;
}

static struct coral_gpu_state survey(void)
{
    struct coral_gpu_state s={0};
    memset(reads,0,sizeof(reads));
    // Called in the wrong order first: nothing is known, so nothing is read.
    assert(!coral_gpu_read_smmu(&s,reg) && !coral_gpu_read_gmu(&s,reg) && !coral_gpu_read_cc(&s,reg));
    assert(!reads[1] && !reads[3] && !reads[4]);
    coral_gpu_read_gcc(&s,reg);
    assert(!coral_gpu_read_smmu(&s,reg) && !coral_gpu_read_gmu(&s,reg));
    coral_gpu_read_cc(&s,reg);
    coral_gpu_read_fuse(&s,reg);
    coral_gpu_read_gmu(&s,reg);
    coral_gpu_read_smmu(&s,reg);
    return s;
}

static void gates(void)
{
    static const uint32_t branches[]={RUNS,OFF,OFF|RUNS,0,2,UINT32_MAX};
    static const uint32_t switches[]={0xf8222000,0x00222001,0x80222001,0x00222000,0,UINT32_MAX};
    unsigned full=0,total=0;
    for (unsigned a=0;a<6;a++) for (unsigned c=0;c<6;c++) for (unsigned d=0;d<6;d++)
    for (unsigned e=0;e<6;e++) for (unsigned f=0;f<6;f++) for (unsigned g=0;g<2;g++)
    for (unsigned m=0;m<6;m++) for (unsigned n=0;n<6;n++) {
        hw=(typeof(hw)){branches[a],branches[m],branches[n],0,switches[c],g ? OFF : 0,
                        branches[d],branches[e],branches[f]};
        struct coral_gpu_state s=survey();
        bool cc=!a,gmu=cc && !c && !d && !e && !f && !g,smmu=gmu && !m && !n;
        assert(reads[0]==4 && reads[1]==(cc ? 9 : 0) && reads[2]==1 &&
               reads[3]==(gmu ? 3 : 0) && reads[4]==(smmu ? 3 : 0));
        assert(s.reached==(5u | (cc ? 2u : 0) | (gmu ? 8u : 0) | (smmu ? 16u : 0)));
        if (smmu) assert(s.idr0==0x20 && s.idr1==0x24 && s.init==0x14070 && s.power==0x143b0);
        else assert(!s.idr0 && !s.idr1);
        full+=smmu;
        ++total;
    }
    assert(full==1 && total==6*6*6*6*6*2*6*6);
    assert(coral_gpu_bin(0x20000000)==1 && coral_gpu_bin(0x1fffffff)==0 && coral_gpu_bin(UINT32_MAX)==7);
}

static const uint16_t corners[3][16]={
    {0,16,48,64,128,192,224,256,320,384,416}, {0,16,48,64,128,192,256,320,384,416},
    {0,16,64,128,192,256,320,384,416},
};

// Entries at the start of the data area, corner tables right after them.
static void fill(void)
{
    static const uint32_t id[3][2]={{0x2e786667,0x6c766c},{0x6c2e7863,0x6c76},{0x6c2e786d,0x6c76}};
    static const uint32_t address[3]={0x30050,0x30000,0x30010};
    memset(database,0,sizeof(database));
    database[0]=1;
    database[1]=0x0c0330db;
    database[2]=4;                   // VRM first, empty
    database[6]=3;                   // ARC, entries at 144
    database[7]=3u<<16 | 72;         // three entries, aux at 144+72
    for (unsigned i=0;i<3;i++) {
        uint32_t *e=database+36+6*i;
        e[0]=id[i][0];
        e[1]=id[i][1];
        e[4]=address[i];
        e[5]=(32*i)<<16 | 32;
        memcpy((char *)database+216+32*i,corners[i],32);
    }
}

static enum coral_db_result find(struct coral_gpu_levels r[3])
{
    for (unsigned i=0;i<3;i++) {
        enum coral_db_result e=coral_gpu_rail((uintptr_t)database,sizeof(database),reg,(enum coral_gpu_rail)i,&r[i]);
        if (e) {
            assert(!r[i].address && !r[i].count);
            return e;
        }
    }
    return CORAL_DB_OK;
}

static void rails(void)
{
    struct coral_gpu_levels r[3];
    fill();
    assert(!find(r) && r[0].count==11 && r[1].count==10 && r[2].count==9);
    assert(r[0].level[7]==256 && r[0].level[10]==416 && r[2].level[1]==16);
    assert(r[0].address==0x30050 && r[1].address==0x30000 && r[2].address==0x30010);
    assert(!coral_gpu_rails_short(r,0) && !coral_gpu_rails_short(r,1) && coral_gpu_rails_short(r,2)==0x10002);
    // AOP numbers the rails. Any ARC address will do, the tables decide.
    static const uint32_t places[]={0x30050,0x30080,0x30090};
    for (unsigned i=0;i<3;i++) {
        database[36+4]=places[i];
        assert(!find(r) && r[0].address==places[i] && !coral_gpu_rails_short(r,0));
    }
    // Stopping at NOM is enough for both bins, one corner less is not.
    fill();
    memset((char *)database+216+16,0,16);
    assert(!find(r) && r[0].count==8 && !coral_gpu_rails_short(r,0) && !coral_gpu_rails_short(r,1));
    memset((char *)database+216+14,0,2);
    assert(!find(r) && r[0].count==7 && coral_gpu_rails_short(r,1)==0x200e0);
    fill();
    memset((char *)database+216+32+4,0,28);
    assert(!find(r) && coral_gpu_rails_short(r,0)==0x30010);
    fill();
    memset((char *)database+216+64+10,0,22);
    assert(!find(r) && coral_gpu_rails_short(r,0)==0x400c0);

    static const struct { unsigned word; uint32_t value; enum coral_db_result want; } bad[]={
        {0,2,CORAL_DB_HEADER}, {1,0,CORAL_DB_HEADER}, {35,1,CORAL_DB_HEADER},
        {6,3|2<<16,CORAL_DB_TABLE}, {6,3|0xfff0<<16,CORAL_DB_TABLE}, {7,513u<<16|72,CORAL_DB_TABLE},
        {7,3u<<16|0xffff,CORAL_DB_TABLE}, {6,4,CORAL_DB_NOT_FOUND}, {36,0,CORAL_DB_NOT_FOUND},
        {40,0x40090,CORAL_DB_ENTRY}, {40,0x30091,CORAL_DB_ENTRY}, {41,0,CORAL_DB_ENTRY},
        {41,31,CORAL_DB_ENTRY}, {41,34,CORAL_DB_ENTRY}, {41,1u<<16|32,CORAL_DB_ENTRY},
        {41,0xfff0u<<16|32,CORAL_DB_ENTRY},
        {41,4192u<<16|32,CORAL_DB_ENTRY},  // starts inside, ends past the database
        {42,0x2e786667,CORAL_DB_OK},  // half a name is not a match
        {55,48u<<16|64,CORAL_DB_ENTRY}, {55,0,CORAL_DB_ENTRY}, // a step back, a gap
    };
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        fill();
        database[bad[i].word]=bad[i].value;
        enum coral_db_result got=coral_gpu_rail((uintptr_t)database,sizeof(database),reg,CORAL_GPU_GFX,r);
        if (got!=bad[i].want) { fprintf(stderr,"case %u: %d\n",i,got); abort(); }
    }
    fill();
    memcpy(database+36+12,database+36,24);          // two entries of one name
    assert(coral_gpu_rail((uintptr_t)database,sizeof(database),reg,CORAL_GPU_GFX,r)==CORAL_DB_ENTRY);
    assert(coral_gpu_rail((uintptr_t)database,140,reg,CORAL_GPU_GFX,r)==CORAL_DB_LOCATION);
    assert(coral_gpu_rail((uintptr_t)database+2,sizeof(database),reg,CORAL_GPU_GFX,r)==CORAL_DB_LOCATION);
    assert(coral_gpu_rail(0,sizeof(database),reg,CORAL_GPU_GFX,r)==CORAL_DB_LOCATION);
}

// The candidate ranges against the bank, the handoff area and each other.
static void ranges(void)
{
    struct coral_gpu_range all[]={coral_gpu_pool[0],coral_gpu_pool[1],coral_gpu_private};
    for (unsigned i=0;i<3;i++) {
        assert(all[i].start<all[i].end && !((all[i].start|all[i].end)&0x1fffff));
        assert(all[i].start>=0x85700000 && all[i].end<=CORAL_LO_END);
        assert(all[i].end<=CORAL_FB || all[i].start>=CORAL_FB+CORAL_FB_BYTES);
        for (unsigned j=0;j<i;j++) assert(all[i].end<=all[j].start || all[j].end<=all[i].start);
    }
}

int main(int argc,char **argv)
{
    if (argc==1) {
        gates();
        rails();
        ranges();
        puts("GPU survey passed: clock gates, read order, ARC corners, pool ranges");
        return 0;
    }
    FILE *file=fopen(argv[1],"rb");
    void *tree=malloc(FDT_MAX);
    if (!file || !tree || !fread(tree,1,FDT_MAX,file)) return 2;
    fclose(file);
    struct report map={.touch=argc<3 || !strchr(argv[2],'t'),.ram.ready=argc<3 || !strchr(argv[2],'r')};
    struct gpu_nodes n;
    gpu_nodes(tree,&map,&n);
    printf("%u %u\n",n.failed,n.pool_mib);
    free(tree);
    return 0;
}
