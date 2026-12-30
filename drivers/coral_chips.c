// SPDX-License-Identifier: APSL-2.0
// coral_chips.h on the phone. Only in builds with CORAL_CHIPS=1, and only when
// phone-usb asks. It looks and gives back. Nothing is left on.
#include "coral_ufs_profile.h"
#if CORAL_CHIPS
#include <kern/clock.h>
#include <kern/thread.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <sys/systm.h>
#include <sys/board/input.h>
#include "kernel.h"
#include "board.h"
#define HAKIOS_MMIO_EXACT
#include "mmio.h"
#include "time.h"
#include "spmi.h"
#include "coral_chips.h"

static struct { uint32_t at; vm_offset_t to; } chip_tiles[]={{0x03500000,0},{0x03900000,0},{0x03d00000,0}};
static vm_offset_t chip_address(uint32_t at)
{
    for (unsigned i=0;i<3;i++) if (at-chip_tiles[i].at<0x100000) return chip_tiles[i].to+(at-chip_tiles[i].at);
    panic("chips: no such pin %x",at);
}
static uint32_t chip_get(uint32_t at)
{
    uint32_t v=rd(chip_address(at));
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}
static void chip_put(uint32_t at,uint32_t v)
{
    __asm__ volatile("dsb sy" ::: "memory");
    wr(chip_address(at),v);
    __asm__ volatile("dsb sy" ::: "memory");
}
static void chip_nap(unsigned us)
{
    if (us<1000) delay((int)us);
    else delay_for_interval(us,NSEC_PER_USEC);
}
static const struct coral_io chip_io={chip_get,chip_put,chip_nap};
// The pins, for whoever drives the amplifiers (coral_sound.c). NULL if they cannot be reached
const struct coral_io *coral_chip_pins(void);
const struct coral_io *coral_chip_pins(void)
{
    for (unsigned i=0;i<3;i++) if (!chip_tiles[i].to && !(chip_tiles[i].to=ml_io_map(chip_tiles[i].at,0x100000))) return NULL;
    return &chip_io;
}

static void chip_amps(void)
{
    static const char *const words[]={"ok","no answer","bus held","clock held","refused"};
    for (unsigned i=0;i<2;i++) {
        struct coral_amp_look a;
        bool ok=coral_amp_ask(&chip_io,&coral_amps[i],&a);
        printf("CORAL CHIPS amplifier %s: %s, bus %s, id %05x, revision %04x, otp %08x, power %08x %08x, status %08x\n",
               coral_amps[i].name,ok ? "CS35L36, powered down" : "NOT AS EXPECTED",words[a.code],a.id,a.revision,a.otp,
               a.power1,a.power2,a.status);
    }
}
static void chip_ear(void)
{
    struct coral_ear_look e;
    bool ok=coral_ear_ask(&chip_io,&e);
    printf("CORAL CHIPS microphones: %s, id %08x, rom %08x, status %08x\n",ok ? "answers" : "SILENT",e.id,e.rom,e.status);
}

static void chip_port(unsigned seconds)
{
    static const char *const words[]={"empty","settling","power from the other side","a USB device","analog headphones","wet","odd"};
    static struct hakios_spmi arb;
    uint8_t was[4]={0},v[4],mode;
    int channel=(arb.core || hakios_spmi_map(&arb)) ? hakios_spmi_find(&arb,PORT_ID,NULL) : -1;
    if (channel<0) { printf("CORAL CHIPS port: no way to it\n"); return; }
    vm_offset_t from=hakios_spmi_observer(&arb,(uint32_t)channel);
    for (unsigned i=0;i<seconds*50;i++) {
        hakios_spmi_lock();
        const char *problem=hakios_spmi_read(from,PORT_SINK,&v[0],1);
        if (!problem) problem=hakios_spmi_read(from,PORT_SOURCE,&v[1],1);
        if (!problem) problem=hakios_spmi_read(from,PORT_SOURCE+1,&v[2],1);
        if (!problem) problem=hakios_spmi_read(from,PORT_MISC,&v[3],1);
        if (!problem) problem=hakios_spmi_read(from,PORT_MODE,&mode,1);
        hakios_spmi_unlock();
        if (problem) printf("CORAL CHIPS port: %s\n",problem);
        else if (!i || memcmp(v,was,sizeof(v)))
            printf("CORAL CHIPS port: %s (sink %02x source %02x state %02x misc %02x, mode %02x), %u.%02u s\n",
                   words[coral_port_what(v[1],v[3])],v[0],v[1],v[2],v[3],mode,i/50,i%50*2);
        if (problem) return;
        memcpy(was,v,sizeof(v));
        delay_for_interval(20,NSEC_PER_MSEC);
    }
    printf("CORAL CHIPS port: %u s are over\n",seconds);
}

static bool chip_busy;
static void chip_work(void *arg,__unused wait_result_t r)
{
    unsigned what=(unsigned)(uintptr_t)arg;
    const bool ready=coral_chip_pins()!=NULL;
    if (what>>8) chip_port(what>>8);
    else if (!ready) printf("CORAL CHIPS cannot reach the pins\n");
    else if (what==1) chip_amps();
    else chip_ear();
    __atomic_store_n(&chip_busy,false,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}
static bool chip_ask(unsigned what)
{
    thread_t t;
    if (__atomic_exchange_n(&chip_busy,true,__ATOMIC_ACQ_REL)) return false;
    if (kernel_thread_start(chip_work,(void *)(uintptr_t)what,&t)!=KERN_SUCCESS) {
        __atomic_store_n(&chip_busy,false,__ATOMIC_RELEASE);
        return false;
    }
    thread_deallocate(t);
    return true;
}
// From coral_media.h: 1 the amplifiers, 2 the microphones' chip. The port for
// so many seconds.
bool coral_chips_run(unsigned what),coral_port_run(unsigned seconds);
bool coral_chips_run(unsigned what) { return (what==1 || what==2) && chip_ask(what); }
bool coral_port_run(unsigned seconds) { return seconds && seconds<=255 && chip_ask(seconds<<8); }
#endif
