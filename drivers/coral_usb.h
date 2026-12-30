// SPDX-License-Identifier: APSL-2.0
// A USB device with nothing but its control endpoint, for a lab Mac: status,
// the kernel log and a restart. Adapted 2026-12-29 from Project Relish's
// sweet_usb.c and ios-flame patches 0088 and 0089, see NOTICE.md. ABL leaves
// the controller clocked, in device mode and stopped, with its PHY set up.
// Events are polled. tests/usb.c plays the controller and the Mac.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { USB_AREA=0x4000, USB_EVENTS=0, USB_EVENT_BYTES=0x1000, USB_TRB_OUT=0x1000, USB_TRB_IN=0x1010,
       USB_SETUP=0x1040, USB_DATA=0x2000, USB_DATA_BYTES=0x2000, USB_LOG_MOST=4096 };
enum { DWC_GCTL=0xc110, DWC_EVENT_LOW=0xc400, DWC_EVENT_HIGH=0xc404, DWC_EVENT_SIZE=0xc408, DWC_EVENT_COUNT=0xc40c,
       DWC_CONFIG=0xc700, DWC_CONTROL=0xc704, DWC_ENABLE=0xc708, DWC_STATUS=0xc70c, DWC_ENDPOINTS=0xc720,
       DWC_COMMAND=0xc800, DWC_BYTES=0xd000 };
enum { DEP_CONFIG=1, DEP_RESOURCE=2, DEP_STALL=4, DEP_START=6, DEP_NEW=9, DEP_ACTIVE=1<<10 };
enum { TRB_SETUP=2<<4, TRB_STATUS2=3<<4, TRB_STATUS3=4<<4, TRB_DATA=5<<4 };
// Vendor requests to the device. The restart carries two words that no
// stray request has.
enum { CORAL_USB_TEXT=1, CORAL_USB_LOG=2, CORAL_USB_RESTART=3, CORAL_USB_FRAMES=4, CORAL_USB_RECORD=5, CORAL_USB_STACKS=6,
       CORAL_USB_MODEM=7,
       // coral_hands.h: take a picture, read it, the two ends of a gesture, the gesture, a button
       CORAL_USB_SHOT=8, CORAL_USB_PICTURE=9, CORAL_USB_FROM=10, CORAL_USB_TO=11, CORAL_USB_GESTURE=12, CORAL_USB_KEY=13,
       CORAL_USB_WORD1=0x4f43, CORAL_USB_WORD2=0x4c41,
       CORAL_USB_WORD3=0x4246 /* instead of the second: and then stay in fastboot */ };

// Sound and cameras (coral_media.h). NULL: not in this build.
enum { CORAL_USB_MEDIA=14 };
_Static_assert(CORAL_USB_MEDIA>CORAL_USB_KEY,"each request has a number of its own");
static bool (*coral_usb_media)(unsigned what);

struct coral_usb_io {
    uint32_t (*read)(uint32_t off);
    void (*write)(uint32_t off,uint32_t value);     // Complete before the next access
    void (*pause)(unsigned us);
    unsigned (*text)(char *out,unsigned room);
    unsigned (*log)(char *out,unsigned room,uint32_t from);
    unsigned (*frames)(char *out,unsigned room,uint32_t from);  // The slow-frame records
    bool (*record)(unsigned ms);                                // 0 stops them
    bool (*stacks)(unsigned pid);                               // Read with the frames
    bool (*modem)(unsigned steps);                              // NULL without the radios
    unsigned (*picture)(char *out,unsigned room,uint32_t from); // NULL without hands
    bool (*hands)(unsigned what,unsigned value,unsigned index);
};
struct coral_usb {
    const struct coral_usb_io *io;
    volatile uint8_t *mem;      // One uncached area, below 4 GiB
    uint32_t physical,at;
    enum { USB_IS_SETUP, USB_IS_DATA, USB_WANTS_STATUS2, USB_WANTS_STATUS3, USB_IS_STATUS } state;
    bool configured,leaving,restart,broken,fastboot;
    unsigned requests,resets;
};

