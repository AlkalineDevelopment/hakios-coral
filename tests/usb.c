// SPDX-License-Identifier: MIT
// The controller's side of the control endpoint and a host that enumerates,
// reads the log and asks for a restart. Then the SMMU entry.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_usb.h"

enum { AT=0x9e7f4000 };
static _Alignas(16) uint8_t mem[USB_AREA];
static uint32_t reg[DWC_BYTES/4],events,put;
static struct { bool on; uint32_t trb; } armed[2];
static bool stalled,dead;
static char logtext[10000];

static void tell(uint32_t e) { *(uint32_t *)(mem+put)=e; put=(put+4)%USB_EVENT_BYTES; events+=4; }
static uint32_t rd(uint32_t off)
{
    assert(off%4==0 && off<DWC_BYTES);
    return off==DWC_EVENT_COUNT ? events : reg[off/4];
}
static void wr(uint32_t off,uint32_t v)
{
    assert(off%4==0 && off<DWC_BYTES);
    if (off==DWC_EVENT_COUNT) { assert(v<=events); events-=v; return; }
    if (off==DWC_CONTROL && v>>30&1) v=0;       // The reset is over at once
    reg[off/4]=v;
    if (off<DWC_COMMAND || off%16!=12) return;
    unsigned ep=(off-DWC_COMMAND)/16;
    assert(ep<2 && v&DEP_ACTIVE);
    if (dead) return;
    reg[off/4]=v&~(uint32_t)DEP_ACTIVE;
    if ((v&15)==DEP_STALL) { stalled=true; armed[0].on=armed[1].on=false; }
    if ((v&15)==DEP_START) {
        uint32_t at=reg[(DWC_COMMAND+16*ep+4)/4];
        assert(!reg[(DWC_COMMAND+16*ep+8)/4] && at-AT<USB_AREA && !armed[ep].on);
        armed[ep].on=true;
        armed[ep].trb=at-AT;
    }
}
static void nap(unsigned us) { (void)us; }
static unsigned text(char *out,unsigned room) { return (unsigned)snprintf(out,room,"90HZ OK"); }
static unsigned recording;
static unsigned frames(char *out,unsigned room,uint32_t from) { (void)from; return room>2 ? (out[0]='H',out[1]='\n',2u) : 0; }
static bool record(unsigned ms) { if (ms>200) return false; recording=ms; return true; }
static unsigned stacked;
static bool stacks(unsigned pid) { stacked=pid; return true; }
static unsigned logs(char *out,unsigned room,uint32_t from)
{
    unsigned n=from<sizeof(logtext) ? (unsigned)sizeof(logtext)-from : 0;
    if (n>room) n=room;
    memcpy(out,logtext+from,n);
    return n;
}
static unsigned steps;
static bool modem(unsigned n) { if (!n || (n>21 && (n<101 || n>105))) return false; steps=n; return true; }
static unsigned picture(char *out,unsigned room,uint32_t from) { return logs(out,room,from+1); }
static unsigned hand[3];
static bool hands(unsigned what,unsigned value,unsigned index) { hand[0]=what; hand[1]=value; hand[2]=index; return value!=9; }
static const struct coral_usb_io io={rd,wr,nap,text,logs,frames,record,stacks,modem,picture,hands};
static const struct coral_usb_io plain={rd,wr,nap,text,logs,frames,record,stacks,NULL,NULL,NULL};
static struct coral_usb u;
static unsigned asked;
static bool media(unsigned n) { if (n>11) return false; asked=n; return true; }

