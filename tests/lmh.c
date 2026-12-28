// SPDX-License-Identifier: MIT
// Firmware-free replay of the physical boot's exact LMH packet builder.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_clock_control.h"

static struct coral_lmh_page *page;
static unsigned calls,publication,failure,missing;
static const uint64_t physical=0x13f824000ULL;

static void publish(struct coral_lmh_page *current)
{
    assert(current==page && calls>=2 && calls==publication+2);
    publication++;
}

static int invoke(uint32_t fid,uint32_t info,uint64_t a,uint64_t b,uint64_t c,
                  uint64_t ext,uint64_t *answer)
{
    unsigned n=calls++;
    assert(n<8 && answer);
    if (n<2) {
        assert(info==1 && !b && !c && !ext);
        assert(fid==(n ? 0x42000601 : 0xc2000601));
        assert(a==(n ? 0x02001310 : 0x82000601));
        *answer=missing==calls ? 0 : 1;
    } else {
        const uint32_t key[]={0x41524d00,0x48494748,0x4c4f5700};
        const uint32_t value[]={60000,85000,84500};
        unsigned i=(n-2)%3;
        assert(publication==n-1 && fid==0x42001310 && info==0x15);
        assert(a==physical && b==20 && c==0x44435653 && ext==physical+64);
        assert(page->value[0]==0x54484d4c && page->value[1]==0);
        assert(page->value[2]==key[i] && page->value[3]==1 && page->value[4]==value[i]);
        assert(page->extra[0]==(n<5 ? 0x6370302d : 0x6370312d));
        for (unsigned j=1;j<8;j++) assert(page->extra[j]==0);
    }
    return failure==calls ? -4 : 0;
}

static void test_transport(void)
{
    static uint8_t storage[3*16384];
    for (unsigned i=0;i<16384;i++) {
        page=coral_lmh_buffer((struct coral_lmh_storage *)(void *)(storage+i));
        assert(!((uintptr_t)page&16383));
        assert((uint8_t *)page>=storage+i &&
               (uint8_t *)(page+1)<=storage+i+sizeof(struct coral_lmh_storage));
    }
    static const struct coral_lmh_bus bus={invoke,publish};
    int result;
    assert(coral_lmh_configure(&bus,page,physical,false,&result)==CORAL_LMH_BOARD);
    const uint64_t bad[]={0,0xbfffc000,physical+1,0x200000000,UINT64_MAX};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)
        assert(coral_lmh_configure(&bus,page,bad[i],true,&result)==CORAL_LMH_BUFFER);
    assert(!calls && !publication);
    for (missing=1;missing<=2;missing++) {
        calls=publication=0;
        assert(coral_lmh_configure(&bus,page,physical,true,&result)==
               (missing==1 ? CORAL_LMH_ABI : CORAL_LMH_MISSING));
        assert(calls==missing && !publication);
    }
    missing=0;
    for (failure=0;failure<=8;failure++) {
        calls=publication=0;
        unsigned state=coral_lmh_configure(&bus,page,physical,true,&result);
        assert(result==(failure ? -4 : 0));
        assert(state==(failure ? CORAL_LMH_ABI+failure-1 : CORAL_LMH_READY));
        assert(calls==(failure ? failure : 8));
        assert(publication==(calls<2 ? 0 : calls-2));
    }
    assert(coral_lmh_khz(0xfc00|126)==2419200);
    assert(!coral_lmh_khz(0) && !coral_lmh_khz(UINT32_MAX));
}

static unsigned cap_calls,cap_sent,cap_published;
static int cap_result;
static void publish_cap(struct coral_lmh_page *p)
{
    assert(p==page && cap_published==cap_calls);
    ++cap_published;
}
static int cap_invoke(uint32_t fid,uint32_t info,uint64_t a,uint64_t b,uint64_t c,
                      uint64_t ext,uint64_t *answer)
{
    assert(fid==0x42001310 && info==0x15 && a==physical && b==24);
    assert(c==0x44435653 && ext==physical+64 && answer);
    assert(page->value[0]==0x54484d4c && !page->value[1]);
    assert(page->value[2]==0x46434150 && page->value[3]==2);
    assert(page->extra[0]==0x6370312d && page->extra[1]==0);
    assert(page->value[5]==(page->value[4]!=UINT32_MAX));
    cap_sent=page->value[4];
    ++cap_calls;
    assert(cap_calls==cap_published);
    return cap_result;
}

