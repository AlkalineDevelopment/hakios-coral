// SPDX-License-Identifier: APSL-2.0
// Included by coral_fts.c, which owns the power sequencer. One thread reads
// the traffic meter and asks for a RAM speed. See coral_ram.h.
#pragma once
#include "coral_ram.h"

// Low 12 bits: step+1. Then 12 bits of traffic in 16 MiB/s, then a code:
// 1 no database, 2 no sequencer, 3 no meter, 4 nothing sent yet, 16 and up a
// refused request.
static uint32_t ram_state,ram_gpu;
uint32_t coral_ram_waiting;         // MiB/s for processors that wait for it, from coral_governor.h
static vm_offset_t ram_meter_base;
uint64_t coral_frame_at;            // Milliseconds since boot, from the presenter
uint64_t coral_touch_ms;            // And of the last touch report
extern unsigned coral_lmh_ready(void);
extern bool coral_app_starting(void);  // coral_governor.h

uint32_t coral_ram_state(void);
uint32_t coral_ram_state(void) { return __atomic_load_n(&ram_state,__ATOMIC_ACQUIRE); }
void coral_ram_gpu(unsigned level,unsigned bin);
void coral_ram_gpu(unsigned level,unsigned bin)
{
    __atomic_store_n(&ram_gpu,coral_ram_for_gpu(level,bin),__ATOMIC_RELEASE);
}

static uint32_t ram_meter_read(unsigned off) { return read32(ram_meter_base,off); }
static void ram_meter_write(unsigned off,uint32_t value)
{
    write32(ram_meter_base,off,value);
    __asm__ volatile("dsb sy" ::: "memory");
}
static uint64_t ram_ms(void)
{
    uint64_t ns;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns/NSEC_PER_MSEC;
}
static void ram_say(unsigned code,unsigned step,unsigned mib)
{
    unsigned load=mib/16<4096 ? mib/16 : 4095;
    __atomic_store_n(&ram_state,code<<24|load<<12|(step+1),__ATOMIC_RELEASE);
}

static void ram_worker(__unused void *arg,__unused wait_result_t result)
{
    static const struct coral_ram_meter meter={ram_meter_read,ram_meter_write};
    struct coral_ram state={0};
    struct coral_ram_port port;
    struct coral_tcs tcs={0};
    unsigned code=0,sent=CORAL_RAM_STEPS,quiet=0;
    // Touch and the current sensors come first. A request of ours that goes
    // wrong closes the sequencer, and they need it once each.
    for (;;) {
        unsigned stage=__atomic_load_n(&fts_progress,__ATOMIC_ACQUIRE);
        if (coral_lmh_ready() && ((stage>>8)>=FTS_ACTIVE || (stage&255))) break;
        if (ram_ms()>60000) { ram_say(2,0,0); thread_terminate(current_thread()); return; }
        ft_wait(100);
    }
    coral_quiet("coral: RAM speed");        // Now that the small cores are there
    vm_offset_t locator=ml_io_map(0x0c3f000c,8);
    unsigned at=locator ? read32(locator,0) : 0,bytes=locator ? read32(locator,4) : 0;
    vm_offset_t db=at==0x85f20000 && bytes==0x1148 && coral_db_range(at,bytes) ? ml_io_map(at,bytes) : 0;
    unsigned rc=db ? coral_ram_lookup(db,bytes,read32,&port) : CORAL_DB_LOCATION;
    tcs.rsc=ml_io_map(0x18220000,0x4000);
    if (rc) code=1;
    else if (!tcs.rsc || read32(tcs.rsc,0)!=0x10700 || read32(tcs.rsc,12)!=0x800c8104) code=2;
    if (code) {
        printf("CORAL RAM stays as the bootloader left it, code %u.%u\n",code,rc);
        ram_say(code,0,0);
        thread_terminate(current_thread());
        return;
    }
    printf("CORAL RAM MC0 %#x SH0 %#x ACV %#x, meter next\n",port.ram.address,port.cache.address,port.keep);
    ram_meter_base=ml_io_map(CORAL_RAM_METER,0x1000);
    bool metered=ram_meter_base && coral_ram_meter_start(&meter);
    while (!coral_trial_finished()) {
        ft_wait(CORAL_RAM_POLL_MS);
        unsigned peak=0;
        uint64_t now=ram_ms(),frame=__atomic_load_n(&coral_frame_at,__ATOMIC_RELAXED);
        bool drawing=coral_ram_lively(now,frame,0);
        bool moving=drawing || coral_ram_lively(now,0,__atomic_load_n(&coral_touch_ms,__ATOMIC_RELAXED));
        if (metered) {
            metered=coral_ram_meter_read(&meter,&peak);
            // Frames without any traffic at all: the meter does not count.
            quiet=drawing && !peak ? quiet+1 : 0;
            if (quiet>=50) metered=false;
            if (!metered) printf("CORAL RAM meter does not answer, speeds follow the frames\n");
        }
        unsigned step=coral_ram_decide(&state,metered,peak,__atomic_load_n(&ram_gpu,__ATOMIC_ACQUIRE),
                                       moving,now<CORAL_RAM_LAUNCH_MS || coral_app_starting(),
                                       __atomic_load_n(&coral_ram_waiting,__ATOMIC_ACQUIRE));
        if (step!=sent) {
            uint32_t address[3],data[3];
            coral_ram_message(&port,step,address,data);
            const uint32_t msg[3][3]={{TCS_ACK,address[0],data[0]},{TCS_ACK,address[1],data[1]},{TCS_ACK,address[2],data[2]}};
            hakios_rpmh_lock();
            rc=tcs_send(&tcs,msg,address,3,UINT32_MAX);
            hakios_rpmh_unlock();
            if (rc && rc!=41 && rc!=42) {
                printf("CORAL RAM request %#x refused, code %u. The last speed stays\n",data[0],rc);
                ram_say(rc,sent<CORAL_RAM_STEPS ? sent : 0,peak);
                thread_terminate(current_thread());
                return;
            }
            if (!rc) sent=step;     // A busy sequencer is asked again at the next look
        }
        ram_say(sent==CORAL_RAM_STEPS ? 4 : metered ? 0 : 3,sent<CORAL_RAM_STEPS ? sent : 0,peak);
    }
    thread_terminate(current_thread());
}

static void ram_start(void)
{
    uint32_t on=1;
    thread_t thread;
    (void)PE_parse_boot_argn("coral_ram",&on,sizeof(on));
    if (on && kernel_thread_start(ram_worker,NULL,&thread)==KERN_SUCCESS) thread_deallocate(thread);
}