// One finished transfer of the kind the host's next step needs.
static uint32_t *finish(unsigned ep,uint32_t kind)
{
    uint32_t *t=(uint32_t *)(mem+armed[ep].trb);
    assert(armed[ep].on && t[3]&1 && (t[3]&0x3f0)==kind && t[0]-AT<USB_AREA && !t[1]);
    armed[ep].on=false;
    tell(ep<<1|1<<6);
    return t;
}
// The whole of a control transfer. The number of bytes, or -1 for a refusal.
static int ask(uint8_t type,uint8_t what,uint16_t value,uint16_t index,uint16_t length,void *out)
{
    stalled=false;
    uint32_t *t=finish(0,TRB_SETUP);
    uint8_t s[8]={type,what,(uint8_t)value,(uint8_t)(value>>8),(uint8_t)index,(uint8_t)(index>>8),(uint8_t)length,(uint8_t)(length>>8)};
    memcpy(mem+(t[0]-AT),s,8);
    coral_usb_poll(&u);
    if (stalled) return -1;
    int n=0;
    if (length) {
        t=finish(1,TRB_DATA);
        n=(int)t[2];
        assert(n<=length && t[0]-AT+t[2]<=USB_AREA && (n==length || n%64 || !n));
        if (out) memcpy(out,mem+(t[0]-AT),(size_t)n);
        coral_usb_poll(&u);
    }
    unsigned ep=length ? 0 : 1;
    tell(ep<<1|3<<6|2<<12);
    coral_usb_poll(&u);
    (void)finish(ep,length ? TRB_STATUS3 : TRB_STATUS2);
    coral_usb_poll(&u);
    return n;
}
static void plug(void)
{
    memset(reg,0,sizeof(reg));
    memset(armed,0,sizeof(armed));
    events=put=0;
    dead=false;
    reg[DWC_GCTL/4]=2<<12;
    assert(coral_usb_start(&u,&io,mem,AT) && armed[0].on);
    coral_usb_run(&u);
    assert(reg[DWC_CONTROL/4]>>31 && reg[DWC_EVENT_LOW/4]==AT && reg[DWC_ENDPOINTS/4]==3);
    tell(1|1<<8);
    tell(1|2<<8);
    coral_usb_poll(&u);
    assert(u.resets==1 && !events);
}

static uint32_t smmu[CORAL_APPS_SMMU_BYTES/4];
static unsigned writes;
static uint32_t srd(uint32_t o) { return smmu[o/4]; }
static void swr(uint32_t o,uint32_t v) { writes++; smmu[o/4]=v; }

