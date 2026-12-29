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
static uint8_t command;
static bool read_command(uint8_t *v)
{
    if (++reads==fault) return false;
    if (reads==2 && fault==4) command=0xc7;
    *v=command;
    return true;
}
static bool disable(uint8_t v)
{
    assert(!(v&1) && (v|1)==command && !writes && reads==2);
    ++writes;
    if (fault==5) return false;
    if (fault!=6) command=v;
    return true;
}
static void test_fcc(void)
{
    const struct coral_fcc_bus bus={read_limit,lower_limit,read_command,disable};
    for (fault=0;fault<=6;fault++) {
        uint8_t setting=0;
        unsigned changes=0;
        reads=writes=0;
        fcc=40;  // The 2 A ceiling observed on this Pixel.
        unsigned error=coral_fcc_update(&bus,36,&setting,&changes);
        assert(error==(fault==0 ? 0u : fault==1 ? 2u : 3u));
        assert(changes==!fault && writes==(fault==0 || fault==3 || fault>=5));
        if (fault==4) assert(fcc==8);
        if (fault) continue;
        assert(fcc==36 && setting==36 && reads==3);
        assert(!coral_fcc_update(&bus,36,&setting,&changes));
        assert(!coral_fcc_update(&bus,72,&setting,&changes));
        assert(writes==1 && changes==1 && reads==5 && fcc==36);
    }
    for (fault=0;fault<=6;fault++) {
        uint8_t setting=40;
        unsigned changes=0;
        reads=writes=0;
        command=0xa5;
        unsigned error=coral_fcc_update(&bus,0,&setting,&changes);
        assert(error==(fault==0 ? 0u : fault==1 ? 4u : 5u));
        assert(changes==!fault && writes==(fault==0 || fault==3 || fault>=5));
        if (fault) continue;
        assert(command==0xa4 && !setting && reads==3);
        assert(!coral_fcc_update(&bus,0,&setting,&changes));
        assert(command==0xa4 && reads==4 && writes==1);
    }
    fault=0;
    for (unsigned n=0;n<256;n++) {
        for (unsigned level=0;level<4;level++) {
            uint8_t setting=0;
            unsigned changes=0;
            reads=writes=0;
            fcc=(uint8_t)n;
            const unsigned limits[]={72,36,18,9};
            unsigned limit=coral_fcc_ceiling(level,3000,4000);
            assert(limit==limits[level]);
            assert(!coral_fcc_update(&bus,limit,&setting,&changes));
            assert(fcc==(n>limit ? limit : n));
            assert(changes==(n>limit) && writes==changes);
        }
    }
    const unsigned expected[][3]={{21,7,0},{36,21,21},{72,50,36},
                                  {58,36,36},{36,36,0},{21,0,0}};
    const int temp[]={0,1000,2000,4200,4600,4800,5500};
    for (unsigned row=0;row<6;row++) {
        for (int t=temp[row];t<temp[row+1];t++) {
            assert(coral_fcc_ceiling(0,t,4125)==expected[row][0]);
            assert(coral_fcc_ceiling(0,t,4126)==expected[row][1]);
            assert(coral_fcc_ceiling(0,t,4225)==expected[row][1]);
            assert(coral_fcc_ceiling(0,t,4226)==expected[row][2]);
            assert(!coral_fcc_ceiling(4,t,3900));
        }
    }
    assert(!coral_fcc_ceiling(0,-1,3900) && !coral_fcc_ceiling(0,5500,3900));
    assert(!coral_fcc_ceiling(0,3000,4401));
}

