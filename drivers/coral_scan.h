// SPDX-License-Identifier: APSL-2.0
// Page flips, hardware scaling and 90 Hz on the Pixel 4 XL panel. Adapted
// 2026-12-29 from Project Relish's SweetFramebuffer.cpp (page flip, QSEED3
// and patch 0199) and checked against the factory tree. See NOTICE.md.
// ABL leaves a command mode panel that refreshes by itself: VIG0 feeds the
// left half and VIG1 the right one through CTL0, and INTF1 starts a frame at
// every tear signal. A start by software wedges that, so none is ever sent.
// Every access goes through coral_scan_io. tests/scan.c has the model.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CORAL_SCAN_FB      0x9c400000u      // ABL's picture, 1440 x 3040 x 4
#define CORAL_SCAN_ROOM    0x02400000u      // Its whole reservation, 36 MiB
enum {
    SCAN_WIDE=1440, SCAN_HIGH=3040, SCAN_STRIDE=5760, SCAN_HALF=720, SCAN_BUFFERS=3,
    SCAN_FIRST=0x010c0000, SCAN_COMMAND=0x023f0000,     // From the start of the reservation
};
enum {      // From the display block at 0x0ae00000
    SCAN_VERSION=0, SCAN_CTL_LAYER0=0x2000, SCAN_CTL_LAYER1=0x2004, SCAN_CTL_FLUSH=0x2018,
    SCAN_VIG0=0x5000, SCAN_VIG1=0x7000, SCAN_INTF=0x6b800, SCAN_DSI=0x94000,
    PIPE_SIZE=0x00, PIPE_XY=0x08, PIPE_OUT=0x0c, PIPE_ADDRESS=0x14, PIPE_STRIDE=0x24, PIPE_REQUEST=0x108,
    PIPE_SCALER=0xa00, SCALER_MODE=0x04, SCALER_STEP=0x10, SCALER_PRELOAD=0x20, SCALER_SOURCE=0x40, SCALER_PHASE=0x90,
    INTF_LINES=0x294, INTF_LINE=0x2b0, INTF_AUTO=0x2b4,
    DSI_CONTROL=0x04, DSI_STATUS=0x08, DSI_DMA_CONTROL=0x3c, DSI_DMA_BASE=0x48, DSI_DMA_BYTES=0x4c, DSI_TRIGGERS=0x84,
    DSI_DMA_START=0x90, DSI_INTERRUPTS=0x110,
    SCAN_BOTH=3,        // The flush bits of VIG0 and VIG1
};
enum coral_scan_code {
    SCAN_OK, SCAN_SMALL, SCAN_BLOCK, SCAN_LAYERS, SCAN_SOURCE, SCAN_SHAPE, SCAN_SCALER, SCAN_REFRESH, SCAN_STUCK,
};

struct coral_scan_io {
    uint32_t (*read)(uint32_t off);
    void (*write)(uint32_t off,uint32_t value);     // Complete before the next access
    uint64_t (*now)(void);                          // Nanoseconds
    void (*pause)(unsigned us);
};
struct coral_scan {
    const struct coral_scan_io *io;
    uint32_t wide,high,stride,bytes;
    uint32_t saved[2][7];
    unsigned shown,drawing;     // 0 is ABL's picture, then 1 to SCAN_BUFFERS
    bool on,waiting;
    uint32_t lines;
    uint64_t period,began;      // Nanoseconds, a frame and the start of one
    unsigned late;
};

static inline uint32_t scan_pipe(unsigned p) { return p ? SCAN_VIG1 : SCAN_VIG0; }
static inline uint32_t coral_scan_address(const struct coral_scan *s,unsigned b)
{
    return b ? CORAL_SCAN_FB+SCAN_FIRST+(b-1)*s->bytes : CORAL_SCAN_FB;
}

