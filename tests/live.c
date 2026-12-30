// SPDX-License-Identifier: MIT
// coral_live.h with a writer that takes its address only where a frame begins, a
// driver that looks every so often in the pause and readers that take their time.
// Nobody ever reads memory that is being written.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../drivers/coral_live.h"

int main(void)
{
    for (unsigned seed=0;seed<400;seed++) {
        struct coral_ring r;
        srandom(seed);
        coral_ring_start(&r);
        int given=0,writes=-1,holds[2]={-1,-1};         // The writer's register and where it is, the readers
        bool ended=false;
        uint64_t last[2]={0,0},reads=0,frames=0;
        unsigned slow=seed%4,readers=1+seed%2;
        for (unsigned t=0;t<20000;t++) {
            unsigned phase=t%33;
            if (phase==0) { assert(!ended); writes=given; }         // A frame begins
            for (unsigned i=0;i<readers;i++) if (phase<20 && holds[i]>=0) assert(holds[i]!=writes);
            if (phase==20) { ended=true; frames++; }                // It ends, and a pause follows
            // The driver, late at times but within the pause.
            if (ended && (random()%(1+slow)==0 || phase==32)) {
                uint64_t lost=r.lost;
                int at=coral_ring_ended(&r);
                ended=false;
                assert(at<0 ? r.lost==lost+1 && r.writing==writes : at==writes && r.writing!=writes);
                given=r.writing;
            }
            for (unsigned i=0;i<readers;i++) {
                if (holds[i]>=0) { if (random()%(8+20*(seed%5))==0) { coral_ring_give(&r,holds[i]); holds[i]=-1; } }
                else if ((holds[i]=coral_ring_take(&r,last[i]))>=0) {
                    assert(r.place[holds[i]].sequence>last[i]);
                    last[i]=r.place[holds[i]].sequence;
                    reads++;
                }
            }
        }
        assert(frames>600 && reads>frames/8 && r.done<=frames);
        // One reader never costs a frame.
        if (readers==1) assert(!r.lost && (seed%5 || reads>frames*9/10));
    }
    // Gain: the rear sensor's numbers as measured on the phone, and the ends.
    assert(!coral_gain_code(256,512) && coral_gain_code(341,512)==128 && coral_gain_code(4096,512)==480 && coral_gain_code(4096,1024)==960);
    assert(!coral_gain_code(0,1024) && coral_gain_code(~0u,1024)==960 && coral_gain_code(512,1024)==512);
    // Sixty a second become thirty, thirty stay.
    assert(coral_frame_least(1608,60100)==3222 && coral_frame_least(3128,30012)==3128);
    assert(coral_line_ns(3128,30012)==10652);
    struct coral_exposure e=coral_exposure((struct coral_exposure){.lines=100000,.gain=1,.frame=0},3000);
    assert(e.lines==11980 && e.frame==12000 && e.gain==256);
    e=coral_exposure((struct coral_exposure){.lines=0,.gain=9999,.frame=50000},3000);
    assert(e.lines==4 && e.frame==12000 && e.gain==4096);
    e=coral_exposure((struct coral_exposure){.lines=2980,.gain=300},3000);
    assert(e.lines==2980 && e.frame==3000 && e.gain==300);
    // From the wide lens to the tele and back: as much light in the picture as before.
    e=coral_exposure_carry((struct coral_exposure){.lines=3000,.gain=512},10000,9000,8);
    assert(e.lines==3333 && e.gain==1024);
    e=coral_exposure_carry(e,9000,10000,2);
    assert(e.lines>=2998 && e.lines<=3000 && e.gain==512);
    e=coral_exposure_carry((struct coral_exposure){.lines=10,.gain=4000},10000,9000,8);
    assert(e.gain==GAIN_MOST);
    puts("LIVE PASS");
}