int main(void)
{
    uint8_t b[8192];
    for (unsigned i=0;i<sizeof(logtext);i++) logtext[i]=(char)('A'+i%26);
    plug();
    assert(ask(0x80,6,1<<8,0,8,b)==8 && b[7]==64);
    assert(ask(0,5,17,0,0,NULL)==0 && (reg[DWC_CONFIG/4]>>3&127)==17);
    assert(ask(0x80,6,1<<8,0,18,b)==18 && b[8]==0x09 && b[9]==0x12 && b[17]==1);
    assert(ask(0x80,6,2<<8,0,255,b)==18 && b[2]==18 && b[4]==1 && b[13]==0 && b[14]==0xff);
    assert(ask(0x80,6,3<<8,0,255,b)==4 && ask(0x80,6,3<<8|2,0x409,255,b)==34 && b[2]=='P');
    assert(ask(0x80,6,3<<8|9,0x409,255,b)==-1 && ask(0x80,6,6<<8,0,10,b)==-1);   // The endpoint lives on
    assert(ask(0,9,1,0,0,NULL)==0 && u.configured && ask(0x80,8,0,0,1,b)==1 && b[0]==1);
    assert(ask(0x80,0,0,0,2,b)==2 && ask(0x21,10,0,0,0,NULL)==-1 && ask(0,7,0,0,18,NULL)==-1);
    assert(ask(0xc0,CORAL_USB_TEXT,0,0,512,b)==7 && !memcmp(b,"90HZ OK",7));
    // The log in pieces, with never more than one buffer in an answer.
    unsigned at=0;
    for (int n;(n=ask(0xc0,CORAL_USB_LOG,(uint16_t)at,(uint16_t)(at>>16),8192,b))>0;at+=(unsigned)n) {
        assert(n<=USB_LOG_MOST);
        assert(!memcmp(b,logtext+at,(size_t)n));
    }
    assert(at==sizeof(logtext));
    // The modem: only an allowed number of steps, without data, and only where it is built in.
    assert(ask(0x40,CORAL_USB_MODEM,0,0,0,NULL)==-1 && ask(0x40,CORAL_USB_MODEM,22,0,0,NULL)==-1);
    assert(ask(0x40,CORAL_USB_MODEM,2,1,0,NULL)==-1 && ask(0xc0,CORAL_USB_MODEM,2,0,8,b)==-1 && !steps);
    assert(ask(0x40,CORAL_USB_MODEM,2,0,0,NULL)==0 && steps==2);
    u.io=&plain;
    assert(ask(0x40,CORAL_USB_MODEM,2,0,0,NULL)==-1);
    assert(ask(0x40,CORAL_USB_SHOT,0,0,0,NULL)==-1 && ask(0xc0,CORAL_USB_PICTURE,0,0,24,b)==-1);
    u.io=&io;
    // The screen and the finger: both words arrive, never with data, and the picture is only read.
    assert(ask(0x40,CORAL_USB_FROM,0xfedc,0x1234,0,NULL)==0 && hand[0]==CORAL_USB_FROM && hand[1]==0xfedc && hand[2]==0x1234);
    assert(ask(0x40,CORAL_USB_GESTURE,9,0,0,NULL)==-1 && ask(0x40,CORAL_USB_KEY,1,0,2,NULL)==-1);
    hand[0]=0;
    assert(ask(0x40,CORAL_USB_PICTURE,0,0,0,NULL)==-1 && ask(0xc0,CORAL_USB_SHOT,0,0,8,b)==-1 && !hand[0]);
    assert(ask(0xc0,CORAL_USB_PICTURE,5,0,24,b)==24 && !memcmp(b,logtext+6,24));
    // Only the exact words restart, and only once the Mac has its answer.
    assert(ask(0x40,CORAL_USB_RESTART,0,0,0,NULL)==-1 && ask(0x40,CORAL_USB_RESTART,CORAL_USB_WORD1,0,0,NULL)==-1);
    assert(ask(0xc0,CORAL_USB_RESTART,CORAL_USB_WORD1,CORAL_USB_WORD2,8,b)==-1 && !u.leaving && !u.restart);
    assert(ask(0x40,CORAL_USB_RESTART,CORAL_USB_WORD1,CORAL_USB_WORD2,4,b)==-1 && !u.restart);
    assert(!ask(0x80,6,0,0,0,NULL) || !u.restart);
    assert(ask(0x40,CORAL_USB_RESTART,CORAL_USB_WORD1,CORAL_USB_WORD2,0,NULL)==0 && u.restart && !u.fastboot);
    u.restart=u.leaving=false;
    assert(ask(0x40,CORAL_USB_RESTART,CORAL_USB_WORD1,CORAL_USB_WORD3,0,NULL)==0 && u.restart && u.fastboot);
    plug();
    tell(1);
    coral_usb_poll(&u);
    assert(!u.configured);
    // Sound and cameras: without data, only what is allowed, and only where they are built in.
    assert(ask(0x40,CORAL_USB_MEDIA,2,0,0,NULL)==-1);
    coral_usb_media=media;
    assert(ask(0x40,CORAL_USB_MEDIA,12,0,0,NULL)==-1 && ask(0x40,CORAL_USB_MEDIA,2,1,0,NULL)==-1);
    assert(ask(0xc0,CORAL_USB_MEDIA,2,0,8,b)==-1 && !asked && ask(0x40,CORAL_USB_MEDIA,2,0,0,NULL)==0 && asked==2);
    // Many events wrap round the buffer.
    for (unsigned i=0;i<3000;i++) assert(ask(0x80,0,0,0,2,b)==2);
    // A host port, and a controller that stops answering.
    reg[DWC_GCTL/4]=1<<12;
    assert(!coral_usb_start(&u,&io,mem,AT));
    plug();
    dead=true;
    armed[0].on=false;
    usb_await_setup(&u);
    assert(u.broken);

    // Four entries of ABL's, banks 0 to 3. The first free pair is taken.
    smmu[0x20/4]=94; smmu[0x24/4]=6u<<28|56;
    uint32_t first=0x80000;
    for (unsigned i=0;i<4;i++) {
        smmu[(0x800+4*i)/4]=1u<<31|(0x300+i*0x20); smmu[(0xc00+4*i)/4]=i;
        smmu[(0x1000+4*i)/4]=0x1f000; smmu[(first+i*0x1000)/4]=0xe0;
    }
    static uint32_t before[CORAL_APPS_SMMU_BYTES/4];
    memcpy(before,smmu,sizeof(smmu));
    assert(!coral_usb_stream(srd,swr) && writes==5);
    assert(smmu[0x810/4]==(1u<<31|0x140) && smmu[0xc10/4]==4 && smmu[0x1010/4]==0x1f000 && smmu[(first+0x4000)/4]==0xe0);
    unsigned changed=0;
    for (unsigned i=0;i<sizeof(smmu)/4;i++) changed+=smmu[i]!=before[i];
    assert(changed==5);
    writes=0;
    assert(coral_usb_stream(srd,swr)==2 && !writes);        // Taken now
    memcpy(smmu,before,sizeof(smmu));
    smmu[0x804/4]=1u<<31|0x7fffu<<16;                       // One entry that matches everything
    assert(coral_usb_stream(srd,swr)==2 && !writes);
    memcpy(smmu,before,sizeof(smmu));
    for (unsigned i=0;i<94;i++) smmu[(0x800+4*i)/4]=1u<<31|(0x1000+i);
    assert(coral_usb_stream(srd,swr)==3 && !writes);
    smmu[0x20/4]=0;
    assert(coral_usb_stream(srd,swr)==1);
    puts("USB PASS");
}
