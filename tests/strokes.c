// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "../user/contact.h"

static struct contact_test input;
static void record(unsigned kind, unsigned id, unsigned x, unsigned y)
{
    struct hakios_touch data={.type=kind,.finger=id,.x=x,.y=y};
    trace_record(&input,&data);
}

int main(void)
{
    record(HAKIOS_BUTTON_DOWN,1,0,0);
    record(HAKIOS_BUTTON_UP,1,0,0);
    assert(!input.count && input.keys.count==2);
    record(HAKIOS_TOUCH_DOWN,9,65535,65535);
    record(HAKIOS_TOUCH_DOWN,4,0,0);
    assert(input.held==2);
    record(HAKIOS_TOUCH_MOVE,9,64000,65400);
    record(HAKIOS_TOUCH_UP,9,64000,65400);
    assert(input.held==1 && input.taps==1 && !input.drags && input.moves==1);
    for (unsigned i=0; i<1024; ++i)
        record(HAKIOS_TOUCH_MOVE,4,i*63,i*63);
    record(HAKIOS_TOUCH_UP,4,64449,64449);
    assert(input.count==1029 && input.taps==1 && input.drags==1 && input.moves==1025);
    assert(input.lifts==2 && !input.held && !input.invalid);
    assert(input.trail[4].action==HAKIOS_TOUCH_UP);
    record(HAKIOS_TOUCH_MOVE,4,10000,50000);
    record(HAKIOS_TOUCH_UP,10,0,0);
    record(HAKIOS_TOUCH_DOWN,2,0,65536);
    record(0x100,0,0,0);
    assert(input.invalid==4 && !input.held && input.count==1029);
    puts("PASS gesture queue: overlap, drift, long drags, wraparound, buttons and malformed samples");
}
