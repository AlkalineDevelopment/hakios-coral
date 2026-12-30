// SPDX-License-Identifier: APSL-2.0
// From a camera that is on to frames in memory: CSIPHY, CSID0's first raw path,
// IFE0's first write master (Titan 175). The numbers and the order follow
// iPadOS-nabu's camera_nabu_camss.h on the same SoC, see NOTICE.md. Every register
// of a clock that is changed is remembered and put back. tests/capture.c.
#pragma once
#include "coral_camera.h"

enum { CAP_PHY=0x0ac65000, CAP_CSID=0x0acb3000, CAP_IFE=0x0acaf000, CAP_GDSC=CAM_CC+0xa004, CAP_STREAM=0x840, CAP_STREAMS=0x620 };
enum coral_cap_code { CAP_OK, CAP_BUSY, CAP_DOMAIN, CAP_PLL, CAP_CLOCK, CAP_CSID_RESET, CAP_IFE_RESET, CAP_IFE_WRITE, CAP_SENSOR,
                      CAP_NO_FRAME, CAP_MEMORY, CAP_POWER, CAP_STUCK };
static const char *const coral_cap_words[]={"ok","in use","no power domain","PLL","clock","decoder reset","writer reset","writer register",
    "sensor","no frame","memory","supply","WRITER DOES NOT STOP"};
// Lines are whole 16 bytes in memory.
static inline uint32_t coral_cap_stride(uint32_t width) { return (width*10/8+15)&~15u; }

struct coral_cap {
    const struct coral_io *io;
    unsigned phy;                               // CSIPHY's number
    struct { uint32_t at,value; bool root; } was[40];
    unsigned kept;
    bool pll[2],domain,phy_on,csid_on,ife_on;
    uint32_t pll_was[2][14],gdsc,detail;
};
static inline uint32_t cap_get(struct coral_cap *c,uint32_t at) { return c->io->read(at); }
static inline void cap_put(struct coral_cap *c,uint32_t at,uint32_t v) { c->io->write(at,v); }
static inline bool cap_wait(struct coral_cap *c,uint32_t at,uint32_t mask,uint32_t want,unsigned us)
{
    for (unsigned i=0;;i+=10) {
        if ((cap_get(c,at)&mask)==want) return true;
        if (i>=us) { c->detail=at; return false; }
        c->io->pause(10);
    }
}

