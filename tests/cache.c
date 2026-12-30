// SPDX-License-Identifier: MIT
// The processors' slice of the cache before the RAM: what is written, in which order, and
// that nothing is where the block is not the one we know.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_cache.h"

static uint32_t all[CORAL_CACHE_SPAN/4],bank[CORAL_CACHE_SPAN/4],before[CORAL_CACHE_SPAN/4];
static unsigned pauses;
static bool deaf;
// The hardware: it follows the request a little later.
static void later(void)
{
    if (deaf || ++pauses%3) return;
    if (all[CORAL_CACHE_ASK/4]==2) all[CORAL_CACHE_STATE/4]=1;
    if (all[CORAL_CACHE_ASK/4]==4) all[CORAL_CACHE_STATE/4]=2;
}
static void fresh(void)
{
    memset(all,0,sizeof(all));
    memset(bank,0,sizeof(bank));
    all[CORAL_CACHE_VERSION/4]=0x01000000;
    bank[CORAL_CACHE_COUNT/4]=4u<<28|5;
    all[CORAL_CACHE_NONE/4]=1u<<1|1u<<9;
    all[(0x21000+8*12)/4]=0xfffu<<16;                   // The GPU's
    all[(12*0x1000+4)/4]=1;
}

int main(void)
{
    struct coral_cache c;
    fresh();
    assert(coral_cache_init(&c,all,bank) && !coral_cache_is_on(&c));
    memcpy(before,all,sizeof(all));
    assert(coral_cache_turn(&c,false,later) && !memcmp(before,all,sizeof(all)));        // Off already: no write
    assert(coral_cache_turn(&c,true,later) && coral_cache_is_on(&c));
    assert(all[0x2100c/4]==(12288u<<16|0x18) && all[0x21008/4]==0x0fff0000 && all[0x1000/4]==2);
    assert(all[0x21f00/4]==1u<<9);                      // The others' bits stay
    unsigned changed=0;
    for (unsigned i=0;i<CORAL_CACHE_SPAN/4;i++) changed+=all[i]!=before[i];
    assert(changed==5);                                 // Two attributes, the bit, the request, the state
    memcpy(before,all,sizeof(all));
    assert(coral_cache_turn(&c,true,later) && !memcmp(before,all,sizeof(all)));
    assert(coral_cache_turn(&c,false,later) && !coral_cache_is_on(&c) && all[0x1000/4]==4);
    assert(all[(12*0x1000+4)/4]==1);
    deaf=true;
    assert(!coral_cache_turn(&c,true,later));           // Says so, and does not wait for ever
    deaf=false;

    fresh(); all[CORAL_CACHE_VERSION/4]=0; assert(!coral_cache_init(&c,all,bank) && !coral_cache_turn(&c,true,later));
    fresh(); all[CORAL_CACHE_VERSION/4]=0x04010000; assert(!coral_cache_init(&c,all,bank));
    fresh(); bank[CORAL_CACHE_COUNT/4]=2u<<28; assert(!coral_cache_init(&c,all,bank));
    assert(!coral_cache_init(&c,NULL,bank) && !coral_cache_init(&c,all,NULL) && !coral_cache_is_on(&c));

    // The walk comes by every line once and returns to its start.
    uint32_t *lines=calloc(CORAL_CACHE_LINES,64);
    unsigned char *seen=calloc(CORAL_CACHE_LINES,1);
    for (unsigned i=0;i<CORAL_CACHE_LINES;i++) lines[i*16]=coral_cache_next(i);
    unsigned at=0;
    for (unsigned i=0;i<CORAL_CACHE_LINES;i++) { assert(!seen[at]); seen[at]=1; at=coral_cache_walk(lines,at,1); }
    assert(!at);
    free(lines); free(seen);
    puts("CACHE PASS");
}
