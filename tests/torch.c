// SPDX-License-Identifier: MIT
// coral_torch.h against a flash part that can fail at any access. The LEDs never get
// more than 100 mA each, or 300 for a photograph and not for long, and nothing that
// goes wrong leaves them on.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_torch.h"

static uint8_t reg[256],warm[256];
static int fail_at,accesses,stuck=-1;
static unsigned most=1000;
static unsigned ma(unsigned i) { return ((reg[0x43+i]&0x7f)+1)*((reg[0x47]>>2*i&3)==3 ? 50 : 125); }    // Tenths
static bool lit(void) { return reg[0x46]&0x80 && reg[0x4c]&3; }
static void check(void) { if (lit()) for (unsigned i=0;i<2;i++) assert(ma(i)<=most && reg[0x40+i]==0x13 && !(reg[0x49+i]&4)); }
static bool rd(uint8_t r,uint8_t *v) { *v=reg[r]; return ++accesses!=fail_at; }
static bool wr(uint8_t r,uint8_t v)
{
    assert((r>=0x40 && r<=0x41) || (r>=0x43 && r<=0x44) || r==0x46 || r==0x47 || (r>=0x49 && r<=0x4a) || r==0x4c);
    if (++accesses==fail_at) return false;
    if (r!=stuck) reg[r]=v;
    check();
    return true;
}
static bool heat(uint8_t r,uint8_t *v) { *v=warm[r]; return ++accesses!=fail_at; }
static const struct coral_torch_io io={rd,wr,heat};
static struct coral_torch t;
static void fresh(void)
{
    memset(reg,0,sizeof(reg));
    memset(warm,0,sizeof(warm));
    reg[4]=0x18; reg[0x43]=reg[0x44]=0x50; reg[0x49]=reg[0x4a]=4;
    warm[5]=9;
    accesses=0; fail_at=0; stuck=-1;
}
int main(void)
{
    static const struct { uint32_t level; unsigned tenths; } steps[]={{1,50},{50,50},{100,100},{200,200},{250,250},{500,500},{1000,1000},{9999,1000}};
    fresh();
    assert(coral_torch_find(&t,&io));
    for (unsigned i=0;i<sizeof(steps)/sizeof(steps[0]);i++) {
        assert(coral_torch_set(&t,steps[i].level) && lit() && (reg[0x4c]&3)==3 && ma(0)==steps[i].tenths && ma(1)==ma(0));
        assert(coral_torch_well(&t));
    }
    assert(coral_torch_set(&t,0) && !lit() && !t.lit && coral_torch_set(&t,0));
    // One access that fails, wherever it is: out, and it stays out.
    for (int at=2;;at++) {
        fresh();
        assert(coral_torch_find(&t,&io));
        fail_at=at;
        bool ok=coral_torch_set(&t,700) && coral_torch_well(&t);
        if (accesses<at) { assert(ok); break; }
        assert(!ok && !lit() && t.broken && !coral_torch_set(&t,700) && !lit());
    }
    // Heat, a broken LED, a weak battery, a register that does not take.
    const struct { uint8_t *where,value; } bad[]={{&warm[8],0x10},{&reg[0x10],1},{&reg[8],4},{&reg[9],0x10}};
    for (unsigned i=0;i<4;i++) {
        fresh();
        assert(coral_torch_find(&t,&io) && coral_torch_set(&t,1000));
        *bad[i].where=bad[i].value;
        assert(!coral_torch_well(&t) && !lit() && t.why);
    }
    fresh();
    stuck=0x44;
    assert(coral_torch_find(&t,&io) && !coral_torch_set(&t,300) && !lit());
    fresh();
    reg[4]=0x10;
    assert(!coral_torch_find(&t,&io) && !coral_torch_set(&t,300) && !lit());
    // A photograph's light: three times as much, over after a second and a half, then a pause.
    fresh();
    assert(coral_torch_find(&t,&io) && coral_torch_set(&t,3000) && ma(0)==1000);
    most=3000;
    uint64_t at=5000;
    assert(coral_torch_allowed(&t,9999,at)==3000 && coral_torch_set(&t,3000) && ma(0)==3000 && ma(1)==3000);
    assert(coral_torch_allowed(&t,3000,at+1499)==3000);
    assert(!coral_torch_allowed(&t,3000,at+1500) && coral_torch_set(&t,0) && !lit());
    assert(coral_torch_allowed(&t,3000,at+1600)==1000 && !t.photo && coral_torch_set(&t,3000) && ma(0)==1000);
    assert(coral_torch_allowed(&t,3000,at+3500)==3000);
    assert(coral_torch_allowed(&t,0,at+3700)==0 && !t.photo && coral_torch_allowed(&t,3000,at+5699)==1000 && coral_torch_allowed(&t,3000,at+5700)==3000);
    // However it is asked for: in any ten seconds not more than three such lights
    unsigned bright=0;
    memset(&t,0,sizeof(t));
    for (uint64_t ms=100;ms<10100;ms++) bright+=coral_torch_allowed(&t,ms%700<650 ? 3000 : ms&1,ms)>1000;
    assert(bright>0 && bright<=4500);
    puts("TORCH PASS");
}