static inline bool usb_command(struct coral_usb *u,unsigned ep,uint32_t command,uint32_t a,uint32_t b)
{
    uint32_t r=DWC_COMMAND+16*ep;
    u->io->write(r+8,a);
    u->io->write(r+4,b);
    u->io->write(r,0);
    u->io->write(r+12,command|DEP_ACTIVE);
    for (unsigned i=0;i<1000;i++) {
        uint32_t v=u->io->read(r+12);
        if (!(v&DEP_ACTIVE)) return !((v>>12)&15);
        u->io->pause(1);
    }
    u->broken=true;
    return false;
}

static inline void usb_transfer(struct coral_usb *u,unsigned ep,uint32_t buffer,uint32_t bytes,uint32_t kind)
{
    uint32_t trb=ep ? USB_TRB_IN : USB_TRB_OUT;
    volatile uint32_t *t=(volatile uint32_t *)(u->mem+trb);
    t[0]=u->physical+buffer;
    t[1]=0;
    t[2]=bytes;
    t[3]=kind|1u<<11|1u<<10|1u<<1|1;    // Tell when done, last, ours to the hardware
    (void)usb_command(u,ep,DEP_START,0,u->physical+trb);
}
static inline void usb_await_setup(struct coral_usb *u)
{
    u->state=USB_IS_SETUP;
    usb_transfer(u,0,USB_SETUP,8,TRB_SETUP);
}
static inline void usb_refuse(struct coral_usb *u)
{
    (void)usb_command(u,0,DEP_STALL,0,0);
    usb_await_setup(u);
}

static inline unsigned usb_string(unsigned which,volatile uint8_t *out)
{
    static const char *const text[]={NULL,"HakiOS","Pixel 4 XL Coral","lab"};
    if (!which) { out[0]=4; out[1]=3; out[2]=9; out[3]=4; return 4; }
    if (which>3) return 0;
    unsigned n=2;
    for (const char *p=text[which];*p;p++) { out[n++]=(uint8_t)*p; out[n++]=0; }
    out[0]=(uint8_t)n;
    out[1]=3;
    return n;
}