// Reads only. Anything but the arrangement above keeps the old copy.
static inline enum coral_scan_code coral_scan_check(struct coral_scan *s,const struct coral_scan_io *io,
                                                    uint32_t wide,uint32_t high)
{
    *s=(struct coral_scan){.io=io,.wide=wide,.high=high,.stride=(wide*4+63)&~63u};
    s->bytes=(s->stride*high+0xffff)&~0xffffu;
    if (!wide || wide%2 || wide>=SCAN_WIDE || !high || high>=SCAN_HIGH ||
        SCAN_FIRST+(uint64_t)SCAN_BUFFERS*s->bytes>SCAN_COMMAND) return SCAN_SMALL;
    if (io->read(SCAN_VERSION)>>28!=5) return SCAN_BLOCK;
    if (!io->read(SCAN_CTL_LAYER0) || !io->read(SCAN_CTL_LAYER1)) return SCAN_LAYERS;
    for (unsigned p=0;p<2;p++) {
        uint32_t v=scan_pipe(p),half=(uint32_t)SCAN_HIGH<<16|SCAN_HALF;
        if (io->read(v+PIPE_ADDRESS)!=CORAL_SCAN_FB || io->read(v+PIPE_STRIDE)!=SCAN_STRIDE) return SCAN_SOURCE;
        if (io->read(v+PIPE_SIZE)!=half || io->read(v+PIPE_OUT)!=half ||
            io->read(v+PIPE_XY)!=p*SCAN_HALF) return SCAN_SHAPE;
        uint32_t version=io->read(v+PIPE_SCALER);
        // Version 1.2 has its phases elsewhere.
        if (version>>12!=1 || version==0x1002 || (io->read(v+PIPE_SCALER+SCALER_MODE)&1)) return SCAN_SCALER;
        s->saved[p][0]=half;
        s->saved[p][1]=p*SCAN_HALF;
        s->saved[p][2]=SCAN_STRIDE;
        for (unsigned c=0;c<3;c++) s->saved[p][3+c]=io->read(v+PIPE_REQUEST+16*c);
        s->saved[p][6]=io->read(v+PIPE_SCALER+SCALER_MODE);
    }
    s->lines=io->read(SCAN_INTF+INTF_LINES)&0xffff;
    if (!(io->read(SCAN_INTF+INTF_AUTO)>>31) || s->lines<1000 || s->lines>4000) return SCAN_REFRESH;
    return SCAN_OK;
}

