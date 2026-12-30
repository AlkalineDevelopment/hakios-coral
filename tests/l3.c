// SPDX-License-Identifier: MIT
// The processors' shared cache: which speed goes with which processor speed, the
// firmware's table with everything that may be wrong with it, and the request.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../drivers/coral_l3.h"

static uint32_t regs[CORAL_L3_SPAN/4];
static const unsigned steps[]={300000,403200,499200,614400,710400,806400,902400,998400,1075200,1171200,1267200,1344000,
                               1420800,1536000,1612800};
enum { STEPS=sizeof(steps)/sizeof(*steps) };
static uint32_t *row(unsigned i) { return &regs[(CORAL_OSM_LUT+i*CORAL_OSM_STRIDE)/4]; }
static void table(unsigned at)
{
    for (unsigned i=0;i<CORAL_OSM_ROWS;i++) {
        unsigned khz=steps[i<STEPS ? i : STEPS-1];
        *row(i)=4u<<16|(khz==300000 ? 0 : 0x40000000u+khz/19200);
    }
    regs[0]=1;
    regs[CORAL_OSM_REQUEST/4]=at;
}
static bool refused(void)
{
    struct coral_l3 c;
    bool ok=coral_l3_init(&c,regs);
    assert(ok || (!c.base && !coral_l3_mhz(&c) && !coral_l3_vote(&c,1613,0)));
    return !ok;
}

int main(void)
{
    // The device tree's pairs, and a speed between two of them belongs to the upper one.
    assert(coral_l3_for(0,300000)==300 && coral_l3_for(0,576000)==499 && coral_l3_for(0,1113600)==998);
    assert(coral_l3_for(0,1785600)==1613 && coral_l3_for(0,1555200)==1536);
    assert(coral_l3_for(1,710400)==614 && coral_l3_for(1,1286400)==998 && coral_l3_for(1,2419200)==1613);
    assert(coral_l3_for(2,825600)==614 && coral_l3_for(2,1401600)==998 && coral_l3_for(2,2419200)==1536);
    assert(coral_l3_for(2,2841600)==1613 && coral_l3_for(2,3000000)==1613 && !coral_l3_for(3,2841600));

    struct coral_l3 c;
    table(0);
    assert(coral_l3_init(&c,regs) && c.count==STEPS && !c.level && coral_l3_mhz(&c)==300);
    for (unsigned g=0;g<3;g++) for (unsigned i=0;i<14 && coral_l3_map[g][i].cpu;i++) {
        unsigned mhz=coral_l3_map[g][i].l3;     // Every speed of the map is a step of the table
        assert((c.khz[coral_l3_level(&c,mhz)]+500)/1000==mhz);
    }
    assert(coral_l3_floor(0,true)==1536 && coral_l3_floor(998,true)==1536 && coral_l3_floor(1613,true)==1613);
    assert(!coral_l3_floor(0,false) && coral_l3_floor(998,false)==998 && c.khz[coral_l3_level(&c,CORAL_L3_MOVING)]==1536000);
    // Up at once. Down only after 20 ms in which less was enough all the time.
    assert(coral_l3_vote(&c,1613,1000) && regs[CORAL_OSM_REQUEST/4]==STEPS-1 && coral_l3_mhz(&c)==1613);
    assert(coral_l3_vote(&c,300,20000) && c.level==STEPS-1);
    assert(coral_l3_vote(&c,1613,20500) && coral_l3_vote(&c,300,40400) && c.level==STEPS-1);
    assert(coral_l3_vote(&c,998,40500) && coral_l3_mhz(&c)==998 && regs[CORAL_OSM_REQUEST/4]==7);
    assert(coral_l3_vote(&c,0,90000) && !regs[CORAL_OSM_REQUEST/4]);
    assert(coral_l3_vote(&c,5000,90000) && c.level==STEPS-1);

    // Someone else's request, or a controller that is off, ends it without another write.
    regs[CORAL_OSM_REQUEST/4]=3;
    assert(!coral_l3_vote(&c,300,200000) && regs[CORAL_OSM_REQUEST/4]==3 && !coral_l3_mhz(&c));
    assert(!coral_l3_vote(&c,1613,300000) && regs[CORAL_OSM_REQUEST/4]==3);
    table(2);
    assert(coral_l3_init(&c,regs) && c.level==2);
    regs[0]=0;
    assert(!coral_l3_vote(&c,1613,1) && regs[CORAL_OSM_REQUEST/4]==2);

    // Tables that are not this chip's
    assert(!coral_l3_init(&c,NULL));
    table(0); regs[0]=UINT32_MAX; assert(refused());
    table(0); regs[0]=0; assert(refused());
    table(STEPS); assert(refused());
    table(0); regs[CORAL_OSM_REQUEST/4]=UINT32_MAX; assert(refused());
    table(0); *row(5)=UINT32_MAX; assert(refused());
    table(0); *row(5)=*row(3); assert(refused());
    table(0); *row(4)=*row(3); assert(refused());                               // Ends too early
    table(0); *row(0)=*row(1); assert(refused());
    table(0); for (unsigned i=STEPS;i<CORAL_OSM_ROWS;i++) *row(i)=0x40000000u+90; assert(refused());    // 1728 MHz
    table(0); assert(!refused());

    // The walk comes by every line once and returns to its start.
    uint32_t *lines=calloc(CORAL_L3_LINES,64);
    uint8_t *seen=calloc(CORAL_L3_LINES,1);
    assert(lines && seen);
    coral_l3_chain(lines);
    unsigned at=0,near=0;
    for (unsigned i=0;i<CORAL_L3_LINES;i++) {
        assert(!seen[at]++);
        unsigned to=coral_l3_walk(lines,at,1),far=to>at ? to-at : at-to;
        if (far<8) near++;
        at=to;
    }
    assert(!at && near<64 && !coral_l3_walk(lines,0,CORAL_L3_LINES));
    free(lines); free(seen);
    puts("PASS Coral shared cache: speeds, table, request and walk");
}