static inline void usb_request(struct coral_usb *u)
{
    // The test identity of pid.codes, not a product. One vendor interface.
    static const uint8_t device[18]={18,1,0,2,0xff,0,0,64,0x09,0x12,0x01,0x00,0,1,1,2,3,1};
    static const uint8_t config[18]={9,2,18,0,1,1,0,0x80,250,9,4,0,0,0,0xff,0,0,0};
    uint8_t s[8];
    for (unsigned i=0;i<8;i++) s[i]=u->mem[USB_SETUP+i];
    unsigned type=s[0],what=s[1],value=s[2]|s[3]<<8u,index=s[4]|s[5]<<8u,length=s[6]|s[7]<<8u,n=0;
    volatile uint8_t *d=u->mem+USB_DATA;
    bool in=type&0x80,ok=true;
    u->requests++;
    if ((type&0x7f)==0x40) {
        unsigned room=length<USB_LOG_MOST ? length : USB_LOG_MOST;
        if (what==CORAL_USB_MEDIA) ok=!in && !length && !index && coral_usb_media && coral_usb_media(value);
        else if (in && what==CORAL_USB_TEXT) n=u->io->text((char *)(uintptr_t)d,room);
        else if (in && what==CORAL_USB_LOG) n=u->io->log((char *)(uintptr_t)d,room,(uint32_t)index<<16|value);
        else if (in && what==CORAL_USB_FRAMES) n=u->io->frames((char *)(uintptr_t)d,room,(uint32_t)index<<16|value);
        else if (!in && what==CORAL_USB_RECORD && !length && !index) ok=u->io->record(value);
        else if (!in && what==CORAL_USB_STACKS && !length && !index) ok=u->io->stacks(value);
        else if (!in && what==CORAL_USB_MODEM && !length && !index && u->io->modem) ok=u->io->modem(value);
        else if (in && what==CORAL_USB_PICTURE && u->io->picture) n=u->io->picture((char *)(uintptr_t)d,room,(uint32_t)index<<16|value);
        else if (!in && !length && u->io->hands && what>=CORAL_USB_SHOT && what<=CORAL_USB_KEY && what!=CORAL_USB_PICTURE)
            ok=u->io->hands(what,value,index);
        else if (!in && what==CORAL_USB_RESTART && !length && value==CORAL_USB_WORD1 && (index==CORAL_USB_WORD2 || index==CORAL_USB_WORD3)) {
            u->fastboot=index==CORAL_USB_WORD3;
            u->leaving=true;
        }
        else ok=false;
    } else if (type&0x60) ok=false;
    else switch (what) {
    case 0: d[0]=d[1]=0; n=2; break;                            // Status
    case 1: case 3: case 11: break;                             // Features, interface
    case 5: u->io->write(DWC_CONFIG,(u->io->read(DWC_CONFIG)&~(0x7fu<<3))|(value&0x7f)<<3); break;
    case 6:
        if (value>>8==1) { for (n=0;n<18;n++) d[n]=device[n]; }
        else if (value>>8==2) { for (n=0;n<18;n++) d[n]=config[n]; }
        else if (value>>8==3) { n=usb_string(value&255,d); ok=n; }
        else ok=false;
        break;
    case 8: d[0]=u->configured; n=1; break;
    case 9: u->configured=value==1; break;
    case 10: d[0]=0; n=1; break;
    default: ok=false;
    }
    if (!ok || (length && !in)) { u->leaving=false; usb_refuse(u); return; }
    if (!length) { u->state=USB_WANTS_STATUS2; return; }
    if (n>length) n=length;
    // A whole number of packets that is less than asked for would need an
    // empty one after it. Leave a byte out instead. Only text can be so long.
    if (n && n<length && !(n%64)) n--;
    u->state=USB_IS_DATA;
    usb_transfer(u,1,USB_DATA,n,TRB_DATA);
}

static inline void usb_event(struct coral_usb *u,uint32_t e)
{
    if (e&1) {
        unsigned kind=(e>>8)&15;
        if (kind==1) {                          // The bus was reset
            u->io->write(DWC_CONFIG,u->io->read(DWC_CONFIG)&~(0x7fu<<3));
            u->configured=u->leaving=false;
            u->resets++;
        } else if (kind==2) {                   // Connected, now 64 bytes a packet
            for (unsigned ep=0;ep<2;ep++)
                (void)usb_command(u,ep,DEP_CONFIG,64u<<3|2u<<30,1u<<8|1u<<10|ep<<25);
        } else if (!kind) u->configured=false;
        return;
    }
    unsigned ep=(e>>1)&31,kind=(e>>6)&15,status=(e>>12)&15;
    if (ep>1) return;
    if (kind==1) {
        if (u->state==USB_IS_SETUP) usb_request(u);
        else if (u->state==USB_IS_DATA) u->state=USB_WANTS_STATUS3;
        else if (u->state==USB_IS_STATUS) {
            if (u->leaving) u->restart=true;    // The Mac has its answer
            usb_await_setup(u);
        }
    } else if (kind==3 && status==2 && (u->state==USB_WANTS_STATUS2 || u->state==USB_WANTS_STATUS3)) {
        uint32_t trb=u->state==USB_WANTS_STATUS3 ? TRB_STATUS3 : TRB_STATUS2;
        u->state=USB_IS_STATUS;
        usb_transfer(u,ep,USB_DATA,0,trb);
    }
}

static inline void coral_usb_poll(struct coral_usb *u)
{
    uint32_t bytes=u->io->read(DWC_EVENT_COUNT)&0xfffc;
    if (bytes>USB_EVENT_BYTES) { u->broken=true; return; }
    for (uint32_t i=0;i<bytes;i+=4) {
        uint32_t e=*(volatile uint32_t *)(u->mem+USB_EVENTS+u->at);
        u->at=(u->at+4)%USB_EVENT_BYTES;
        usb_event(u,e);
    }
    if (bytes) u->io->write(DWC_EVENT_COUNT,bytes);
}

