// SPDX-License-Identifier: MIT
// The display change on a model: registers take effect at a frame, a frame
// comes every period, and a buffer on the panel must not be drawn into.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_rate.h"
#include "../drivers/coral_scan.h"

static uint32_t reg[0x98000/4],live[2][8];
static uint64_t clock_ns,period=16700000;
static bool dead_flush,dead_dsi,stuck_dsi,opened,wants_open,wants_low;
static unsigned light;
static unsigned changes;
static uint32_t packet[2];

static void latch(void)
{
    if (dead_flush || !(reg[SCAN_CTL_FLUSH/4]&3)) return;
    for (unsigned p=0;p<2;p++) {
        uint32_t v=scan_pipe(p)/4;
        live[p][0]=reg[v+PIPE_ADDRESS/4]; live[p][1]=reg[v+PIPE_SIZE/4]; live[p][2]=reg[v+PIPE_XY/4];
        live[p][3]=reg[v+PIPE_STRIDE/4]; live[p][4]=reg[v+(PIPE_SCALER+SCALER_MODE)/4]&1;
    }
    reg[SCAN_CTL_FLUSH/4]=0;
    changes++;
}
static void pass(uint64_t ns)
{
    uint64_t before=clock_ns/period;
    clock_ns+=ns;
    if (clock_ns/period!=before) latch();
}
static uint32_t rd(uint32_t off)
{
    assert(off%4==0 && off<sizeof(reg));
    pass(300);
    if (off==SCAN_DSI+DSI_STATUS && !stuck_dsi) reg[off/4]=clock_ns%period<period/2 ? 4 : 0;   // A picture is on its way
    if (off==SCAN_INTF+INTF_LINE) return (uint32_t)(clock_ns%period*3056/period);
    return reg[off/4];
}
static void wr(uint32_t off,uint32_t v)
{
    assert(off%4==0 && off<sizeof(reg) && off!=0x201c);    // Never a start by software
    pass(300);
    if (off==SCAN_DSI+DSI_INTERRUPTS) { reg[off/4]&=~(v&1); return; }
    reg[off/4]=v;
    if (off==SCAN_DSI+DSI_DMA_START && !dead_dsi) {
        assert(reg[(SCAN_DSI+DSI_DMA_BASE)/4]==CORAL_SCAN_FB+SCAN_COMMAND && reg[(SCAN_DSI+DSI_DMA_BYTES)/4]==8);
        assert(!(reg[(SCAN_DSI+DSI_STATUS)/4]&4) || stuck_dsi);
        assert(!(reg[(SCAN_DSI+DSI_DMA_CONTROL)/4]>>26&1)==!wants_low);
        if (packet[0]==0xc0390002) {
            assert(packet[1]==0xffff3053 || packet[1]==0xffff2053);
            if (opened || !wants_open) period=packet[1]&0x1000 ? 11150000 : 16700000;
        } else if ((packet[1]&255)==0xf0) {
            assert(packet[0]==0xc0390003 && (packet[1]==0xff5a5af0 || packet[1]==0xffa5a5f0));
            opened=packet[1]==0xff5a5af0;
        }
        else {
            assert(packet[0]==0xc0390003 && (packet[1]&0xff0000ff)==0xff000051);
            light=(packet[1]>>8&255)<<8|(packet[1]>>16&255);
        }
        reg[(SCAN_DSI+DSI_INTERRUPTS)/4]|=1;
    }
}
static uint64_t now(void) { return clock_ns; }
static void nap(unsigned us) { pass(1000ull*us); }
static const struct coral_scan_io io={rd,wr,now,nap};

static void fresh(void)
{
    memset(reg,0,sizeof(reg));
    clock_ns=1000000000;
    period=16700000;
    dead_flush=dead_dsi=false;
    changes=0;
    reg[0]=0x50010000;
    reg[SCAN_CTL_LAYER0/4]=0x01000005; reg[SCAN_CTL_LAYER1/4]=0x01000028;
    for (unsigned p=0;p<2;p++) {
        uint32_t v=scan_pipe(p)/4;
        reg[v+PIPE_ADDRESS/4]=CORAL_SCAN_FB; reg[v+PIPE_STRIDE/4]=5760; reg[v+PIPE_XY/4]=p*720;
        reg[v+PIPE_SIZE/4]=reg[v+PIPE_OUT/4]=3040u<<16|720; reg[v+PIPE_SCALER/4]=0x1004;
        for (unsigned c=0;c<3;c++) reg[v+(PIPE_REQUEST+16*c)/4]=0x111*(c+1);
    }
    reg[(SCAN_INTF+INTF_LINES)/4]=3056;
    reg[(SCAN_INTF+INTF_AUTO)/4]=0x80000001;
    reg[SCAN_DSI/4]=0x20040001; reg[(SCAN_DSI+DSI_CONTROL)/4]=5;
    reg[(SCAN_DSI+DSI_DMA_CONTROL)/4]=1u<<26; reg[(SCAN_DSI+DSI_TRIGGERS)/4]=0x32;
}