// ---- clocks ----------------------------------------------------------------
// PLL0 at 1200 and PLL3 at 800 MHz.
static const uint32_t cap_plls[2]={CAM_CC,CAM_CC+0x3000};
static const uint8_t cap_pll_regs[14]={0,4,8,0x0c,0x10,0x14,0x18,0x1c,0x20,0x24,0x28,0x2c,0x38,0x40};
static inline bool cap_pll_up(struct coral_cap *c,unsigned n)
{
    static const uint32_t l[2]={0x3e,0x29},part[2]={0x8000,0xaaaa},user[2]={0x3100,0x0100};
    const uint32_t want[14]={0,l[n],0x44,user[n],0x805,0xd0,0x20485699,0x2267,0x24,0,0,0x20,0,part[n]};
    uint32_t at=cap_plls[n],mode=cap_get(c,at);
    c->detail=at;
    if (mode&(1|1u<<20))        // On already. Good if it is at the same rate
        return (mode&(1u<<31|1))==(1u<<31|1) && cap_get(c,at+4)==l[n] && (cap_get(c,at+0x40)&0xffff)==part[n];
    for (unsigned i=0;i<14;i++) c->pll_was[n][i]=cap_get(c,at+cap_pll_regs[i]);
    c->pll[n]=true;
    cap_put(c,at,mode&~5u);
    for (unsigned i=1;i<14;i++) cap_put(c,at+cap_pll_regs[i],want[i]);
    cap_put(c,at,mode|1u<<23|4);
    cap_put(c,at+0x38,1);
    if (!cap_wait(c,at,1u<<31,1u<<31,1000)) return false;
    cap_put(c,at+0x0c,user[n]|7);
    cap_put(c,at,cap_get(c,at)|1);
    return true;
}
static inline bool cap_clock(struct coral_cap *c,uint32_t at,bool root,uint32_t want)
{
    uint32_t reg=at+(root ? 4 : 0),mask=root ? 0x371f : 1,old=cap_get(c,reg);
    c->detail=at;
    if (c->kept==sizeof(c->was)/sizeof(c->was[0])) return false;
    if ((old&mask)!=want) {
        c->was[c->kept].at=at;
        c->was[c->kept].value=old;
        c->was[c->kept++].root=root;
        cap_put(c,reg,(old&~mask)|want);
        if (root) cap_put(c,at,cap_get(c,at)|1);
    }
    return cap_wait(c,at,root ? 1u : 1u<<31|1,root ? 0 : 1,1000) && (cap_get(c,reg)&mask)==want;
}
static inline enum coral_cap_code cap_clocks_up(struct coral_cap *c)
{
    const uint32_t cc=CAM_CC,p=0x24*c->phy;
    const struct { uint32_t at; bool root; uint16_t want; } list[]={
        {0x0010b030,false,1},{0x0010b034,false,1},                              // Its two ways to memory
        {cc+0x7058,true,0x20e},{cc+0xc170,true,0x105},{cc+0xa064,true,0x301},   // Registers, network, receiver
        {cc+0x6004+p,true,0x203},{cc+0xa03c,true,0x301},{cc+0xa010,true,0x601}, // CSIPHY's timer 300, CSID and IFE 400 MHz
        {cc+0xc168,false,1},{cc+0xc18c,false,1},{cc+0x601c+p,false,1},{cc+0x6020+p,false,1},
        {cc+0xa080,false,1},{cc+0xa028,false,1},{cc+0xa07c,false,1},{cc+0xa054,false,1},
    };
    if ((cap_get(c,cc+0xa028)|cap_get(c,cc+0xa054)|cap_get(c,cc+0x6020+p))&1) return CAP_BUSY;
    c->gdsc=cap_get(c,CAP_GDSC);
    c->domain=true;
    cap_put(c,CAP_GDSC,c->gdsc&~1u);
    if (!cap_wait(c,CAP_GDSC,1u<<31,1u<<31,1000)) return CAP_DOMAIN;
    for (unsigned i=0;i<2;i++) if (!cap_pll_up(c,i)) return CAP_PLL;
    for (unsigned i=0;i<sizeof(list)/sizeof(list[0]);i++) if (!cap_clock(c,list[i].at,list[i].root,list[i].want)) return CAP_CLOCK;
    return CAP_OK;
}
static inline void cap_clocks_down(struct coral_cap *c)
{
    while (c->kept) {
        c->kept--;
        uint32_t at=c->was[c->kept].at;
        cap_put(c,at+(c->was[c->kept].root ? 4 : 0),c->was[c->kept].value);
        if (c->was[c->kept].root) {
            cap_put(c,at,cap_get(c,at)|1);
            (void)cap_wait(c,at,1,0,1000);
        }
    }
    for (unsigned n=2;n--;) if (c->pll[n]) {
        cap_put(c,cap_plls[n],cap_get(c,cap_plls[n])&~5u);
        for (unsigned i=1;i<14;i++) cap_put(c,cap_plls[n]+cap_pll_regs[i],c->pll_was[n][i]);
        cap_put(c,cap_plls[n],c->pll_was[n][0]);
        c->pll[n]=false;
    }
    if (c->domain) cap_put(c,CAP_GDSC,(cap_get(c,CAP_GDSC)&~1u)|(c->gdsc&1));
    c->domain=false;
}

// ---- the receiver of the camera's lanes --------------------------------------
static inline void cap_phy_up(struct coral_cap *c,unsigned lanes,unsigned settle)
{
    static const struct { uint8_t at,value; } lane[]={{4,0x0c},{0x2c,1},{0x34,0x0f},{0x1c,0x0a},{0x14,0x60},{0x3c,0xb8},{0x10,0x52},{0x60,0},{0x64,0x7f}};
    uint32_t phy=CAP_PHY+0x1000*c->phy,on=1u<<7;
    c->phy_on=true;
    cap_put(c,phy+0x800,1);
    c->io->pause(5000);
    cap_put(c,phy+0x800,0);
    cap_put(c,phy+0x818,1);
    cap_put(c,phy+0x81c,2);
    for (unsigned i=0;i<=lanes;i++) {
        bool clock=i==lanes;
        uint32_t at=phy+(clock ? 0x700 : 0x200*i);
        if (!clock) on|=1u<<2*i;
        for (unsigned j=0;j<sizeof(lane)/sizeof(lane[0]);j++) cap_put(c,at+lane[j].at,lane[j].value);
        cap_put(c,at,clock ? 0x80 : 0x90);
        cap_put(c,at+8,settle);
        cap_put(c,at+0x38,clock ? 0x1f : 0xfe);
        if (clock) { cap_put(c,at+0x28,4); cap_put(c,at+0x0c,0xa5); }
    }
    for (unsigned i=11;i<22;i++) cap_put(c,phy+0x800+4*i,0);
    cap_put(c,phy+0x814,on);
}