static void test_skin(void)
{
    const struct coral_adc_bus bus={sensor_read,sensor_write,sensor_pause};
    struct coral_skin_loan loan={0};
    int mc=0;
    unsigned code=0;
    assert(!coral_skin_temperature(0,&mc) && !coral_skin_temperature(0x8000,&mc));
    adc[0x44]=1;
    adc[0x50]=0xee;
    adc[0x51]=0x25;
    assert(!coral_skin_sample(&bus,&loan,&code,&mc) && code==0x25ee && mc>=39990 && mc<=40010);
    assert(requests==1 && polls==2 && adc[0x44]==1 && !adc[0x42] && !adc[0x45] && !adc[0x46]);
    assert(coral_skin_steps(0,39999)==0 && coral_skin_steps(0,40000)==1);
    assert(coral_skin_steps(1,39500)==1 && coral_skin_steps(1,39000)==0);
    assert(coral_fcc_level(0,38999)==0 && coral_fcc_level(0,39000)==1);
    assert(coral_fcc_level(1,38001)==1 && coral_fcc_level(1,38000)==0);
    assert(coral_fcc_level(1,41000)==2 && coral_fcc_level(0,43000)==3);
    assert(coral_fcc_level(3,42000)==2 && coral_fcc_level(2,40000)==1);
    assert(coral_fcc_level(0,48000)==4 && coral_fcc_level(0,-1)==4);
    assert(coral_skin_tick(0,44000,false)==0);
    assert(coral_skin_tick(0,44000,true)==7);
    assert(coral_skin_tick(7,48000,false)==63);
    assert(coral_skin_tick(63,39000,false)==7);
    assert(!coral_skin_tick(63,39000,true));
    unsigned limits[]={2131200,1804800,1401600,1056000,1056000,825600};
    int points[]={40000,42000,44000,46000,47000,48000};
    for (unsigned i=0;i<6;i++) {
        unsigned f=coral_skin_steps(0,points[i]);
        assert(coral_skin_cap(f,2)==limits[i] && !coral_skin_cap(f,1));
        assert(coral_skin_cap(f,0)==(i<3 ? 0u : i==5 ? 672000u : 940800u));
    }
    adc[8]=2;
    unsigned start=transactions;
    unsigned error=coral_skin_next(&bus,&loan,SKIN_OK,&code,&mc);
    // Busy twice. One look each, no selector or request in between.
    assert(error==SKIN_BUSY && requests==1 && !code && !mc && transactions==start+2);
    assert(polls==2+CORAL_SKIN_RETRY_MS && !loan.active);
    assert(coral_skin_next(&bus,&loan,error,&code,&mc)==SKIN_BUSY && transactions==start+4);
    assert(adc[0x44]==1 && adc[8]==2);
    adc[8]=1;
    polls=0;
    assert(coral_skin_next(&bus,&loan,error,&code,&mc)==SKIN_OK);
    assert(code==0x25ee && requests==2 && adc[0x44]==1);
    adc[8]=0;
    polls=0;
    timeout=true;
    // A conversion that never ends is left alone, with its selector.
    assert(coral_skin_next(&bus,&loan,SKIN_OK,&code,&mc)==SKIN_BUSY && requests==3);
    assert(polls==10+CORAL_SKIN_RETRY_MS && loan.active && adc[0x44]==78);
    start=transactions;
    const unsigned final[]={SKIN_TREE,SKIN_ROUTE,SKIN_OWNER,SKIN_CHANGED,SKIN_RANGE};
    for (unsigned i=0;i<sizeof(final)/sizeof(*final);i++)
        assert(!coral_skin_transient(final[i]) && coral_skin_next(&bus,&loan,final[i],&code,&mc)==final[i]);
    assert(transactions==start && requests==3 && !mc && !code);
    // It ends later. Hand the selector back first, then convert again.
    adc[8]=1;
    timeout=false;
    polls=0;
    assert(coral_skin_next(&bus,&loan,SKIN_BUSY,&code,&mc)==SKIN_OK && requests==4);
    assert(!loan.active && adc[0x44]==1 && !adc[0x42] && !adc[0x45] && !adc[0x46]);
}

static void test_touch(void)
{
    assert(!coral_touch_active(1000,0,1000) && !coral_touch_active(1000,1001,1000));
    assert(coral_touch_active(1000,1000,0) && coral_touch_active(1249,1000,0));
    assert(!coral_touch_active(1250,1000,0));                       // Lifted, and nothing moves
    assert(coral_touch_active(1250,1000,1200) && !coral_touch_active(1300,1000,1200));
    assert(coral_touch_active(3999,1000,3990) && !coral_touch_active(4000,1000,3990));
    assert(coral_touch_util(0,0)==307 && coral_touch_util(1024,0)==1024 && coral_touch_util(0,1024)==1024);
    for (unsigned u=1;u<=1024;u++) assert(coral_touch_util(u,0)>=coral_touch_util(u-1,0) && coral_touch_util(u,0)<=1024);
}