// One command to the panel, a long write of up to four bytes, by DMA from the
// end of the reservation, beside the pictures, as ABL sends its own. `low` is
// the link's low power mode.
static inline bool coral_scan_command(const struct coral_scan *s,volatile uint32_t *packet,uint32_t data,unsigned bytes,bool low)
{
    const struct coral_scan_io *io=s->io;
    uint32_t control=io->read(SCAN_DSI+DSI_CONTROL);
    if (!bytes || bytes>4 || io->read(SCAN_DSI)>>24!=0x20 || (control&5)!=5) return false;
    // Between two pictures, as Linux does. After 20 ms the controller sorts it out.
    for (unsigned i=0;i<400 && (io->read(SCAN_DSI+DSI_STATUS)&4);i++) io->pause(50);
    packet[0]=0xc0390000|bytes;     // Long write, last packet
    packet[1]=bytes<4 ? data|~0u<<8*bytes : data;
    uint32_t dma=io->read(SCAN_DSI+DSI_DMA_CONTROL),triggers=io->read(SCAN_DSI+DSI_TRIGGERS);
    io->write(SCAN_DSI+DSI_INTERRUPTS,io->read(SCAN_DSI+DSI_INTERRUPTS)|1);
    io->write(SCAN_DSI+DSI_DMA_CONTROL,(dma&~(1u<<31|1u<<30|1u<<26))|1u<<28|(low ? 1u<<26 : 0));
    io->write(SCAN_DSI+DSI_TRIGGERS,(triggers&~7u)|4);
    io->write(SCAN_DSI+DSI_DMA_BASE,CORAL_SCAN_FB+SCAN_COMMAND);
    io->write(SCAN_DSI+DSI_DMA_BYTES,8);
    io->write(SCAN_DSI+DSI_DMA_START,1);
    bool done=false;
    for (unsigned i=0;i<500 && !(done=io->read(SCAN_DSI+DSI_INTERRUPTS)&1);i++) io->pause(200);
    io->write(SCAN_DSI+DSI_INTERRUPTS,io->read(SCAN_DSI+DSI_INTERRUPTS)|1);
    io->write(SCAN_DSI+DSI_TRIGGERS,triggers);
    io->write(SCAN_DSI+DSI_DMA_CONTROL,dma);
    return done;
}
// 53 30 for 90 Hz against 53 20 for 60. Nothing else differs between the two
// timings in the factory tree. Google's driver (dsi_panel_switch.c, read, not
// copied) opens the panel's settings before and closes them after. It also loads
// a color table for each rate, which is not done here.
enum coral_scan_way { SCAN_BARE, SCAN_OPENED, SCAN_OPENED_LOW, SCAN_WAYS };
static inline bool coral_scan_rate(const struct coral_scan *s,volatile uint32_t *packet,bool fast,enum coral_scan_way way)
{
    bool low=way==SCAN_OPENED_LOW,open=way!=SCAN_BARE;
    if (open && !coral_scan_command(s,packet,0x5a5af0,3,low)) return false;
    bool sent=coral_scan_command(s,packet,fast ? 0x3053 : 0x2053,2,low);
    return (!open || coral_scan_command(s,packet,0xa5a5f0,3,low)) && sent;
}
// Brightness, high byte first: 4 to 1023 in the factory tree. 0 is black. The
// panel's sunlight mode, 53 e0, is not used.
enum { CORAL_LIGHT_MIN=4, CORAL_LIGHT_MAX=1023 };
static inline bool coral_scan_light(const struct coral_scan *s,volatile uint32_t *packet,uint32_t raw)
{
    if (raw>CORAL_LIGHT_MAX) raw=CORAL_LIGHT_MAX;
    return coral_scan_command(s,packet,0x51|(raw>>8)<<8|(raw&255)<<16,3,false);
}

// The shortest time between two starts that at least three agree with. A
// start that was missed only makes a longer one.
static inline bool coral_scan_measure(struct coral_scan *s)
{
    const struct coral_scan_io *io=s->io;
    uint64_t gap[24],start=0,limit=io->now()+250000000,least=0,sum=0;
    unsigned n=0,agree=0;
    uint32_t before=io->read(SCAN_INTF+INTF_LINE)&0xffff;
    while (n<24 && io->now()<limit) {
        uint32_t line=io->read(SCAN_INTF+INTF_LINE)&0xffff;
        uint64_t at=io->now();
        if (line+16<before) {
            if (start) {
                gap[n]=at-start;
                if (gap[n]>5000000 && (!least || gap[n]<least)) least=gap[n];
                n++;
            }
            start=at;
        }
        before=line;
        io->pause(20);
    }
    for (unsigned i=0;i<n;i++)
        if (least && gap[i]>=least && gap[i]<=least+least/50) { sum+=gap[i]; agree++; }
    if (agree<3 || sum/agree<8000000 || sum/agree>25000000) return false;
    s->period=sum/agree;
    s->began=start;
    return true;
}

// The next start of a frame after `now`. The line counter corrects the phase.
static inline uint64_t coral_scan_next(struct coral_scan *s,uint64_t now)
{
    uint64_t period=__atomic_load_n(&s->period,__ATOMIC_RELAXED);     // Another thread changes the rate
    uint32_t line=s->io->read(SCAN_INTF+INTF_LINE)&0xffff;
    if (line>=8 && line<s->lines) s->began=now-line*period/s->lines;
    if (now<=s->began) return s->began;
    return s->began+((now-s->began)/period+1)*period;
}

