// SPDX-License-Identifier: APSL-2.0
// Included by coral_startup.h, which owns the panel. The window server's
// presenter is the only one that flips. See coral_scan.h.
#pragma once
#include <arm/pmap_public.h>
#include "coral_scan.h"
#include "coral_rate.h"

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

// ---- 60 or 90 Hz -----------------------------------------------------------
// The brightness and the rate are commands to the panel, one at a time.
static LCK_MTX_DECLARE(coral_command_lock,&coral_view_group);
static uint32_t coral_light_raw=UINT32_MAX;
static uint64_t coral_periods[2];       // Nanoseconds a frame at 60 and at 90 Hz, as measured
static uint64_t coral_moved_ms;
static bool coral_rate_slow,coral_rate_held,coral_panel_left;
static unsigned coral_rate_changes;
void coral_touch_rate(bool fast);
void coral_rate_wake(void);
void coral_rate_wake(void)
{
    if (__atomic_load_n(&coral_rate_slow,__ATOMIC_SEQ_CST)) thread_wakeup(&coral_rate_slow);
}
static volatile uint32_t *coral_packet;     // Where a command is put together
// With the command lock. A panel that refuses once stays at 90 Hz from then on.
static bool coral_rate_set(bool fast)
{
    if (!coral_scan_rate(&coral_panel,coral_packet,fast)) {
        if (!coral_rate_held) printf("CORAL PANEL refused %u Hz\n",fast ? 90 : 60);
        coral_rate_held=true;
        return false;
    }
    __atomic_store_n(&coral_panel.period,coral_periods[fast],__ATOMIC_RELAXED);
    __atomic_store_n(&coral_rate_slow,!fast,__ATOMIC_SEQ_CST);
    __atomic_fetch_add(&coral_rate_changes,1,__ATOMIC_RELAXED);
    coral_touch_rate(fast);
    return true;
}
// Ask for a rate and measure for up to a second whether the panel follows.
static bool coral_rate_try(bool fast)
{
    lck_mtx_lock(&coral_command_lock);
    bool sent=!coral_panel_left && coral_scan_rate(&coral_panel,coral_packet,fast);
    lck_mtx_unlock(&coral_command_lock);
    uint64_t want=coral_periods[fast];
    struct coral_scan look=coral_panel;
    for (unsigned i=0;sent && i<4;i++)
        if (coral_scan_measure(&look) && look.period>want-want/20 && look.period<want+want/20) return true;
    return false;
}
static uint64_t coral_rate_quiet(bool *dim)
{
    *dim=coral_rate_dim(*dim,__atomic_load_n(&coral_light_raw,__ATOMIC_RELAXED));
    if (*dim || coral_rate_held) return CORAL_RATE_HOLD_MS;
    return coral_rate_left(panel_now()/NSEC_PER_MSEC,__atomic_load_n(&coral_touch_ms,__ATOMIC_SEQ_CST),
        __atomic_load_n(&coral_moved_ms,__ATOMIC_SEQ_CST));
}
static void coral_rate_thread(void *arg,wait_result_t result)
{
#pragma unused(arg,result)
    bool dim=true;
    // Once there and back, so that a panel that does not follow stays at 90 Hz.
    bool down=coral_rate_try(false),up=coral_rate_try(true);
    printf("CORAL PANEL %s\n",down && up ? "changes its rate" : "stays at 90 Hz");
    if (!down || !up) return;
    while (!__atomic_load_n(&coral_panel_left,__ATOMIC_ACQUIRE)) {
        uint64_t left=coral_rate_quiet(&dim);
        bool slow=!left,refused=false;
        lck_mtx_lock(&coral_command_lock);
        if (slow!=coral_rate_slow && !coral_panel_left) refused=!coral_rate_set(!slow);
        lck_mtx_unlock(&coral_command_lock);
        // Declared before the last look, so a touch in between is not missed.
        // After a refusal the next try waits.
        assert_wait_timeout(&coral_rate_slow,THREAD_UNINT,(uint32_t)(left ? left : 1000),NSEC_PER_MSEC);
        if (!refused && __atomic_load_n(&coral_rate_slow,__ATOMIC_SEQ_CST) && coral_rate_quiet(&dim))
            clear_wait(current_thread(),THREAD_AWAKENED);
        thread_block(THREAD_CONTINUE_NULL);
    }
}
// A frame has gone to the panel. From the presenter only.
static void coral_rate_frame(uint64_t shown_ns)
{
    static struct coral_motion motion;
    if (!coral_motion_frame(&motion,shown_ns/NSEC_PER_USEC)) return;
    __atomic_store_n(&coral_moved_ms,shown_ns/NSEC_PER_MSEC,__ATOMIC_SEQ_CST);
    coral_rate_wake();
}
static void coral_rate_start(void)
{
    thread_t thread;
    if (kernel_thread_start(coral_rate_thread,NULL,&thread)==KERN_SUCCESS) {
        thread_set_thread_name(thread,"panel rate");
        thread_deallocate(thread);
    }
}

