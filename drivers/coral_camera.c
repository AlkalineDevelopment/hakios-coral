// SPDX-License-Identifier: APSL-2.0
// coral_camera.h on the phone. Only in builds with CORAL_CAMERA=1, and there
// only when phone-usb asks: one camera after the other gets its supplies, says
// its name and is turned off again. No picture yet.
#include "coral_ufs_profile.h"
#if CORAL_CAMERA
#include <kern/clock.h>
#include <kern/locks.h>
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
#include "coral_camera.h"
#include "coral_camera_tables.h"        // tools/camera_sensors.py

// Every register this file can reach.
static struct { uint32_t at,bytes; vm_offset_t to; } cam_maps[]={
    {0x03900000,0x100000,0},            // The pins' north tile
    {0x0010b000,0x1000,0},              // The camera's two gates in the global clock controller
    {CAM_CC,0x10000,0},
};
static vm_offset_t cam_address(uint32_t at)
{
    for (unsigned i=0;i<sizeof(cam_maps)/sizeof(cam_maps[0]);i++)
        if (at-cam_maps[i].at<cam_maps[i].bytes) return cam_maps[i].to+(at-cam_maps[i].at);
    panic("camera: no such register %x",at);
}
static uint32_t cam_get(uint32_t at)
{
    uint32_t v=rd(cam_address(at));
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}
static void cam_put(uint32_t at,uint32_t v)
{
    __asm__ volatile("dsb sy" ::: "memory");
    wr(cam_address(at),v);
    __asm__ volatile("dsb sy" ::: "memory");
}
static void cam_nap(unsigned us)
{
    if (us<1000) delay((int)us);
    else delay_for_interval(us,NSEC_PER_USEC);
}

static struct hakios_spmi cam_arb;
static struct { int channel; vm_offset_t write; } cam_gpio[13];
static bool cam_gpio_find(unsigned n)
{
    bool ours=false;
    if (n!=6 && n!=7 && n!=9) return false;                 // The cameras' resets, nothing else of PM8150L
    if (cam_gpio[n].write) return true;
    int channel=hakios_spmi_find(&cam_arb,(uint16_t)(0x4c0+n-1),&ours);
    if (channel<0 || !ours) return false;
    cam_gpio[n].channel=channel;
    cam_gpio[n].write=ml_io_map(0x0c600000UL+ARB_WRITE_CHANNEL*(unsigned)channel,ARB_WRITE_SIZE);
    return cam_gpio[n].write!=0;
}
static bool cam_gpio_get(unsigned n,uint8_t reg,uint8_t *v)
{
    if (!cam_gpio_find(n)) return false;
    hakios_spmi_lock();
    const char *problem=hakios_spmi_read(hakios_spmi_observer(&cam_arb,(uint32_t)cam_gpio[n].channel),reg,v,1);
    hakios_spmi_unlock();
    return !problem;
}
static bool cam_gpio_set(unsigned n,uint8_t reg,uint8_t v)
{
    if (!cam_gpio_find(n)) return false;
    hakios_spmi_lock();
    const char *problem=hakios_spmi_write(cam_gpio[n].write,reg,v);
    hakios_spmi_unlock();
    return !problem;
}

static const struct coral_cam_io cam_io={{cam_get,cam_put,cam_nap},cam_gpio_get,cam_gpio_set};
static bool cam_busy,cam_stop;

static bool cam_ready(void)
{
    for (unsigned i=0;i<sizeof(cam_maps)/sizeof(cam_maps[0]);i++)
        if (!cam_maps[i].to && !(cam_maps[i].to=ml_io_map(cam_maps[i].at,cam_maps[i].bytes))) return false;
    return cam_arb.core || hakios_spmi_map(&cam_arb);
}
static void cam_work(void *arg,__unused wait_result_t r)
{
    static const char *const words[]={"ok","unknown","regulator silent","regulator write","voltage","supply in use","no reset line",
        "no bus clock","no power domain","clock in use","no clock","camera silent","wrong id","NOT PUT BACK"};
    static struct coral_cam cam;
    unsigned what=(unsigned)(uintptr_t)arg;
    if (!cam_ready()) printf("CORAL CAMERA cannot reach its registers\n");
    else if (what==1) {
        uint8_t on[5]={0};
        enum coral_cam_code e=coral_cam_pmic(&cam,&cam_io,on);
        printf("CORAL CAMERA regulator: %s, id %02x, switches %02x %02x %02x %02x %02x, detail %x\n",words[e],cam.pmic_id,
               on[0],on[1],on[2],on[3],on[4],cam.detail);
        cam_stop=e==CAM_NOT_BACK;
    } else for (unsigned i=0;i<sizeof(coral_cam_tables)/sizeof(coral_cam_tables[0]) && !cam_stop;i++) {
        if (what!=5 && what!=i+2) continue;
        enum coral_cam_code e=coral_cam_identify(&cam,&cam_io,&coral_cam_tables[i]);
        printf("CORAL CAMERA %s: %s, id %03x, regulator %02x, detail %x\n",coral_cam_tables[i].name,words[e],cam.id,cam.pmic_id,cam.detail);
        // What did not go back stays as it is. Nothing is tried on top of it.
        cam_stop=e==CAM_NOT_BACK;
    }
    __atomic_store_n(&cam_busy,false,__ATOMIC_RELEASE);
    thread_terminate(current_thread());
}

// From coral_media.h: 1 the regulator alone, 2 the wide camera, 3 the tele, 4
// the front one, 5 all three.
bool coral_camera_run(unsigned what);
bool coral_camera_run(unsigned what)
{
    thread_t t;
    if (!what || what>5 || cam_stop || __atomic_exchange_n(&cam_busy,true,__ATOMIC_ACQ_REL)) return false;
    if (kernel_thread_start(cam_work,(void *)(uintptr_t)what,&t)!=KERN_SUCCESS) {
        __atomic_store_n(&cam_busy,false,__ATOMIC_RELEASE);
        return false;
    }
    thread_deallocate(t);
    return true;
}
#endif
