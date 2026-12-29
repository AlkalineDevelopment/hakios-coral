// SPDX-License-Identifier: APSL-2.0
// Included by coral_startup.h. The USB device of coral_usb.h with the real
// controller, and what it tells. Only in builds with CORAL_USB=1: whoever
// holds the cable can read the kernel log and restart the phone.
#pragma once
#include <sys/msgbuf.h>
#include <sys/sysproto.h>
#include "coral_usb.h"
#include "coral_hitch.h"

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
static void link_restart(void)
{
    static bool synced;
    thread_t t;
    printf("CORAL USB restart asked for\n");
    if (kernel_thread_start(link_sync,&synced,&t)==KERN_SUCCESS) thread_deallocate(t);
    for (unsigned i=0;i<50 && !__atomic_load_n(&synced,__ATOMIC_ACQUIRE);i++) delay_for_interval(100,NSEC_PER_MSEC);
    coral_guard_reset("USB RESTART");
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
                                            coral_hitch_read,coral_hitch_control,coral_hitch_waiting,coral_modem_run};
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
    coral_usb_run(&coral_link);
    return 0;
}

static void link_worker(__unused void *arg,__unused wait_result_t r)
{
    // After the disks, touch and the first checks of the start.
    while (panel_now()<12000000000ull || (!coral_room() && panel_now()<60000000000ull)) delay_for_interval(200,NSEC_PER_MSEC);
    unsigned code=link_begin();
    __atomic_store_n(&coral_usb_code,code,__ATOMIC_RELEASE);
    printf("CORAL USB %s, code %u\n",code ? "off" : "ready",code);
    while (!code && !coral_link.broken) {
        coral_usb_poll(&coral_link);
        if (coral_link.restart) link_restart();
        delay_for_interval(coral_link.configured ? 2 : 10,NSEC_PER_MSEC);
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
