// SPDX-License-Identifier: MIT
// Random buffers against a plain owner list: none overlaps another, crosses
// from one bank into the next or leaves the two, and all of it comes back.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_pool.h"

static struct coral_pool pool;
static struct { uint64_t at,bytes; } held[4096];
static uint16_t owner[CORAL_POOL_PAGES];
static bool dirty[CORAL_POOL_PAGES];               // What is really in the page

int main(void)
{
    unsigned sum=0;
    for (unsigned b=0;b<CORAL_POOL_BANKS;b++) {
        assert(!(coral_gpu_pool[b].start%CORAL_POOL_BLOCK) && !(coral_gpu_pool[b].end%CORAL_POOL_BLOCK));
        assert(coral_gpu_pool[b].end<=0xbcc00000);                  // iOS's bank starts at 0xc0000000
        assert(coral_gpu_pool[b].end<=coral_gpu_private.start || coral_gpu_pool[b].start>=coral_gpu_private.end);
        sum+=coral_pool_bank_pages(b);
    }
    assert(sum==CORAL_POOL_PAGES && sizeof(coral_gpu_pool)/sizeof(*coral_gpu_pool)==CORAL_POOL_BANKS);
    for (unsigned i=0;i<CORAL_POOL_PAGES;i++) assert(coral_pool_page(coral_pool_address(i))==i);
    assert(coral_pool_page(0xa4600000)==CORAL_POOL_PAGES && coral_pool_page(0xc0000000)==CORAL_POOL_PAGES);
    assert(!coral_pool_take(&pool,0) && !coral_pool_take(&pool,4096) && !coral_pool_take(&pool,257ull<<20));

    srandom(1);
    unsigned refused=0,wiping=0,wiped_at=0,ahead=0,late=0;
    for (unsigned i=0;i<CORAL_POOL_PAGES;i++) dirty[i]=true;     // As the boot loader left it
    for (unsigned n=0;n<60000;n++) {
        // The wiping thread, a step at a time between the others' calls.
        {
            if (wiping) {
                for (unsigned i=0;i<wiping;i++) { assert(!owner[wiped_at+i]); dirty[wiped_at+i]=false; }
                coral_pool_wiped(&pool,wiped_at,wiping);
                wiping=0;
            } else {
                unsigned before=pool.taken;
                wiping=coral_pool_wipe_next(&pool,&wiped_at);
                assert(wiping<=CORAL_POOL_WIPE && pool.taken==before);
            }
        }
        unsigned k=(unsigned)random()%4096;
        if (held[k].bytes) {
            unsigned at=coral_pool_page(held[k].at);
            for (unsigned i=0;i<held[k].bytes/CORAL_POOL_PAGE;i++) { assert(owner[at+i]==k+1); owner[at+i]=0; dirty[at+i]=true; }
            assert(coral_pool_give(&pool,held[k].at,held[k].bytes) && !coral_pool_give(&pool,held[k].at,held[k].bytes));
            held[k].bytes=0;
            continue;
        }
        uint64_t bytes=(uint64_t)(1+random()%(random()%8 ? 40 : 500))*CORAL_POOL_PAGE,a=coral_pool_take(&pool,bytes);
        if (!a) { refused++; continue; }
        unsigned at=coral_pool_page(a);
        assert(at<CORAL_POOL_PAGES && coral_pool_page(a+bytes-1)==at+bytes/CORAL_POOL_PAGE-1);
        for (unsigned i=0;i<bytes/CORAL_POOL_PAGE;i++) { assert(!owner[at+i] && (!wiping || at+i<wiped_at || at+i>=wiped_at+wiping)); owner[at+i]=(uint16_t)(k+1); }
        // What is not wiped yet is, before the program gets it. No page of another's is left.
        unsigned end=at+(unsigned)(bytes/CORAL_POOL_PAGE);
        for (unsigned i=at,m;(m=coral_pool_unclean(&pool,&i,end));i+=m) for (unsigned j=0;j<m;j++) { assert(dirty[i+j]); dirty[i+j]=false; late++; }
        for (unsigned i=at;i<end;i++) { assert(!dirty[i]); ahead++; }
        held[k].at=a; held[k].bytes=bytes;
    }
    if (wiping) coral_pool_wiped(&pool,wiped_at,wiping);
    assert(late && ahead>2*late);
    assert(refused && pool.most>CORAL_POOL_PAGES*3/4);
    for (unsigned k=0;k<4096;k++) if (held[k].bytes) assert(coral_pool_give(&pool,held[k].at,held[k].bytes));
    assert(!pool.taken && coral_pool_take(&pool,256ull<<20)==coral_gpu_pool[0].start && !coral_pool_take(&pool,75ull<<20));
    puts("pool PASS");
}
