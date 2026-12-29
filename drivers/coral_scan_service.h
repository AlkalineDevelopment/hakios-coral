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
static enum coral_scan_way coral_rate_way;
// With the command lock. A panel that refuses once stays at 90 Hz from then on.
static bool coral_rate_set(bool fast)
{
    if (!coral_scan_rate(&coral_panel,coral_packet,fast,coral_rate_way)) {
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
static bool coral_rate_try(bool fast,enum coral_scan_way way)
{
    lck_mtx_lock(&coral_command_lock);
    bool sent=!coral_panel_left && coral_scan_rate(&coral_panel,coral_packet,fast,way);
    lck_mtx_unlock(&coral_command_lock);
    uint64_t want=coral_periods[fast];
    struct coral_scan look=coral_panel;
    for (unsigned i=0;sent && i<4;i++) {
        bool known=coral_scan_measure(&look);
        printf("CORAL PANEL asked for %u Hz, way %u, look %u: %llu ns a frame\n",fast ? 90 : 60,way,i,known ? look.period : 0);
        if (known && look.period>want-want/20 && look.period<want+want/20) return true;
    }
    return false;
}
// Once at the start: the first way that works in both directions. Ends at 90 Hz.
static bool coral_rate_find(void)
{
    for (enum coral_scan_way way=0;way<SCAN_WAYS;way++) {
        bool down=coral_rate_try(false,way),up=coral_rate_try(true,way);
        if (!down || !up) continue;
        coral_rate_way=way;
        printf("CORAL PANEL changes its rate, way %u\n",way);
        return true;
    }
    printf("CORAL PANEL stays at 90 Hz\n");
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
    if (!coral_rate_find()) return;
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
        bool sent=coral_scan_rate(&coral_panel,coral_packet,true,SCAN_BARE);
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
