// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_clock_control.h"
#include "../drivers/coral_skin.h"
static uint8_t adc[256];
static unsigned polls,requests,transactions;
static bool timeout;
static bool sensor_read(unsigned reg,uint8_t *d,unsigned n)
{
    assert(reg+n<=sizeof(adc));
    ++transactions;
    memcpy(d,adc+reg,n);
    return true;
}
static bool sensor_write(unsigned reg,uint8_t b)
{
    assert(reg>=0x42 && reg<=0x47);
    ++transactions;
    if (reg==0x47) {
        assert(b==128 && adc[0x42]==0x18 && adc[0x43]==0 && adc[0x44]==78 &&
               adc[0x45]==2 && adc[0x46]==128);
        adc[8]=2;
        ++requests;
    } else adc[reg]=b;
    return true;
}
static void sensor_pause(void)
{
    if (++polls==2 && !timeout) adc[8]=1;
}

static uint8_t fcc;
static unsigned reads,writes,fault;
static bool read_limit(uint8_t *v)
{
    if (++reads==fault) return false;
    if (reads==2 && fault==4) fcc=8;  // A different owner lowered the current.
    *v=fcc;
    return true;
}
static bool lower_limit(uint8_t v)
{
    assert(v && v<fcc && !writes && reads==2);
    ++writes;
    if (fault==5) return false;
    if (fault!=6) fcc=v;  // Simulate an ignored write.
    return true;
}
static void test_fcc(void)
{
    const struct coral_fcc_bus bus={read_limit,lower_limit};
    for (fault=0;fault<=6;fault++) {
        uint8_t setting=0;
        unsigned changes=0;
        reads=writes=0;
        fcc=40;  // The 2 A ceiling observed on this Pixel.
        unsigned error=coral_fcc_update(&bus,1,&setting,&changes);
        assert(error==(fault==0 ? 0u : fault==1 ? 2u : 3u));
        assert(changes==!fault && writes==(fault==0 || fault==3 || fault>=5));
        if (fault==4) assert(fcc==8);
        if (fault) continue;
        assert(fcc==36 && setting==36 && reads==3);
        assert(!coral_fcc_update(&bus,1,&setting,&changes));
        assert(!coral_fcc_update(&bus,0,&setting,&changes));
        assert(writes==1 && changes==1 && reads==5 && fcc==36);
    }
}

static void test_skin(void)
{
    const struct coral_adc_bus bus={sensor_read,sensor_write,sensor_pause};
    int mc=0;
    unsigned code=0;
    assert(!coral_skin_temperature(0,&mc) && !coral_skin_temperature(0x8000,&mc));
    adc[0x44]=1;
    adc[0x50]=0xee;
    adc[0x51]=0x25;
    assert(!coral_skin_sample(&bus,&code,&mc) && code==0x25ee && mc>=39990 && mc<=40010);
    assert(requests==1 && polls==2 && adc[0x44]==1 && !adc[0x42] && !adc[0x45] && !adc[0x46]);
    assert(coral_skin_steps(0,39999)==0 && coral_skin_steps(0,40000)==1);
    assert(coral_skin_steps(1,39500)==1 && coral_skin_steps(1,39000)==0);
    assert(coral_fcc_level(0,38999)==0 && coral_fcc_level(0,39000)==1);
    assert(coral_fcc_level(1,38001)==1 && coral_fcc_level(1,38000)==0);
    assert(coral_fcc_level(1,41000)==2 && coral_fcc_level(0,43000)==3);
    assert(coral_fcc_level(3,42000)==2 && coral_fcc_level(2,40000)==1);
    assert(coral_fcc_level(0,48000)==4 && coral_fcc_level(0,-1)==4);
    for (unsigned n=0;n<256;n++) {
        // 1850, 925 and 500 mA after Google's 2.5% margin and 50 mA steps.
        const unsigned limits[]={0,36,18,9,0};
        for (unsigned level=0;level<=4;level++) {
            unsigned change=coral_fcc_reduction(level,n);
            assert(change==(n>limits[level] ? limits[level] : 0));
            assert(!change || (change<n && level>0 && level<4));
            assert(!change || !coral_fcc_reduction(level,change));
        }
    }
    unsigned limits[]={2131200,1804800,1401600,1056000,1056000,825600};
    int points[]={40000,42000,44000,46000,47000,48000};
    for (unsigned i=0;i<6;i++) {
        unsigned f=coral_skin_steps(0,points[i]);
        assert(coral_skin_cap(f,2)==limits[i] && !coral_skin_cap(f,1));
        assert(coral_skin_cap(f,0)==(i<3 ? 0u : i==5 ? 672000u : 940800u));
    }
    adc[8]=2;
    unsigned start=transactions;
    unsigned error=coral_skin_next(&bus,SKIN_OK,&code,&mc);
    assert(error==SKIN_BUSY && requests==1 && !code && !mc && transactions==start+1);
    assert(coral_skin_next(&bus,error,&code,&mc)==SKIN_BUSY && transactions==start+2);
    assert(adc[0x44]==1 && adc[8]==2);
    adc[8]=1;
    polls=0;
    assert(coral_skin_next(&bus,error,&code,&mc)==SKIN_OK);
    assert(code==0x25ee && requests==2 && adc[0x44]==1);
    adc[8]=0;
    polls=0;
    timeout=true;
    assert(coral_skin_next(&bus,SKIN_OK,&code,&mc)==SKIN_TIMEOUT && requests==3 && polls==10);
    start=transactions;
    for (unsigned e=SKIN_TREE;e<=SKIN_RESTORE;e++) {
        if (e!=SKIN_BUSY) assert(coral_skin_next(&bus,e,&code,&mc)==e);
    }
    assert(transactions==start && requests==3 && !mc && !code);
}