static bool near(uint64_t a,uint64_t b) { return a+b/500>b && a<b+b/500; }

static void rates(void)
{
    // A clock's change, a film and a movement.
    struct coral_motion m={0};
    uint64_t t=1000000;
    assert(!coral_motion_frame(&m,t) && !coral_motion_frame(&m,t+=11000) && !coral_motion_frame(&m,t+=1000000));
    for (unsigned i=0;i<100;i++) assert(!coral_motion_frame(&m,t+=33300));
    assert(!coral_motion_frame(&m,t+=16700) && coral_motion_frame(&m,t+=16700));
    for (unsigned i=0;i<100;i++) assert(coral_motion_frame(&m,t+=11100));
    assert(!coral_motion_frame(&m,t+=33300) && !coral_motion_frame(&m,t-1));
    // Nothing yet, a touch, a movement after it, and a clock read just before either.
    assert(!coral_rate_left(5000,0,0) && coral_rate_left(5000,5000,0)==2000 && coral_rate_left(5000,5001,0)==2000);
    assert(coral_rate_left(6500,5000,0)==500 && coral_rate_left(6999,5000,0)==1 && !coral_rate_left(7000,5000,0));
    assert(coral_rate_left(7000,5000,6000)==1000 && coral_rate_left(7000,6000,5000)==1000);
    assert(coral_rate_dim(false,299) && !coral_rate_dim(false,300) && coral_rate_dim(true,339) && !coral_rate_dim(true,340));
}

