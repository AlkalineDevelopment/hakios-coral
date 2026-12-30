// SPDX-License-Identifier: APSL-2.0
// Included by coral_startup.h. The USB device of coral_usb.h with the real
// controller, and what it tells. Only in builds with CORAL_USB=1: whoever
// holds the cable can read the kernel log, see the screen, touch it and restart
// the phone. coral_hands=0 at the start leaves the screen and the touches out.
#pragma once
#include <sys/msgbuf.h>
#include <sys/sysproto.h>
#include "coral_usb.h"
#include "coral_hitch.h"
#include "coral_hands.h"
#include "coral_media.h"
#include "coral_reason.h"
#include "spmi.h"

static vm_offset_t coral_usb_regs,coral_usb_smmu;
static unsigned coral_usb_code=1;       // 0 runs, else the step that stopped
static struct coral_usb coral_link;

static uint32_t link_get(vm_offset_t at)
{
    __atomic_store_n(&coral_link_mark,1,__ATOMIC_RELEASE);
    uint32_t v=*(volatile uint32_t *)at;
    __asm__ volatile("dmb oshld" ::: "memory");
    __atomic_store_n(&coral_link_mark,0,__ATOMIC_RELEASE);
    return v;
}
static void link_put(vm_offset_t at,uint32_t v)
{
    __asm__ volatile("dsb sy" ::: "memory");
    *(volatile uint32_t *)at=v;
    __asm__ volatile("dsb sy" ::: "memory");
}
static uint32_t link_read(uint32_t off) { return link_get(coral_usb_regs+off); }
static void link_write(uint32_t off,uint32_t v) { link_put(coral_usb_regs+off,v); }
static uint32_t link_smmu_read(uint32_t off) { return link_get(coral_usb_smmu+off); }
static void link_smmu_write(uint32_t off,uint32_t v) { link_put(coral_usb_smmu+off,v); }
static void link_pause(unsigned us) { delay((int)us); }

static unsigned link_text(char *out,unsigned room)
{
    char text[512];
    int n=coral_status_text(text,sizeof(text));
    unsigned bytes=n<0 ? 0 : (unsigned)n<sizeof(text) ? (unsigned)n : (unsigned)sizeof(text)-1;
    if (bytes>room) bytes=room;
    for (unsigned i=0;i<bytes;i++) out[i]=text[i];
    return bytes;
}
// The console ring from its oldest byte. A line that is being written while
// this reads can be torn, which a log may be.
static unsigned link_log(char *out,unsigned room,uint32_t from)
{
    struct msgbuf *m=msgbufp;
    if (!m || m->msg_magic!=MSG_MAGIC || m->msg_size<=0) return 0;
    uint32_t size=(uint32_t)m->msg_size,start=(uint32_t)m->msg_bufx%size;
    unsigned n=0;
    while (n<room && from<size) {
        char c=m->msg_bufc[(start+from++)%size];
        out[n++]=c ? c : ' ';
    }
    return n;
}

