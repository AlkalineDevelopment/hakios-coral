// SPDX-License-Identifier: MIT
// coral_capture.h against registers that answer as the blocks do. What was changed
// goes back, whichever step fails, and a picture keeps its colours.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_capture.h"

enum { GOOD, NO_DOMAIN, NO_LOCK, NO_CLOCK, NO_CSID, NO_IFE, NO_FRAME, NO_STOP, FAULTS };
static unsigned fault,phy;
static struct { uint32_t at,value,first; } reg[400];
static unsigned regs,writes,resets;
static uint32_t *word(uint32_t at)
{
    for (unsigned i=0;i<regs;i++) if (reg[i].at==at) return &reg[i].value;
    assert(regs<400);
    uint32_t v=at==CAP_GDSC ? 1 : at==CAM_CC || at==CAM_CC+0x3000 ? 0 : (at*2654435761u)>>8&0x00ff0000;
    reg[regs]=(typeof(reg[0])){at,v,v};
    return &reg[regs++].value;
}
static bool clocks(uint32_t at) { return at>>16==0x0ad0 || at>>12==0x0010b; }
static uint32_t get(uint32_t at)
{
    uint32_t v=*word(at);
    if (at==CAP_GDSC) return !(v&1) && fault!=NO_DOMAIN ? v|1u<<31 : v;
    if ((at==CAM_CC || at==CAM_CC+0x3000) && v&4 && *word(at+0x38)&1 && fault!=NO_LOCK) return v|1u<<31;
    if (at==CAM_CC+0xa028 && fault==NO_CLOCK) return v|1u<<31;
    if (at==CAP_CSID+0x70) return *word(CAP_CSID+0x10) && fault!=NO_CSID;
    if (at==CAP_IFE+0x6c) return *word(CAP_IFE+0x18)==0x3fff && fault!=NO_IFE && !(fault==NO_STOP && resets>1) ? 1u<<31 : 0;
    if (at==CAP_IFE+0x2060) return fault!=NO_FRAME && !(*word(CAP_IFE+0x2054)&1);
    return v;
}
static void put(uint32_t at,uint32_t v)
{
    // Nothing but the camera's gates, its clocks, the one receiver, CSID0 and IFE0.
    assert(clocks(at) || (at>=CAP_PHY+0x1000*phy && at<CAP_PHY+0x1000*phy+0x1000) ||
           (at>=CAP_CSID && at<CAP_CSID+0x1000) || (at>=CAP_IFE && at<CAP_IFE+0x4000));
    writes++;
    if (clocks(at)) v&=~(1u<<31);      // Theirs to say, not ours
    resets+=at==CAP_IFE+0x18;
    if (at>>16==0x0ad0 && v&1 && (at-CAM_CC)>0x4000 && at!=CAP_GDSC && *word(at+4)!=0 && (at&3)==0 && (v&1u<<31)==0) {
        static const uint16_t roots[]={0x7058,0xc170,0xa064,0x6004,0x6028,0x604c,0xa03c,0xa010};
        for (unsigned i=0;i<8;i++) if (at==CAM_CC+roots[i]) v&=~1u;     // Taken at once
    }
    *word(at)=v;
}
static void nap(unsigned us) { (void)us; if (*word(CAP_IFE+0x2054)&1) *word(CAP_IFE+0x2054)=0; }
static const struct coral_io io={get,put,nap};