int main(void)
{
    rates();
    struct coral_scan s;
    static const struct { uint32_t off,value; enum coral_scan_code want; } odd[]={
        {0,0x70000000,SCAN_BLOCK},{SCAN_CTL_LAYER1,0,SCAN_LAYERS},{SCAN_VIG0+PIPE_ADDRESS,0x9c000000,SCAN_SOURCE},
        {SCAN_VIG1+PIPE_STRIDE,4320,SCAN_SOURCE},{SCAN_VIG1+PIPE_XY,0,SCAN_SHAPE},{SCAN_VIG0+PIPE_SIZE,3120u<<16|720,SCAN_SHAPE},
        {SCAN_VIG1+PIPE_SCALER,0x1002,SCAN_SCALER},{SCAN_VIG0+PIPE_SCALER+SCALER_MODE,1,SCAN_SCALER},
        {SCAN_INTF+INTF_AUTO,1,SCAN_REFRESH},{SCAN_INTF+INTF_LINES,0,SCAN_REFRESH},
    };
    for (unsigned i=0;i<sizeof(odd)/sizeof(*odd);i++) {
        fresh();
        reg[odd[i].off/4]=odd[i].value;
        assert(coral_scan_check(&s,&io,828,1792)==odd[i].want && !changes);
    }
    fresh();
    assert(coral_scan_check(&s,&io,1440,3040)==SCAN_SMALL && coral_scan_check(&s,&io,827,1792)==SCAN_SMALL);
    assert(coral_scan_check(&s,&io,1284,2778)==SCAN_SMALL);         // Three do not fit
    assert(coral_scan_check(&s,&io,828,1792)==SCAN_OK && s.stride==3328 && s.bytes==0x5b0000);
    // Every buffer lies behind ABL's picture, before the packet, and alone.
    assert(coral_scan_address(&s,1)>=CORAL_SCAN_FB+SCAN_HIGH*SCAN_STRIDE);
    for (unsigned b=1;b<=SCAN_BUFFERS;b++) {
        assert(coral_scan_address(&s,b)%65536==0);
        if (b>1) assert(coral_scan_address(&s,b)==coral_scan_address(&s,b-1)+s.bytes);
    }
    assert(coral_scan_address(&s,SCAN_BUFFERS)+s.bytes<=CORAL_SCAN_FB+SCAN_COMMAND && SCAN_COMMAND+0x1000<=CORAL_SCAN_ROOM);

    // 60 Hz as found, 90 after the command, and every DSI register back.
    assert(coral_scan_measure(&s) && near(s.period,16700000));
    assert(coral_scan_rate(&s,packet,true,SCAN_BARE) && coral_scan_measure(&s) && near(s.period,11150000));
    assert(coral_scan_rate(&s,packet,false,SCAN_BARE) && coral_scan_measure(&s) && near(s.period,16700000));
    // A panel that listens only while its settings are open. They are closed after.
    wants_open=true;
    assert(coral_scan_rate(&s,packet,true,SCAN_BARE) && period==16700000);
    assert(coral_scan_rate(&s,packet,true,SCAN_OPENED) && period==11150000 && !opened);
    wants_low=true;
    assert(coral_scan_rate(&s,packet,false,SCAN_OPENED_LOW) && period==16700000 && !opened);
    assert(reg[(SCAN_DSI+DSI_DMA_CONTROL)/4]==1u<<26 && reg[(SCAN_DSI+DSI_TRIGGERS)/4]==0x32);
    wants_open=wants_low=false;
    // Told another period, the next start is right from the first look on.
    assert(coral_scan_rate(&s,packet,true,SCAN_BARE));
    s.period=11150000;
    nap(20000);
    for (unsigned i=0;i<20;i++) {
        while (clock_ns%period*3056/period<8) nap(10);
        uint64_t off=coral_scan_next(&s,clock_ns)%period;
        assert(off<period/40 || off>period-period/40);
        nap(3001);
    }
    assert(reg[(SCAN_DSI+DSI_DMA_CONTROL)/4]==1u<<26 && reg[(SCAN_DSI+DSI_TRIGGERS)/4]==0x32);
    static const unsigned levels[][2]={{0,0},{4,4},{255,255},{256,256},{1023,1023},{5000,1023}};
    for (unsigned i=0;i<sizeof(levels)/sizeof(*levels);i++)
        assert(coral_scan_light(&s,packet,levels[i][0]) && light==levels[i][1]);
    stuck_dsi=true; reg[(SCAN_DSI+DSI_STATUS)/4]=4;
    assert(coral_scan_light(&s,packet,77) && light==77);            // Never idle: sent all the same
    stuck_dsi=false;
    assert(!coral_scan_command(&s,packet,0,0,false) && !coral_scan_command(&s,packet,0,5,false));
    for (unsigned i=0;i<200;i++) {
        uint64_t at=clock_ns,next=coral_scan_next(&s,at),off=next%period;
        assert(next>at && next<=at+period+period/50 && (off<period/40 || off>period-period/40));
        nap(7001);
    }
    // Frames. The one being drawn is never on the panel or about to be.
    for (unsigned f=0;f<50;f++) {
        unsigned b=coral_scan_back(&s);
        assert(b && b!=s.shown && live[0][0]!=coral_scan_address(&s,b));
        nap(f%7*1500);
        coral_scan_show(&s);
        assert(s.waiting);
    }
    assert(coral_scan_back(&s));
    assert(live[0][0]==live[1][0] && live[0][1]==(1792u<<16|414) && live[1][1]==live[0][1] && !live[0][2] && live[1][2]==414);
    assert(live[0][3]==3328 && live[0][4] && live[1][4] && !s.late);
    uint32_t q=(SCAN_VIG1+PIPE_SCALER)/4;
    assert(reg[q+4]==(414u<<21)/720 && reg[q+5]==(uint32_t)((1792ull<<21)/3040) && reg[q+6]==reg[q+4] && reg[q+18]==(3040u<<16|720));
    // The report at the end sees what ABL left.
    coral_scan_restore(&s);
    assert(!s.on && live[0][0]==CORAL_SCAN_FB && live[0][1]==(3040u<<16|720) && live[1][2]==720 && live[1][3]==5760 && !live[0][4]);
    for (unsigned c=0;c<3;c++) assert(reg[(SCAN_VIG0+PIPE_REQUEST+16*c)/4]==0x111*(c+1));
    unsigned was=changes;
    coral_scan_restore(&s);
    assert(changes==was);
    // A panel that stops taking changes, and one that ignores the command.
    fresh();
    assert(!coral_scan_check(&s,&io,828,1792));
    assert(coral_scan_back(&s)==1);
    coral_scan_show(&s);
    dead_flush=true;
    assert(!coral_scan_back(&s) && s.late==1);
    dead_dsi=true;
    assert(!coral_scan_rate(&s,packet,true,SCAN_BARE));
    reg[(SCAN_DSI+DSI_CONTROL)/4]=1;
    assert(!coral_scan_rate(&s,packet,true,SCAN_BARE));
    puts("scan PASS");
}