static inline bool scan_taken(struct coral_scan *s)
{
    if (!s->waiting) return true;
    if (s->io->read(SCAN_CTL_FLUSH)&SCAN_BOTH) return false;
    s->waiting=false;
    return true;
}
// Up to 30 ms, nearly three frames at 90 Hz.
static inline bool scan_settle(struct coral_scan *s)
{
    for (unsigned i=0;!scan_taken(s);i++) {
        if (i==300) { s->late++; return false; }
        s->io->pause(100);
    }
    return true;
}

// A buffer the panel neither shows nor is about to. Zero if the last change
// was never taken.
static inline unsigned coral_scan_back(struct coral_scan *s)
{
    if (!scan_settle(s)) return 0;
    s->drawing=s->shown%SCAN_BUFFERS+1;
    return s->drawing;
}

// Bilinear, no tables. Each half of the source goes to one half of the panel.
static inline void scan_scaled(const struct coral_scan *s)
{
    uint32_t half=s->wide/2,size=s->high<<16|half;
    uint32_t across=(uint32_t)(((uint64_t)half<<21)/SCAN_HALF),down=(uint32_t)(((uint64_t)s->high<<21)/SCAN_HIGH);
    for (unsigned p=0;p<2;p++) {
        uint32_t v=scan_pipe(p),q=v+PIPE_SCALER;
        s->io->write(v+PIPE_SIZE,size);
        s->io->write(v+PIPE_XY,p*half);
        s->io->write(v+PIPE_STRIDE,s->stride);
        for (unsigned c=0;c<3;c++) s->io->write(v+PIPE_REQUEST+16*c,size);
        for (unsigned i=0;i<4;i++) s->io->write(q+SCALER_PHASE+4*i,0);
        for (unsigned i=0;i<4;i++) s->io->write(q+SCALER_STEP+4*i,i&1 ? down : across);
        s->io->write(q+SCALER_PRELOAD,0x03040304);
        s->io->write(q+SCALER_SOURCE,size);
        s->io->write(q+SCALER_SOURCE+4,size);
        s->io->write(q+SCALER_SOURCE+8,(uint32_t)SCAN_HIGH<<16|SCAN_HALF);
        s->io->write(q+SCALER_MODE,1u|3u<<16|1u<<14|1u<<10|1u<<29|1u<<31);
    }
}
static inline void scan_plain(const struct coral_scan *s)
{
    for (unsigned p=0;p<2;p++) {
        uint32_t v=scan_pipe(p);
        s->io->write(v+PIPE_SCALER+SCALER_MODE,s->saved[p][6]);
        s->io->write(v+PIPE_SIZE,s->saved[p][0]);
        s->io->write(v+PIPE_XY,s->saved[p][1]);
        s->io->write(v+PIPE_STRIDE,s->saved[p][2]);
        for (unsigned c=0;c<3;c++) s->io->write(v+PIPE_REQUEST+16*c,s->saved[p][3+c]);
    }
}
static inline void scan_flush(struct coral_scan *s,unsigned b)
{
    for (unsigned p=0;p<2;p++) s->io->write(scan_pipe(p)+PIPE_ADDRESS,coral_scan_address(s,b));
    s->io->write(SCAN_CTL_FLUSH,SCAN_BOTH);
    s->shown=b;
    s->waiting=true;
}

// The buffer from coral_scan_back() goes to the panel at its next frame.
static inline void coral_scan_show(struct coral_scan *s)
{
    if (!s->on) scan_scaled(s);
    s->on=true;
    scan_flush(s,s->drawing);
}
// ABL's picture again, one to one, for the console and the last report.
static inline void coral_scan_restore(struct coral_scan *s)
{
    if (!s->on) return;
    (void)scan_settle(s);
    scan_plain(s);
    s->on=false;
    scan_flush(s,0);
    (void)scan_settle(s);
}
