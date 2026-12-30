// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "../drivers/coral_reason.h"
static uint8_t reg[256];
static int fail_at,n,writes;
static bool stuck;
static bool rd(uint8_t r,uint8_t *v) { *v=reg[r]; return ++n!=fail_at; }
static bool wr(uint8_t r,uint8_t v) { assert(r==0x8f); writes++; if (++n==fail_at) return false; if (!stuck) reg[r]=v; return true; }
static const struct coral_reason_io io={rd,wr};
static void fresh(uint8_t note) { reg[4]=1; reg[5]=4; reg[0x8f]=note; n=writes=fail_at=0; stuck=false; }
int main(void)
{
    for (unsigned note=0;note<256;note++) {
        fresh((uint8_t)note);
        assert(coral_reason_set(&io,BOOTNOTE_FASTBOOT) && reg[0x8f]==((note&1)|4) && writes==1);
        assert(coral_reason_set(&io,BOOTNOTE_NONE) && reg[0x8f]==(note&1));
    }
    // Another reason, another block: nothing is written.
    for (unsigned r=0;r<256;r++) if (r!=0 && r!=2) { fresh(16); assert(!coral_reason_set(&io,(uint8_t)r) && !writes); }
    fresh(16); reg[4]=0x0b; assert(!coral_reason_set(&io,2) && !writes);
    fresh(16); reg[5]=1; assert(!coral_reason_set(&io,2) && !writes);
    for (int at=1;at<=5;at++) { fresh(16); fail_at=at; assert(!coral_reason_set(&io,2)); }
    fresh(16); stuck=true; assert(!coral_reason_set(&io,2));
    puts("REASON PASS");
}