// The device half alone restarts. PHY and clocks stay as ABL left them.
static inline bool coral_usb_start(struct coral_usb *u,const struct coral_usb_io *io,volatile uint8_t *mem,uint32_t physical)
{
    *u=(struct coral_usb){.io=io,.mem=mem,.physical=physical};
    if (((io->read(DWC_GCTL)>>12)&3)==1) return false;              // Host
    for (unsigned i=0;i<USB_AREA;i++) mem[i]=0;
    io->write(DWC_CONTROL,1u<<30);
    for (unsigned i=0;io->read(DWC_CONTROL)>>30&1;i++) {
        if (i==500) return false;
        io->pause(1000);
    }
    io->write(DWC_EVENT_LOW,physical+USB_EVENTS);
    io->write(DWC_EVENT_HIGH,0);
    io->write(DWC_EVENT_SIZE,1u<<31|USB_EVENT_BYTES);               // No interrupt
    io->write(DWC_EVENT_COUNT,io->read(DWC_EVENT_COUNT)&0xffff);
    io->write(DWC_CONFIG,io->read(DWC_CONFIG)&~(7u|0x7fu<<3));      // High speed, no address
    io->write(DWC_ENABLE,7);
    if (!usb_command(u,0,DEP_NEW,0,0)) return false;
    for (unsigned ep=0;ep<2;ep++)
        if (!usb_command(u,ep,DEP_CONFIG,512u<<3,1u<<8|1u<<10|ep<<25) || !usb_command(u,ep,DEP_RESOURCE,1,0)) return false;
    io->write(DWC_ENDPOINTS,3);
    usb_await_setup(u);
    return !u->broken;
}
static inline void coral_usb_run(struct coral_usb *u) { u->io->write(DWC_CONTROL,u->io->read(DWC_CONTROL)|1u<<31); }

// ---- the apps SMMU ---------------------------------------------------------
// ABL takes its entry for the controller away. Give the stream an unused bank
// with translation off, as ABL's own banks have. Entries in use stay alone.
enum { CORAL_USB_STREAM=0x140, CORAL_APPS_SMMU=0x15000000, CORAL_APPS_SMMU_BYTES=0x100000 };
static inline unsigned coral_usb_stream(uint32_t (*read)(uint32_t),void (*write)(uint32_t,uint32_t))
{
    uint32_t id0=read(0x20),id1=read(0x24),page=id1>>31 ? 0x10000 : 0x1000;
    uint32_t matches=id0&255,banks=id1&255,first=(1u<<(((id1>>28)&7)+1))*page;
    if (!matches || matches>128 || !banks || banks>128 || first+banks*page>CORAL_APPS_SMMU_BYTES) return 1;
    uint64_t used[2]={0};
    unsigned entry=matches,bank=banks;
    for (unsigned i=0;i<matches;i++) {
        uint32_t m=read(0x800+4*i),c=read(0xc00+4*i);
        if (!(m>>31)) { if (entry==matches) entry=i; continue; }
        if (!((CORAL_USB_STREAM^m)&~(m>>16)&0x7fff)) return 2;      // Somebody has it
        if (!((c>>16)&3)) used[(c&255)/64%2]|=1ull<<(c&63);
    }
    for (unsigned i=0;i<banks && bank==banks;i++)
        if (!(used[i/64]>>(i&63)&1) && !(read(first+i*page)&1) && !read(page+4*i)) bank=i;
    if (entry==matches || bank==banks) return 3;
    write(first+bank*page,0xe0);
    write(page+0x800+4*bank,1);
    write(page+4*bank,0x1f000);
    write(0xc00+4*entry,bank);
    write(0x800+4*entry,1u<<31|CORAL_USB_STREAM);
    return read(0x800+4*entry)==(1u<<31|CORAL_USB_STREAM) && (read(0xc00+4*entry)&0x300ff)==bank ? 0 : 4;
}