// ---- the decoder ------------------------------------------------------------
static inline bool cap_csid_up(struct coral_cap *c,unsigned lanes)
{
    static const struct { uint16_t status,cfg; uint32_t clear,prepare; } paths[]={{0x30,0x200,0x7fff,1},{0x40,0x300,0x7fff,2},{0x50,0x400,0x7fff,2},{0x60,0x500,0x7fff,2},{0xa0,0x700,0xffff,1}};
    const uint32_t s=CAP_CSID,rdi=s+0x300,cfg=0x2bu<<16|0xfu<<12|7;             // RAW10, as it comes
    cap_put(c,s+0x24,0);
    cap_put(c,s+0x28,0xfffffff);
    for (unsigned i=0;i<sizeof(paths)/sizeof(paths[0]);i++) {
        cap_put(c,s+paths[i].status+4,0);
        cap_put(c,s+paths[i].status+8,paths[i].clear);
        cap_put(c,s+paths[i].cfg,paths[i].prepare);
    }
    cap_put(c,s+0x104,0x80);
    cap_put(c,s+0x74,1);
    for (unsigned i=0;i<2;i++) {
        cap_put(c,s+0x78,1);
        cap_put(c,s+0x80,1);
        cap_put(c,s+0x10,i ? 1 : 0x1e);
        if (!cap_wait(c,s+0x70,1,1,100000)) { cap_put(c,s+0x74,0); return false; }
    }
    c->io->pause(3000);
    c->csid_on=true;
    cap_put(c,s+0x78,1);
    cap_put(c,s+0x28,0xfffffff);
    cap_put(c,s+0x48,0x7fff);
    cap_put(c,s+0x80,1);
    cap_put(c,s+0x74,0);
    cap_put(c,s+0x24,0);
    cap_put(c,s+0x44,0);
    cap_put(c,s+0x100,c->phy<<20|(lanes==2 ? 0x10u : 0x3210u)<<4|(lanes-1));
    cap_put(c,s+0x104,1u<<6|1);
    static const struct { uint8_t at,value; } path[]={{8,0},{4,2},{0x0c,0},{0x10,1},{0x14,0},{0x18,1},{0x24,0},{0x28,1},{0x2c,0},{0x30,1}};
    cap_put(c,rdi+8,0);
    cap_put(c,rdi,cfg);
    for (unsigned i=1;i<sizeof(path)/sizeof(path[0]);i++) cap_put(c,rdi+path[i].at,path[i].value);
    cap_put(c,rdi,cfg|1u<<31);
    cap_put(c,rdi+8,1);
    return true;
}

// ---- the writer -------------------------------------------------------------
static inline enum coral_cap_code cap_ife_up(struct coral_cap *c,uint32_t address)
{
    static const struct { uint16_t at; uint32_t value; bool back; } list[]={
        {0x2080,0,true},{0x200c,0xfffff,false},{0x211c,0,false},{0x2084,0xffffff,false},{0x225c,0xf,true},{0x221c,0xff01,true},
        {0x2220,0,true},{0x2224,0,true},{0x2228,0xff01,true},{0x2250,0,true},{0x2254,1,true},{0x2248,0,true},{0x224c,1,true},{0x2048,1,false},
    };
    const uint32_t f=CAP_IFE;
    cap_put(c,f+0x5c,1u<<31);
    cap_put(c,f+0x18,0x3fff);
    if (!cap_wait(c,f+0x6c,1u<<31,1u<<31,100000)) return CAP_IFE_RESET;
    cap_put(c,f+0x64,~0u);
    cap_put(c,f+0x68,~0u);
    cap_put(c,f+0x58,1);
    c->ife_on=true;
    for (unsigned i=0;i<sizeof(list)/sizeof(list[0]);i++) {
        cap_put(c,f+list[i].at,list[i].value);
        c->detail=f+list[i].at;
        if (list[i].back && cap_get(c,f+list[i].at)!=list[i].value) return CAP_IFE_WRITE;
    }
    cap_put(c,f+0x2214,address);
    cap_put(c,f+0x2258,0);
    cap_put(c,f+0x2208,3);
    c->detail=f+0x2208;
    if (cap_get(c,f+0x2208)!=3) return CAP_IFE_WRITE;
    cap_put(c,f+0x4ac,2);
    return CAP_OK;
}
// The next whole frame is at address. False after ms without one.
static inline bool cap_frame(struct coral_cap *c,uint32_t address,unsigned ms)
{
    const uint32_t f=CAP_IFE;
    for (unsigned i=0;!(cap_get(c,f+0x2060)&1);i++) {
        if (i>=ms) return false;
        c->io->pause(1000);
    }
    cap_put(c,f+0x2054,1);
    cap_put(c,f+0x2068,1);
    (void)cap_wait(c,f+0x2060,1,0,1000);
    cap_put(c,f+0x2214,address);
    cap_put(c,f+0x4ac,2);
    return true;
}
// The camera must be silent before. True when nothing writes into memory any more.
static inline bool cap_stop(struct coral_cap *c)
{
    const uint32_t s=CAP_CSID,f=CAP_IFE,phy=CAP_PHY+0x1000*c->phy;
    bool ok=true;
    if (c->csid_on) { cap_put(c,s+0x308,2); cap_put(c,s+0x300,0); cap_put(c,s+0x104,0); }
    if (c->phy_on) { cap_put(c,phy+0x814,0); cap_put(c,phy+0x818,0); }
    if (c->ife_on) {
        cap_put(c,f+0x2208,0);
        cap_put(c,f+0x4ac,2);
        cap_put(c,f+0x64,1u<<31);
        cap_put(c,f+0x58,1);
        cap_put(c,f+0x5c,1u<<31);
        cap_put(c,f+0x18,0x3fff);
        ok=cap_wait(c,f+0x6c,1u<<31,1u<<31,100000);
        cap_put(c,f+0x5c,0);
        cap_put(c,f+0x2048,0);
        cap_put(c,f+0x64,~0u);
        cap_put(c,f+0x58,1);
    }
    c->csid_on=c->phy_on=false;
    c->ife_on=!ok;
    return ok;
}

