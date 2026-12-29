// SPDX-License-Identifier: APSL-2.0
// Included by coral_startup.h, which owns the panel. The window server's
// presenter is the only one that flips. See coral_scan.h.
#pragma once
#include <arm/pmap_public.h>
#include "coral_scan.h"

// The tail of the display's reservation, behind ABL's picture: three frames,
// the DSI packet and the USB device's 16 KiB. Normal memory without a cache.
// The two bounds are read while a mapping is made. The GPU driver takes them
// first and requires them empty, then the disk for good. Zero until then.
extern pmap_paddr_t hakios_normal_nc_lo,hakios_normal_nc_hi;
enum { CORAL_ROOM_BYTES=CORAL_SCAN_ROOM-SCAN_FIRST, CORAL_ROOM_USB=SCAN_COMMAND+0x4000 };
_Static_assert(CORAL_ROOM_USB+0x4000<=CORAL_SCAN_ROOM && SCAN_FIRST%16384==0,"display reservation");
static LCK_MTX_DECLARE(coral_room_lock,&coral_view_group);
static vm_offset_t coral_room(void)
{
    static vm_offset_t room;
    lck_mtx_lock(&coral_room_lock);
    if (!room && PAGE_SIZE==16384 && hakios_normal_nc_lo && hakios_normal_nc_hi) {
        pmap_paddr_t lo=hakios_normal_nc_lo,hi=hakios_normal_nc_hi;
        hakios_normal_nc_lo=CORAL_SCAN_FB+SCAN_FIRST;
        hakios_normal_nc_hi=CORAL_SCAN_FB+CORAL_SCAN_ROOM;
        room=ml_io_map_wcomb(CORAL_SCAN_FB+SCAN_FIRST,CORAL_ROOM_BYTES);
        hakios_normal_nc_lo=lo;
        hakios_normal_nc_hi=hi;
    }
    lck_mtx_unlock(&coral_room_lock);
    return room;
}

static struct coral_scan coral_panel;
static vm_offset_t coral_panel_regs;
static bool coral_panel_clocked;
static unsigned coral_panel_code=255;       // coral_scan_code, 255 before the first frame