static void test_group(unsigned g,unsigned count,unsigned inherited)
{
    uint32_t regs[0x1000/4]={1},copy[0x1000/4];
    uint32_t *request=&regs[CORAL_OSM_REQUEST/4];
    *request=inherited;
    for (unsigned i=0;i<=count;i++) {
        unsigned k=coral_rates[g][i<count ? i : count-1];
        assert(k && (k==300000 || k%19200==0));
        regs[(CORAL_OSM_LUT+i*CORAL_OSM_STRIDE)/4]=(k==300000 ? 0 : 0x40000000u+k/19200u)|(4u<<16);
    }
    struct coral_steps s={0};
    memcpy(copy,regs,sizeof(regs));
    assert(coral_steps_init(&s,regs,g) && s.count==count && s.level==inherited);
    for (unsigned i=inherited;i<count-1;i++) {
        unsigned n=coral_clock_level(&s,510,330,true);
        assert(n==i+1 && coral_clock_vote(&s,regs,g,n) && *request==n);
    }
    assert(coral_native_level(&s,g,0,true)==count-1);
    assert(!coral_native_level(&s,g,0,false));
    for (unsigned i=0;i<64;i++) {
        unsigned level=coral_native_level(&s,g,i,true);
        unsigned cap=coral_skin_cap(i,g);
        assert(level<count && (!cap || coral_rates[g][level]<=cap));
        if (cap) assert(level==count-1 || coral_rates[g][level+1]>cap);
    }
    assert(coral_clock_level(&s,320,290,true)==count-1);
    assert(coral_clock_level(&s,649,330,true)==count-1);
    assert(coral_clock_level(&s,650,330,true)==count-2);
    assert(coral_clock_level(&s,490,399,true)==count-1);
    assert(coral_clock_level(&s,490,400,true)==count-2);
    assert(coral_clock_level(&s,490,409,true)==count-2);
    const unsigned half_khz[]={844800,1171200,1401600};
    assert(coral_rates[g][s.half]==half_khz[g]);
    assert(coral_clock_level(&s,719,300,true)==count-2);
    assert(coral_clock_level(&s,720,300,true)==s.half);
    assert(coral_clock_level(&s,759,300,true)==s.half);
    assert(coral_clock_level(&s,760,300,true)==0);
    assert(coral_clock_level(&s,720,410,true)==0);
    for (unsigned i=0;i<count;i++) {
        struct coral_steps t=s;
        t.level=i;
        assert(coral_clock_level(&t,720,300,true)==(i<s.half ? i : s.half));
        assert(coral_clock_level(&t,650,300,true)==(i>s.half ? i-1 : i));
        assert(coral_clock_level(&t,600,300,true)==(i+1<count ? i+1 : i));
        assert(coral_clock_level(&t,601,300,true)==i);
        assert(coral_clock_level(&t,760,300,true)==0);
        assert(coral_clock_level(&t,600,300,false)==0);
    }
    assert(coral_clock_level(&s,450,410,true)==0);
    assert(coral_clock_level(&s,TH_NONE,310,true)==0);
    assert(coral_clock_level(&s,420,300,false)==0);
    assert(!coral_clock_vote(&s,regs,g,count));
    assert(coral_clock_vote(&s,regs,g,count-2));
    assert(coral_clock_level(&s,620,300,true)==count-2);
    assert(coral_clock_level(&s,480,381,true)==count-2);
    assert(coral_clock_level(&s,480,380,true)==count-1);
    assert(coral_clock_vote(&s,regs,g,0) && !*request);
    assert(!coral_clock_level(&s,650,300,true));
    *request=inherited;
    assert(memcmp(regs,copy,sizeof(regs))==0);
    assert(coral_steps_init(&s,regs,g));
    *request=38;
    assert(!coral_clock_vote(&s,regs,g,count-1) && *request==38);
    assert(!coral_steps_init(&s,regs,g));
    *request=inherited;
    assert(coral_steps_init(&s,regs,g));
    uint32_t *row=&regs[(CORAL_OSM_LUT+CORAL_OSM_STRIDE)/4];
    *row^=1u;
    assert(!coral_clock_vote(&s,regs,g,1) && *request==inherited);
    assert(!coral_steps_init(&s,regs,g));
    *row=(*row&~(7u<<16))|(1u<<16);
    assert(!coral_steps_init(&s,regs,g));
    memcpy(regs,copy,sizeof(regs));
    if (g<2) {
        regs[CORAL_OSM_DCVS/4]=1;
        assert(!coral_steps_init(&s,regs,g));
        regs[CORAL_OSM_DCVS/4]=0;
    }
    regs[0]=0;
    assert(!coral_steps_init(&s,regs,g));
    assert(!coral_steps_init(&s,NULL,g));
    assert(!coral_steps_init(&s,regs,3));
}

int main(void)
{
    test_fcc();
    test_skin();
    test_group(0,18,15);
    test_group(1,17,0);
    test_group(2,20,0);
    puts("PASS Pixel OSM tables, single-register votes, sensor loss and thermal recovery");
}