// ---- a picture to look at ------------------------------------------------------
static inline unsigned cap_pixel(const uint8_t *line,uint32_t x) { return (unsigned)line[x/4*5+x%4]<<2|(line[x/4*5+4]>>x%4*2&3); }
static inline unsigned cap_root(uint32_t v) { uint32_t r=0; for (uint32_t b=1u<<15;b;b>>=1) if ((r|b)*(r|b)<=v) r|=b; return r; }
// The sensor's own numbers, two in each pixel of a picture that keeps every bit:
// v = left | right<<10. tools/camera_raw.py on the Mac takes them apart.
static inline void coral_cap_pairs(const uint8_t *raw,uint32_t width,uint32_t height,uint32_t *out)
{
    uint32_t stride=coral_cap_stride(width);
    for (uint32_t y=0;y<height;y++) for (uint32_t x=0;x+1<width;x+=2)
        *out++=cap_pixel(raw+(size_t)y*stride,x)|cap_pixel(raw+(size_t)y*stride,x+1)<<10;
}
// Four neighbours of the sensor, red, two green and blue, make one pixel. Black at
// 64, colours evened out over the whole, brighter in the dark as eyes expect it.
// The average of the green, 0 to 1023, comes back for the exposure.
static inline unsigned coral_cap_develop(const uint8_t *raw,uint32_t width,uint32_t height,unsigned order,uint32_t *out)
{
    static const uint8_t red[4]={3,2,1,0};      // Its place among the four: BGGR, GBRG, GRBG, RGGB
    uint32_t stride=coral_cap_stride(width),count=0;
    uint64_t sum[3]={0};
    unsigned r=red[order&3],b=3-r,g=r==0 || r==3 ? 1 : 0;
#define CAP_AT(y,x,n) cap_pixel(raw+(size_t)((y)+((n)>>1))*stride,(x)+((n)&1))
#define CAP_LIGHT(v) ((v)>64 ? (v)-64 : 0)
    for (uint32_t y=0;y+1<height;y+=16) for (uint32_t x=0;x+1<width;x+=16,count++) {
        sum[0]+=CAP_LIGHT(CAP_AT(y,x,r));
        sum[1]+=CAP_LIGHT(CAP_AT(y,x,g));
        sum[2]+=CAP_LIGHT(CAP_AT(y,x,b));
    }
    unsigned gain[3];
    for (unsigned i=0;i<3;i++) {
        uint64_t v=sum[i] ? sum[1]*256/sum[i] : 256;
        gain[i]=v<128 ? 128 : v>1024 ? 1024 : (unsigned)v;
    }
    for (uint32_t y=0;y+1<height;y+=2) for (uint32_t x=0;x+1<width;x+=2) {
        unsigned v[3]={CAP_LIGHT(CAP_AT(y,x,r)),(CAP_LIGHT(CAP_AT(y,x,g))+CAP_LIGHT(CAP_AT(y,x,3-g)))/2,CAP_LIGHT(CAP_AT(y,x,b))};
        uint32_t pixel=0;
        for (unsigned i=0;i<3;i++) {
            unsigned w=v[i]*gain[i]/256;
            pixel=pixel<<8|cap_root((w>959 ? 959 : w)*65025/959);
        }
        *out++=pixel;
    }
#undef CAP_AT
#undef CAP_LIGHT
    return count ? (unsigned)(sum[1]/count) : 0;
}