static void link_sync(__unused void *arg,__unused wait_result_t r)
{
    int ignored;
    (void)sync(kernproc,NULL,&ignored);
    __atomic_store_n((bool *)arg,true,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
// The note for the bootloader, see coral_reason.h.
static vm_offset_t reason_from,reason_to;
static bool reason_get(uint8_t reg,uint8_t *v) { return !hakios_spmi_read(reason_from,reg,v,1); }
static bool reason_put(uint8_t reg,uint8_t v) { return !hakios_spmi_write(reason_to,reg,v); }
static bool link_reason(uint8_t reason)
{
    static const struct coral_reason_io io={reason_get,reason_put};
    struct hakios_spmi arb={0};
    bool ours=false;
    if (!hakios_spmi_map(&arb) || arb.version>>28!=5 || arb.system) return false;
    int n=hakios_spmi_find(&arb,BOOTNOTE_BLOCK,&ours);
    if (n<0 || !ours || hakios_spmi_channel_owner(&arb,(uint32_t)n)) return false;
    reason_from=hakios_spmi_observer(&arb,(uint32_t)n);
    reason_to=ml_io_map(0x0c600000UL+ARB_WRITE_CHANNEL*(unsigned)n,ARB_WRITE_SIZE);
    hakios_spmi_lock();
    bool ok=reason_from && reason_to && coral_reason_set(&io,reason);
    hakios_spmi_unlock();
    return ok;
}
static void link_restart(bool fastboot)
{
    static bool synced;
    thread_t t;
    printf("CORAL USB restart asked for\n");
    if (kernel_thread_start(link_sync,&synced,&t)==KERN_SUCCESS) thread_deallocate(t);
    for (unsigned i=0;i<50 && !__atomic_load_n(&synced,__ATOMIC_ACQUIRE);i++) delay_for_interval(100,NSEC_PER_MSEC);
    // The last thing before it, so that nothing else can use the note.
    if (fastboot) printf("CORAL USB %s\n",link_reason(BOOTNOTE_FASTBOOT) ? "the bootloader will stay" : "the bootloader takes no note, Android as always");
    coral_guard_reset(fastboot ? "TO FASTBOOT" : "USB RESTART");
}

// ---- the screen and a finger, coral_hands.h ----------------------------------
extern void coral_key_change(unsigned key,bool down);
extern struct coral_hand coral_lab_hand;        // The touch thread moves it
struct coral_hand coral_lab_hand;
static struct coral_shot link_shot;
static uint8_t *link_packed;
static uint32_t link_packed_room;

static bool link_hands_allowed(void)
{
    static int on=-1;
    if (on<0 && !PE_parse_boot_argn("coral_hands",&on,sizeof(on))) on=1;
    return on>0;
}
static bool link_pack(const uint32_t *pixels,uint32_t wide,uint32_t high)
{
    uint32_t room=hands_room(wide,high);
    link_shot.bytes=0;
    if (link_packed_room!=room) {
        if (link_packed) kfree_data(link_packed,link_packed_room);
        link_packed=kalloc_data(room,Z_WAITOK);
        link_packed_room=link_packed ? room : 0;
    }
    if (!link_packed) return false;
    link_shot.bytes=hands_pack(link_packed,pixels,wide,high);
    link_shot.light=(uint32_t)__atomic_load_n(&coral_light_raw,__ATOMIC_RELAXED);
    return true;
}
// Before iOS draws, the panel shows ABL's picture with the text of the start, in
// the panel's own size. The kernel writes into it at any time.
static bool link_shoot_start(void)
{
    link_shot=(struct coral_shot){.magic=HANDS_MAGIC,.wide=SCAN_WIDE,.high=SCAN_HIGH};
    if (!coral_panel_ready()) return false;
    uint32_t bytes=SCAN_STRIDE*SCAN_HIGH,*pixels=kalloc_data(bytes,Z_WAITOK);
    if (!pixels) return false;
    memcpy(pixels,(const void *)vinfo.v_baseaddr,bytes);
    bool ok=link_pack(pixels,SCAN_WIDE,SCAN_HIGH);
    kfree_data(pixels,bytes);
    return ok;
}
// What the panel shows now. Its buffer is drawn into again two frames later at
// the earliest, so a copy that took longer than that is tried again.
static bool link_shoot(void)
{
    uint32_t wide=coral_panel.wide,high=coral_panel.high;
    vm_offset_t room=coral_room();
    if (!room || !coral_panel.on || !wide || !high) return link_shoot_start();
    link_shot=(struct coral_shot){.magic=HANDS_MAGIC,.wide=wide,.high=high};
    static uint32_t *pixels;
    if (!pixels) pixels=kalloc_data(wide*high*4,Z_WAITOK);
    if (!pixels) return false;
    bool whole=false;
    for (unsigned tries=0;tries<6 && !whole;tries++) {
        unsigned before=__atomic_load_n(&coral_swaps,__ATOMIC_ACQUIRE),b=__atomic_load_n(&coral_panel.shown,__ATOMIC_ACQUIRE);
        if (!b || b>SCAN_BUFFERS) return false;
        const uint8_t *from=(const uint8_t *)(room+(coral_scan_address(&coral_panel,b)-CORAL_SCAN_FB-SCAN_FIRST));
        for (uint32_t y=0;y<high;y++) memcpy(pixels+y*wide,from+y*coral_panel.stride,wide*4);
        whole=__atomic_load_n(&coral_swaps,__ATOMIC_ACQUIRE)-before<2;
    }
    link_shot.flags=whole ? 0 : HANDS_TORN;
    return link_pack(pixels,wide,high);
}
#if CORAL_CAMERA
// The camera's last picture goes the way of the screen's (coral_camera.c).
extern bool coral_camera_picture(bool (*take)(const uint32_t *pixels,uint32_t wide,uint32_t high));
static bool link_developed(const uint32_t *pixels,uint32_t wide,uint32_t high)
{
    link_shot=(struct coral_shot){.magic=HANDS_MAGIC,.wide=wide,.high=high};
    return link_pack(pixels,wide,high);
}
#endif
static unsigned link_picture(char *out,unsigned room,uint32_t from)
{
    if (!link_hands_allowed()) return 0;
    if (!link_shot.bytes) link_shot=(struct coral_shot){.magic=HANDS_MAGIC,.wide=coral_panel.wide,.high=coral_panel.high};
    uint32_t all=HANDS_HEAD+link_shot.bytes;
    if (from>=all || (from && from<HANDS_HEAD)) return 0;
    if (!from) {
        if (room>HANDS_HEAD) room=HANDS_HEAD;
        uint64_t person=__atomic_load_n(&coral_person_ms,__ATOMIC_ACQUIRE);
        link_shot.quiet=hands_quiet(panel_now()/NSEC_PER_MSEC,person);
        memcpy(out,&link_shot,room);
        return room;
    }
    if (room>all-from) room=all-from;
    memcpy(out,link_packed+(from-HANDS_HEAD),room);
    return room;
}
static bool link_hand(unsigned what,unsigned value,unsigned index)
{
    struct coral_hand *h=&coral_lab_hand;
    switch (what) {
    case CORAL_USB_SHOT:
#if CORAL_CAMERA
        if (value==1 && !index) return coral_camera_picture(link_developed);
#endif
        return !value && !index && link_shoot();
    case CORAL_USB_FROM: case CORAL_USB_TO: {
        if (hands_busy(h)) return false;
        uint16_t *end=what==CORAL_USB_FROM ? h->from : h->to;
        end[0]=(uint16_t)value;
        end[1]=(uint16_t)index;
        return true;
    }
    case CORAL_USB_GESTURE: return hands_ask(h,value,index);
    case CORAL_USB_KEY:
        if (!value || value>3 || index) return false;
        printf("CORAL USB presses button %u\n",value);
        coral_key_change(value,true);
        delay_for_interval(120,NSEC_PER_MSEC);
        coral_key_change(value,false);
        return true;
    default: return false;
    }
}
static bool link_hands(unsigned what,unsigned value,unsigned index)
{
    if (!link_hands_allowed()) return false;
    bool ok=link_hand(what,value,index);
    // Looking counts too. The next touch is seldom far.
    __atomic_store_n(&coral_mac_ms,panel_now()/NSEC_PER_MSEC,__ATOMIC_RELEASE);
    return ok;
}

// drivers/radio/mpss.c. Wi-Fi starts by itself some time after the first of these is called; the other asks over the cable.
#if CORAL_RADIO
extern void hakios_mpss_init(void);
extern bool coral_modem_run(unsigned steps);
#else
#define coral_modem_run NULL
#endif

static unsigned link_begin(void)
{
    static const struct coral_usb_io io={link_read,link_write,link_pause,link_text,link_log,
                                            coral_hitch_read,coral_hitch_control,coral_hitch_waiting,coral_modem_run,
                                            link_picture,link_hands};
    vm_offset_t gcc=ml_io_map(0x00100000,0x90000),room=coral_room();
    if (!gcc || !room) return 2;
    // Without its power domain and these two clocks no register answers.
    if (!(link_get(gcc+0xf004)>>31)) return 3;
    if (link_get(gcc+0xf010)>>31 || link_get(gcc+0xf078)>>31) return 4;
    coral_usb_regs=ml_io_map(0x0a600000,DWC_BYTES);
    coral_usb_smmu=ml_io_map(CORAL_APPS_SMMU,CORAL_APPS_SMMU_BYTES);
    vm_offset_t wrapper=ml_io_map(0x0a6f8800,0x100);
    if (!coral_usb_regs || !coral_usb_smmu || !wrapper) return 5;
    unsigned code=coral_usb_stream(link_smmu_read,link_smmu_write);
    if (code) return 10+code;
    if (!coral_usb_start(&coral_link,&io,(volatile uint8_t *)(room+CORAL_ROOM_USB-SCAN_FIRST),
                         CORAL_SCAN_FB+CORAL_ROOM_USB)) return 6;
    // The cable is there: say so in place of the sensing Android would do.
    link_put(wrapper+0x10,link_get(wrapper+0x10)|1u<<20|1u<<28);
    link_put(wrapper+0x30,link_get(wrapper+0x30)|1u<<24);
    // Nothing of the sound or the cameras runs before it is asked for here.
#if CORAL_AUDIO || CORAL_CAMERA || CORAL_CHIPS || CORAL_VIDEO
    coral_usb_media=coral_media_run;
#endif
    coral_usb_run(&coral_link);
    return 0;
}

static void link_worker(__unused void *arg,__unused wait_result_t r)
{
    // After the disks, touch and the first checks of the start.
    while (panel_now()<12000000000ull || (!coral_room() && panel_now()<60000000000ull)) delay_for_interval(200,NSEC_PER_MSEC);
    coral_quiet("coral: the cable");
    unsigned code=link_begin();
    __atomic_store_n(&coral_usb_code,code,__ATOMIC_RELEASE);
    printf("CORAL USB %s, code %u\n",code ? "off" : "ready",code);
    unsigned asked=0;
    uint64_t soon=0,looked=0;
    while (!code && !coral_link.broken) {
        coral_usb_poll(&coral_link);
        if (coral_link.restart) link_restart(coral_link.fastboot);
        // One request seldom comes alone. The next is there within moments.
        if (coral_link.configured && asked!=coral_link.requests) soon=panel_now()+4000000;
        asked=coral_link.requests;
        if (panel_now()-looked>50000000) { coral_sign_look(); looked=panel_now(); }
        if (panel_now()<soon) delay(20);
        else delay_for_interval(coral_link.configured ? 2 : 10,NSEC_PER_MSEC);
    }
    if (!code) __atomic_store_n(&coral_usb_code,7,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
static void coral_link_start(void)
{
    thread_t t;
#if CORAL_RADIO
    hakios_mpss_init();
#endif
    if (kernel_thread_start(link_worker,NULL,&t)==KERN_SUCCESS) thread_deallocate(t);
}