static uint32_t panel_read(uint32_t off)
{
    uint32_t v=*(volatile uint32_t *)(coral_panel_regs+off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}
static void panel_write(uint32_t off,uint32_t v)
{
    __asm__ volatile("dsb sy" ::: "memory");
    *(volatile uint32_t *)(coral_panel_regs+off)=v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static uint64_t panel_now(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns;
}
static void panel_pause(unsigned us) { delay((int)us); }    // Also on the way out of a panic
static const struct coral_scan_io coral_panel_io={panel_read,panel_write,panel_now,panel_pause};

void coral_touch_fast(void);
bool coral_scan_begin(uint32_t wide,uint32_t high,uint32_t *stride);
bool coral_scan_begin(uint32_t wide,uint32_t high,uint32_t *stride)
{
    uint32_t hz=0;
    const struct hakios_board *b=hakios_board();
    if (!b || strcmp(b->name,"coral") || !coral_panel_ready() || coral_panel_regs) return false;
    vm_offset_t room=coral_room();
    coral_panel_regs=ml_io_map(0x0ae00000,0x98000);
    if (!room || !coral_panel_regs) return false;
    unsigned code=coral_scan_check(&coral_panel,&coral_panel_io,wide,high);
    __atomic_store_n(&coral_panel_code,code,__ATOMIC_RELEASE);
    if (code) {
        printf("CORAL PANEL not as expected, code %u. Frames are copied as before\n",code);
        return false;
    }
    if (PE_parse_boot_argn("fb_hz",&hz,sizeof(hz)) && hz==90) {
        bool sent=coral_scan_90hz(&coral_panel,(volatile uint32_t *)(room+SCAN_COMMAND-SCAN_FIRST));
        printf("CORAL PANEL 90 Hz command %s\n",sent ? "sent" : "FAILED");
        if (sent) delay_for_interval(60,NSEC_PER_MSEC);
    }
    if (coral_scan_measure(&coral_panel)) {
        if (coral_panel.period<12500000) coral_touch_fast();
        __atomic_store_n(&coral_panel_clocked,true,__ATOMIC_RELEASE);
    }
    *stride=coral_panel.stride;
    printf("CORAL PANEL flips %u x %u, %llu ns a frame, %u lines\n",wide,high,coral_panel.period,coral_panel.lines);
    return true;
}
// Where the next frame goes. NULL when the panel took no change for 30 ms.
// ABL's picture is back then, and the caller copies as before.
static void coral_panel_waited(uint64_t us);
void *coral_scan_frame(void);
void *coral_scan_frame(void)
{
    uint64_t began=panel_now();
    unsigned b=coral_scan_back(&coral_panel);
    coral_panel_waited((panel_now()-began)/1000);
    if (b) return (void *)(coral_room()+(coral_scan_address(&coral_panel,b)-CORAL_SCAN_FB-SCAN_FIRST));
    coral_scan_restore(&coral_panel);
    __atomic_store_n(&coral_panel_code,SCAN_STUCK,__ATOMIC_RELEASE);
    printf("CORAL PANEL takes no more changes. Frames are copied again\n");
    return NULL;
}
static void coral_scan_overlay(volatile uint32_t *fb,unsigned across);
void coral_scan_present(void *pixels);
void coral_scan_present(void *pixels)
{
    coral_scan_overlay(pixels,coral_panel.stride/4);
    coral_scan_show(&coral_panel);
}
// The start of the panel's next frame and the time between two, in ticks.
bool coral_scan_clock(uint64_t now,uint64_t *next,uint64_t *period);
bool coral_scan_clock(uint64_t now,uint64_t *next,uint64_t *period)
{
    uint64_t ns;
    if (!__atomic_load_n(&coral_panel_clocked,__ATOMIC_ACQUIRE)) return false;
    absolutetime_to_nanoseconds(now,&ns);
    nanoseconds_to_absolutetime(coral_scan_next(&coral_panel,ns),next);
    nanoseconds_to_absolutetime(coral_panel.period,period);
    return true;
}
// The panel's brightness, for HakiOS's backlight thread, the only caller while
// iOS runs. It asks again while the panel is not there yet.
static uint32_t coral_light_raw=UINT32_MAX;
bool coral_light_send(uint32_t raw);
bool coral_light_send(uint32_t raw)
{
    if (!__atomic_load_n(&coral_panel_clocked,__ATOMIC_ACQUIRE)) return false;
    if (!coral_scan_light(&coral_panel,(volatile uint32_t *)(coral_room()+SCAN_COMMAND-SCAN_FIRST),raw)) return false;
    __atomic_store_n(&coral_light_raw,raw,__ATOMIC_RELAXED);
    return true;
}
// ABL's picture for the last report. The presenter has left the panel. A
// report on a dark panel would be lost.
static void coral_scan_leave(void)
{
    coral_scan_restore(&coral_panel);
    if (__atomic_load_n(&coral_light_raw,__ATOMIC_RELAXED)<300) (void)coral_light_send(300);
}
static unsigned coral_panel_hz(void)
{
    if (!__atomic_load_n(&coral_panel_clocked,__ATOMIC_ACQUIRE)) return 0;
    return (unsigned)((1000000000+coral_panel.period/2)/coral_panel.period);
}

// ---- small text into a frame -----------------------------------------------
static void coral_ink(volatile uint32_t *fb,unsigned across,unsigned x,unsigned y,unsigned w,unsigned h,uint32_t ink)
{
    if (x>across || w>across-x) return;
    for (unsigned j=y;j<y+h;j++) for (unsigned i=x;i<x+w;i++) fb[j*across+i]=ink;
}
static void coral_print(volatile uint32_t *fb,unsigned across,unsigned x,unsigned y,unsigned s,uint32_t ink,const char *p)
{
    for (;*p;p++,x+=6*s) {
        unsigned c=(unsigned char)*p;
        if (c>=sizeof(font)/sizeof(*font)) continue;
        for (unsigned i=0;i<35;i++)
            if (font[c][i/7]>>(i%7)&1) coral_ink(fb,across,x+i/7*s,y+i%7*s,s,s,ink);
    }
}