static void test_cap(void)
{
    const struct coral_lmh_bus b={cap_invoke,publish_cap};
    unsigned applied=0,step[2]={0};
    assert(!coral_pop_vote(&b,page,physical,step,&applied) && !cap_calls);
    step[0]=step[1]=1;
    assert(!coral_pop_vote(&b,page,physical,step,&applied) && cap_calls==1);
    assert(cap_sent==2323200 && applied==cap_sent);
    assert(!coral_pop_vote(&b,page,physical,step,&applied) && cap_calls==1);
    step[1]=19;
    cap_result=-4;
    assert(coral_pop_vote(&b,page,physical,step,&applied)==-4 && applied==2323200);
    assert(cap_sent==825600 && cap_calls==2);
    cap_result=0;
    step[0]=16;
    assert(!coral_pop_vote(&b,page,physical,step,&applied) && cap_sent==710400);
    step[0]=step[1]=0;
    assert(!coral_pop_vote(&b,page,physical,step,&applied) && cap_sent==UINT32_MAX);
    assert(!applied && cap_calls==4);
    step[1]=20;
    assert(coral_pop_vote(&b,page,physical,step,&applied) && cap_calls==4);
    step[1]=1;
    assert(coral_pop_vote(&b,page,physical+4,step,&applied) && cap_calls==4);
    assert(!coral_lmh_recovered(1,2419200) && coral_lmh_recovered(1,2841600));
    assert(!coral_lmh_recovered(0,1708800) && coral_lmh_recovered(0,1785600));
}

static void test_die(void)
{
    static const unsigned channel[]={1,2,3,4,7,8,9,10,11,12,13,14};
    for (unsigned i=0;i<12;i++) {
        unsigned bit=1u<<(i<8 ? i : i-4);
        unsigned group=i<4 ? 1 : 2;
        int32_t tm[16]={0};
        int32_t *t=&tm[channel[i]];
        for (*t=0;*t<=1300;(*t)++) {
            struct coral_die d=coral_die_update(0,tm,0);
            assert(d.isolated==(*t>=1100 ? bit : 0));
            assert(d.severe==(*t>=950 && i<8 ? bit : 0));
            assert(d.shutdown==(*t>=1250 && i<8));
            assert(d.hot_domains==(*t>=850 ? group : 0));
            assert(coral_lmh_active(0,tm)==d.hot_domains);
            assert(coral_lmh_active(3,tm)==(*t>845 ? group : 0));
            assert(coral_die_update(1u<<i,tm,0).isolated==(*t>1000 ? bit : 0));
        }
        *t=-2730;
        assert(coral_die_update(1u<<i,tm,0).isolated==bit);
    }
    int32_t t[16]={0};
    t[9]=799;
    assert(!coral_die_update(0,t,0).shutdown);
    t[9]=800;
    assert(!coral_die_update(0,t,0).shutdown && !coral_lmh_active(0,t));
    t[9]=1100;
    t[13]=1070;
    struct coral_die d=coral_die_update(0,t,0);
    assert(d.isolated==64 && coral_logical_mask(255^d.isolated)==253);
    t[9]=1000;
    assert(!coral_die_update(d.tripped,t,0).isolated);
    t[9]=t[13]=1100;
    d=coral_die_update(0,t,0);
    t[9]=1000;
    assert(coral_die_update(d.tripped,t,0).isolated==64);
    for (unsigned i=0;i<256;i++) {
        assert(coral_logical_mask(coral_logical_mask(i))==i);
        unsigned kept=coral_isolate(i,255);
        assert(__builtin_popcount(kept)==7 && coral_isolate(kept,255)==kept);
        if (i<255) assert((kept&i)==i && coral_isolate(255,i)==i);
    }
    t[5]=t[6]=t[0]=1300; // Other TSENS zones are not HAL CPU sources.
    assert(!coral_die_update(0,t,1249).shutdown && coral_die_update(0,t,1250).shutdown);
    t[15]=1250;
    assert(coral_die_update(0,t,0).shutdown);
    assert(coral_pop_step(0,17,949,950)==1);
    assert(coral_pop_step(1,17,951,950)==1);
    assert(coral_pop_step(1,17,950,950)==1);
    assert(coral_pop_step(1,17,950,949)==0);
    assert(coral_pop_step(16,17,950,951)==16);
    assert(!coral_die_limit(0,2,960000,1209600));
    assert(coral_die_limit(1,2,960000,1209600)==960000);
    assert(coral_die_limit(2,2,1804800,1209600)==1209600);
    assert(coral_die_limit(2,2,0,0)==825600);
    assert(!coral_die_limit(0,1,1785600,0));
}

static void test_demand(void)
{
    struct coral_load_sample before={.at=1000},now={.at=2000};
    unsigned util[3];
    for (unsigned i=0;i<8;i++) now.idle[i]=1000;
    now.idle[0]=0;
    now.idle[1]=250;
    now.idle[2]=750;
    now.idle[7]=500;
    coral_busy_domains(&before,&now,0,util);
    assert(util[0]==512 && util[1]==768 && util[2]==1024);
    coral_busy_domains(&before,&now,0xc0,util);
    assert(util[0]==512 && util[1]==256 && util[2]==0);
    before.idle[2]=751;
    coral_busy_domains(&before,&now,0xc0,util);
    assert(!util[1]);
    assert(!coral_utilization(0,0) && !coral_utilization(4,5));
    assert(!coral_utilization(UINT64_MAX,0));
}

int main(void)
{
    test_transport();
    test_cap();
    test_die();
    test_demand();
    puts("PASS Coral LMH transport, CPU maps, thermal boundaries, demand and isolation");
}