bool coral_scan_begin(uint32_t wide,uint32_t high,uint32_t *stride);
bool coral_scan_begin(uint32_t wide,uint32_t high,uint32_t *stride)
{
    uint32_t hz=0;
    const struct hakios_board *b=hakios_board();
    if (!b || strcmp(b->name,"coral") || !coral_panel_ready() || coral_panel_regs) return false;
    vm_offset_t room=coral_room();
    coral_panel_regs=ml_io_map(0x0ae00000,0x98000);
    if (!room || !coral_panel_regs) return false;
    coral_packet=(volatile uint32_t *)(room+SCAN_COMMAND-SCAN_FIRST);
    unsigned code=coral_scan_check(&coral_panel,&coral_panel_io,wide,high);
    __atomic_store_n(&coral_panel_code,code,__ATOMIC_RELEASE);
    if (code) {
        printf("CORAL PANEL not as expected, code %u. Frames are copied as before\n",code);
        return false;
    }
    if (PE_parse_boot_argn("fb_hz",&hz,sizeof(hz)) && hz==90) {
        // ABL leaves 60 Hz. Both periods have to be known before the rate may change later.
        if (coral_scan_measure(&coral_panel)) coral_periods[0]=coral_panel.period;
        bool sent=coral_scan_rate(&coral_panel,coral_packet,true);
        printf("CORAL PANEL 90 Hz command %s\n",sent ? "sent" : "FAILED");
        if (sent) delay_for_interval(60,NSEC_PER_MSEC);
    }
    if (coral_scan_measure(&coral_panel)) {
        coral_periods[1]=coral_panel.period;
        bool fast=coral_periods[1]<12500000,both=fast && coral_periods[0]>15000000 && coral_periods[0]<18000000;
        if (fast) coral_touch_rate(true);
        __atomic_store_n(&coral_panel_clocked,true,__ATOMIC_RELEASE);
        printf("CORAL PANEL %llu and %llu ns a frame, %s\n",coral_periods[0],coral_periods[1],
            both ? "changes between them" : "stays as it is");
        if (both) coral_rate_start();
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
#if CORAL_USB
static void coral_sign_fresh(volatile uint32_t *fb);
#endif
void coral_scan_present(void *pixels);
void coral_scan_present(void *pixels)
{
    coral_scan_overlay(pixels,coral_panel.stride/4);
#if CORAL_USB
    coral_sign_fresh(pixels);
#endif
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
bool coral_light_send(uint32_t raw);
bool coral_light_send(uint32_t raw)
{
    if (!__atomic_load_n(&coral_panel_clocked,__ATOMIC_ACQUIRE)) return false;
    bool sent=false;
    lck_mtx_lock(&coral_command_lock);
    if (!coral_panel_left) {
        // Back at 90 Hz before the panel is dim, where the change would show.
        if (raw<CORAL_RATE_DIM && coral_rate_slow) (void)coral_rate_set(true);
        sent=coral_scan_light(&coral_panel,coral_packet,raw);
        if (sent) __atomic_store_n(&coral_light_raw,raw,__ATOMIC_RELAXED);
    }
    lck_mtx_unlock(&coral_command_lock);
    return sent;
}
// ABL's picture for the last report. The presenter has left the panel. A
// report on a dark panel would be lost. No locks: this also runs in a panic.
static void coral_scan_leave(void)
{
    __atomic_store_n(&coral_panel_left,true,__ATOMIC_RELEASE);
    coral_scan_restore(&coral_panel);
    if (__atomic_load_n(&coral_panel_clocked,__ATOMIC_ACQUIRE) && __atomic_load_n(&coral_light_raw,__ATOMIC_RELAXED)<300)
        (void)coral_scan_light(&coral_panel,coral_packet,300);
}
static unsigned coral_panel_hz(void)
{
    if (!__atomic_load_n(&coral_panel_clocked,__ATOMIC_ACQUIRE)) return 0;
    uint64_t period=__atomic_load_n(&coral_panel.period,__ATOMIC_RELAXED);
    return (unsigned)((1000000000+period/2)/period);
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

#if CORAL_USB
// ---- who is touching -------------------------------------------------------
// USER for a person, RC for the lab Mac, at the top of the screen where iOS leaves
// room between the clock and Wi-Fi. A frame gets it with the rest. When iOS draws
// nothing, the cable's thread puts it into the picture on the panel or takes it out
// again, with the pixels that were under it.
#include "coral_hands.h"
extern uint64_t coral_person_ms,coral_mac_ms;   // coral_fts.c and coral_usb_service.h
uint64_t coral_person_ms,coral_mac_ms;
static bool link_hands_allowed(void);
enum { SIGN_WIDE=88, SIGN_HIGH=30, SIGN_TOP=4, SIGN_SIZE=3 };
static struct { uint32_t under[SIGN_WIDE*SIGN_HIGH]; enum hands_who who; } coral_signs[SCAN_BUFFERS+1];
static LCK_MTX_DECLARE(coral_sign_lock,&coral_view_group);

static enum hands_who coral_sign_now(void)
{
    if (!link_hands_allowed()) return HANDS_NOBODY;
    // Read before the clock, so that no touch lies in the future.
    uint64_t person=__atomic_load_n(&coral_person_ms,__ATOMIC_ACQUIRE),mac=__atomic_load_n(&coral_mac_ms,__ATOMIC_ACQUIRE);
    return hands_sign(panel_now()/NSEC_PER_MSEC,person,mac);
}
static void coral_sign_move(volatile uint32_t *fb,unsigned b,bool back)
{
    unsigned across=coral_panel.stride/4,left=(coral_panel.wide-SIGN_WIDE)/2;
    for (unsigned y=0;y<SIGN_HIGH;y++) for (unsigned x=0;x<SIGN_WIDE;x++) {
        volatile uint32_t *p=fb+(SIGN_TOP+y)*across+left+x;
        uint32_t *u=&coral_signs[b].under[y*SIGN_WIDE+x];
        if (back) *p=*u; else *u=*p;
    }
}
static void coral_sign_put(volatile uint32_t *fb,unsigned b,enum hands_who who)
{
    unsigned across=coral_panel.stride/4,left=(coral_panel.wide-SIGN_WIDE)/2;
    coral_signs[b].who=who;
    if (who==HANDS_NOBODY) return;
    coral_sign_move(fb,b,false);
    const char *text=who==HANDS_MAC ? "RC" : "USER";
    unsigned wide=(unsigned)strlen(text)*6*SIGN_SIZE-SIGN_SIZE;
    coral_ink(fb,across,left,SIGN_TOP,SIGN_WIDE,SIGN_HIGH,DARK);
    coral_print(fb,across,left+(SIGN_WIDE-wide)/2,SIGN_TOP+5,SIGN_SIZE,who==HANDS_MAC ? AMBER : MINT,text);
}
// A new picture that nobody sees yet. From the presenter only.
static void coral_sign_fresh(volatile uint32_t *fb)
{
    unsigned b=coral_panel.drawing;
    if (!b || b>SCAN_BUFFERS || coral_panel.wide<4*SIGN_WIDE) return;
    lck_mtx_lock(&coral_sign_lock);
    coral_sign_put(fb,b,coral_sign_now());
    lck_mtx_unlock(&coral_sign_lock);
}
// The picture on the panel. The presenter draws into another one for two frames yet.
static void coral_sign_look(void)
{
    if (!coral_panel.on || coral_panel.wide<4*SIGN_WIDE) return;
    lck_mtx_lock(&coral_sign_lock);
    unsigned b=__atomic_load_n(&coral_panel.shown,__ATOMIC_ACQUIRE);
    enum hands_who who=coral_sign_now();
    if (b && b<=SCAN_BUFFERS && coral_signs[b].who!=who) {
        volatile uint32_t *fb=(volatile uint32_t *)(coral_room()+(coral_scan_address(&coral_panel,b)-CORAL_SCAN_FB-SCAN_FIRST));
        if (coral_signs[b].who!=HANDS_NOBODY) coral_sign_move(fb,b,true);
        coral_sign_put(fb,b,who);
    }
    lck_mtx_unlock(&coral_sign_lock);
}
#endif
