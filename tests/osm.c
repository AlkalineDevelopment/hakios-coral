// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_clock_control.h"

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
    assert(coral_clock_level(&s,320,290,true)==count-1);
    assert(coral_clock_level(&s,649,330,true)==count-1);
    assert(coral_clock_level(&s,650,330,true)==count-2);
    assert(coral_clock_level(&s,490,350,true)==count-2);
    const unsigned half_khz[]={844800,1171200,1401600};
    assert(coral_rates[g][s.half]==half_khz[g]);
    assert(coral_clock_level(&s,719,300,true)==count-2);
    assert(coral_clock_level(&s,720,300,true)==s.half);
    assert(coral_clock_level(&s,759,300,true)==s.half);
    assert(coral_clock_level(&s,760,300,true)==0);
    assert(coral_clock_level(&s,720,370,true)==0);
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
    assert(coral_clock_level(&s,450,370,true)==0);
    assert(coral_clock_level(&s,TH_NONE,310,true)==0);
    assert(coral_clock_level(&s,420,300,false)==0);
    assert(!coral_clock_vote(&s,regs,g,count));
    assert(coral_clock_vote(&s,regs,g,count-2));
    assert(coral_clock_level(&s,620,300,true)==count-2);
    assert(coral_clock_level(&s,480,340,true)==count-2);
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
    test_group(0,18,15);
    test_group(1,17,0);
    test_group(2,20,0);
    puts("PASS Pixel OSM tables, single-register votes, sensor loss and thermal recovery");
}