static void clocks_as_before(void)
{
    for (unsigned i=0;i<regs;i++) if (clocks(reg[i].at)) {
        if (reg[i].value!=reg[i].first) printf("%#x was %#x, is %#x\n",reg[i].at,reg[i].first,reg[i].value);
        assert(reg[i].value==reg[i].first);
    }
}
static void run(void)
{
    static struct coral_cap c;
    regs=writes=resets=0;
    c=(struct coral_cap){.io=&io,.phy=phy};
    enum coral_cap_code e=cap_clocks_up(&c);
    assert(e==(fault==NO_DOMAIN ? CAP_DOMAIN : fault==NO_LOCK ? CAP_PLL : fault==NO_CLOCK ? CAP_CLOCK : CAP_OK));
    if (!e) {
        assert((*word(CAM_CC+0x6004+0x24*phy+4)&0x371f)==0x203 && *word(CAM_CC+0x6020+0x24*phy)&1);
        cap_phy_up(&c,phy==2 ? 2 : 4,18);
        assert(*word(CAP_PHY+0x1000*phy+0x814)==(phy==2 ? 0x85u : 0xd5u));
        if (!cap_csid_up(&c,phy==2 ? 2 : 4)) { assert(fault==NO_CSID); e=CAP_CSID_RESET; }
        else assert(*word(CAP_CSID+0x100)==(phy<<20|(phy==2 ? 0x101u : 0x32103u)));
    }
    if (!e) {
        e=cap_ife_up(&c,0x40000000);
        assert(e==(fault==NO_IFE ? CAP_IFE_RESET : CAP_OK));
    }
    if (!e) assert(cap_frame(&c,0x40000000,3)==(fault!=NO_FRAME));
    assert(cap_stop(&c)==(fault!=NO_STOP));
    if (fault==NO_STOP) { assert(c.ife_on); return; }       // Nobody takes its clocks away then
    cap_clocks_down(&c);
    clocks_as_before();
}

static void colours(void)
{
    // Four fields of one colour each, on a sensor of each order.
    enum { W=64, H=32 };
    static const unsigned light[3]={300,700,500};           // Red, green, blue over black
    static const char *const orders[4]={"BGGR","GBRG","GRBG","RGGB"};
    static uint8_t raw[80*H];
    static uint32_t out[W/2*H/2];
    assert(coral_cap_stride(W)==80 && coral_cap_stride(2016)==2528);
    for (unsigned o=0;o<4;o++) {
        memset(raw,0,sizeof(raw));
        for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x++) {
            char ch=orders[o][(y&1)*2+(x&1)];
            unsigned v=64+(ch=='R' ? light[0] : ch=='G' ? light[1] : light[2]);
            if (y<16 && x>=32) v=64;                        // A dark corner
            uint8_t *p=raw+y*80+x/4*5;
            p[x%4]=(uint8_t)(v>>2);
            p[4]|=(uint8_t)((v&3)<<x%4*2);
        }
        unsigned green=coral_cap_develop(raw,W,H,o,out);
        assert(green>400 && green<700);
        // Evened out, a field of one colour is grey. The corner is black.
        uint32_t p=out[(H/2-1)*(W/2)],k=out[W/2-1];
        int r=p>>16&255,g=p>>8&255,b=p&255;
        assert(abs(r-g)<4 && abs(b-g)<4 && g>200 && !(k&0xffffff));
    }
    static uint32_t pairs[W/2*H];
    coral_cap_pairs(raw,W,H,pairs);
    for (unsigned y=0;y<H;y++) for (unsigned x=0;x<W;x+=2)
        assert(pairs[y*W/2+x/2]==(cap_pixel(raw+y*80,x)|cap_pixel(raw+y*80,x+1)<<10) && !(pairs[y*W/2+x/2]>>20));
    assert(cap_root(0)==0 && cap_root(65025)==255 && cap_root(65024)==254);
}

int main(int argc,char **argv)
{
    (void)argc; (void)argv;
    setbuf(stdout,NULL);
    for (phy=0;phy<3;phy++) for (fault=GOOD;fault<FAULTS;fault++) run();
    // Somebody else's clock is left alone.
    phy=1; fault=GOOD; regs=0;
    *word(CAM_CC+0xa054)|=1;
    struct coral_cap c={.io=&io,.phy=1};
    writes=0;
    assert(cap_clocks_up(&c)==CAP_BUSY && !writes);
    colours();
    puts("CAPTURE PASS");
}