static void test_app(void)
{
    struct coral_app_boost b={0};
    assert(!coral_app_wanted(1000,0) && !coral_app_wanted(1000,1001) && coral_app_wanted(2499,1000) && !coral_app_wanted(2500,1000));
    assert(!coral_app_boosted(&b,1000,0,1024));                                 // Nothing was asked for
    for (uint64_t t=1000;t<6000;t++) assert(coral_app_boosted(&b,t,1000,1024)); // Busy: five seconds, no more
    assert(!coral_app_boosted(&b,6000,1000,1024) && !coral_app_boosted(&b,6001,1000,1024));
    for (uint64_t t=7000;t<8000;t++) assert(coral_app_boosted(&b,t,7000,0));    // Idle: one second
    assert(!coral_app_boosted(&b,8000,7000,0));
    for (uint64_t t=9000;t<10699;t++) assert(coral_app_boosted(&b,t,9000,t<10500 ? 256 : 255));
    assert(!coral_app_boosted(&b,10699,9000,0));
    assert(coral_app_boosted(&b,11000,11000,0) && coral_app_boosted(&b,11900,11900,0) && coral_app_boosted(&b,12800,11900,0)); // Another app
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
    assert(coral_clock_level(&s,g,1024,count-1,499,false)==inherited);
    assert(coral_clock_level(&s,g,1024,count-1,500,false)==count-1);
    assert(coral_clock_vote(&s,regs,g,count-1));
    assert(coral_clock_level(&s,g,0,count-1,19999,false)==count-1);
    assert(coral_clock_level(&s,g,0,count-1,20000,false)==(g ? 0u : 3u));
    assert(!coral_clock_level(&s,g,1024,0,0,false));
    for (unsigned i=0;i<64;i++) {
        unsigned level=coral_clock_ceiling(&s,g,i,0);
        unsigned cap=coral_skin_cap(i,g);
        assert(level<count && (!cap || coral_rates[g][level]<=cap));
        if (cap) assert(level==count-1 || coral_rates[g][level+1]>cap);
        for (unsigned util=0;util<=1024;util++) {
            unsigned n=coral_clock_level(&s,g,util,level,20000,false);
            uint64_t freq=(uint64_t)coral_rates[g][count-1]*5*util/4096;
            if (!g && freq<576000) freq=576000;
            assert(n<=level && (n==level || coral_rates[g][n]>=freq));
            assert(!n || coral_rates[g][n-1]<freq);
        }
    }
    // A finger raises the floor and never passes a heat ceiling.
    unsigned touch=coral_clock_level(&s,g,0,count-1,20000,true);
    assert(coral_rates[g][touch]>=coral_touch_khz[g] && coral_rates[g][touch-1]<coral_touch_khz[g]);
    for (unsigned i=0;i<64;i++) {
        unsigned level=coral_clock_ceiling(&s,g,i,0);
        for (unsigned util=0;util<=1024;util+=16) {
            unsigned n=coral_clock_level(&s,g,util,level,20000,true);
            assert(n<=level && n>=coral_clock_level(&s,g,util,level,20000,false));
        }
    }
    for (unsigned i=0;i<count;i++) {
        assert(coral_clock_ceiling(&s,g,0,coral_rates[g][i])==i);
        assert(coral_clock_level(&s,g,1024,i,500,false)==i);
        assert(coral_clock_vote(&s,regs,g,i) && *request==i);
    }
    assert(!coral_clock_vote(&s,regs,g,count));
    assert(coral_clock_vote(&s,regs,g,0) && !*request);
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
    test_touch();
    test_app();
    test_fcc();
    test_skin();
    test_group(0,18,15);
    test_group(1,17,0);
    test_group(2,20,0);
    puts("PASS Pixel OSM tables, single-register votes, sensor loss and thermal recovery");
}
