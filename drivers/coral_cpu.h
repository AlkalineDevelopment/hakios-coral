// SPDX-License-Identifier: APSL-2.0
// HakiOS overlay, 2026-12-27. Only included by bsd/dev/board/input.c.
// The CPU join hook runs with interrupts masked. No allocations or prints.
#pragma once
#include "coral_ufs_profile.h"

#include "kconfig.h"

static uint32_t coral_cpu_bits;
#if CORAL_DSU
#include "coral_bypass.h"
#include "coral_l3.h"
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/kalloc.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
static struct { uint64_t midr,pfr1,control; unsigned bypass; } coral_core_says[8];
static int32_t coral_ask_firmware(uint32_t function,uint32_t argument)
{
    register uint64_t x0 __asm__("x0")=function;
    register uint64_t x1 __asm__("x1")=argument;
    register uint64_t x2 __asm__("x2")=0;
    register uint64_t x3 __asm__("x3")=0;
    __asm__ volatile("smc #0" : "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3) : :
        "x4","x5","x6","x7","x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","cc","memory");
    return (int32_t)x0;
}
// Tenths of a nanosecond a round, the best of three. No other thread and no other core meanwhile.
static unsigned coral_bypass_tenths(const uint32_t *far)
{
    static uint32_t near[BYPASS_NEAR],sink[16];
    static unsigned at;
    uint64_t best=UINT64_MAX;
    coral_bypass_near(near);
    for (unsigned i=0;i<3;i++) {
        uint64_t from=mach_absolute_time(),ns;
        (void)coral_bypass_rounds(far,near,sink,&at);
        absolutetime_to_nanoseconds(mach_absolute_time()-from,&ns);
        if (ns<best) best=ns;
    }
    return (unsigned)(best*10/BYPASS_ROUNDS);
}
static void coral_bypass_watch(__unused void *arg,__unused wait_result_t result)
{
    uint32_t *far=kalloc_data(CORAL_L3_LINES*64,Z_WAITOK);
    uint64_t sum[3]={0};
    unsigned times=0,worst=0;
    if (far) {
        coral_l3_chain(far);
        // The four big cores are the first four. Whichever this thread is on, for a minute and a half.
        for (unsigned i=0;i<200;i++) {
            bool allowed=ml_set_interrupts_enabled(false);
            unsigned here=(unsigned)cpu_number();
            if (here<4 && coral_core_says[here].bypass==BYPASS_RELEASED) {
                // As it is found, held back, released: right after one another, at one speed.
                unsigned found=coral_bypass_tenths(far);
                (void)coral_ask_firmware(SMCCC_WORKAROUND_2,1);
                unsigned held=coral_bypass_tenths(far);
                (void)coral_ask_firmware(SMCCC_WORKAROUND_2,0);
                unsigned free=coral_bypass_tenths(far);
                sum[0]+=found;
                sum[1]+=held;
                sum[2]+=free;
                if (free && found*100/free>worst) worst=found*100/free;
                times++;
            }
            (void)ml_set_interrupts_enabled(allowed);
            assert_wait_timeout((event_t)&coral_core_says,THREAD_UNINT,300,NSEC_PER_MSEC);
            thread_block(THREAD_CONTINUE_NULL);
        }
        kfree_data(far,CORAL_L3_LINES*64);
        unsigned n=times ? times : 1,mean[3];
        for (unsigned i=0;i<3;i++) mean[i]=(unsigned)(sum[i]/n);
        printf("CORAL CORE loads before stores, %u looks: as found %u.%u ns a round, held back %u.%u, released %u.%u; found at worst %u%% of released\n",
               times,mean[0]/10,mean[0]%10,mean[1]/10,mean[1]%10,mean[2]/10,mean[2]%10,worst);
    }
    thread_terminate(current_thread());
}
// Every kind of core once, when all of them run.
void coral_cores_say(void);
void coral_cores_say(void)
{
    static const char *const how[]={"unknown","by the kernel's bit","harmless here","released by the firmware","not said"};
    for (unsigned cpu=0;cpu<8;cpu++) {
        if (cpu && coral_core_says[cpu].midr==coral_core_says[cpu-1].midr &&
            coral_core_says[cpu].bypass==coral_core_says[cpu-1].bypass) continue;
        printf("CORAL CORE %u: MIDR %#llx PFR1 %#llx SCTLR %#llx, loads before stores: %s\n",cpu,coral_core_says[cpu].midr,
               coral_core_says[cpu].pfr1,coral_core_says[cpu].control,how[coral_core_says[cpu].bypass]);
    }
    thread_t thread;
    if (kernel_thread_start(coral_bypass_watch,NULL,&thread)==KERN_SUCCESS) thread_deallocate(thread);
}
#include "coral_dsu_digest.h"
bool coral_cpu_map_ready(void);
bool coral_cpu_map_ready(void)
{
    // All eight logical CPUs, all eight physical affinities, CPU7 first.
    // Reject either an inconsistent ordering or a failed join.
    return __atomic_load_n(&coral_cpu_bits,__ATOMIC_ACQUIRE)==0x1700ffffu;
}
static uint32_t coral_sha2_bits;
uint32_t coral_sha2_mask(void);
uint32_t coral_sha2_mask(void)
{
    return __atomic_load_n(&coral_sha2_bits,__ATOMIC_ACQUIRE);
}
#endif
#if CONFIG_SPARSE_IMAGE || CORAL_DSU
// Read feature ID fields (Arm DDI 0487) on each logical CPU. No keys or
// state changes. Report the ISAR1 fields only, not support for an entire ABI.
static uint32_t coral_isa_bits;
#endif

void coral_cpu_join(uint32_t cpu, uint32_t expected, uint64_t mpidr);
void coral_cpu_join(uint32_t cpu, uint32_t expected, uint64_t mpidr)
{
    uint64_t actual=mpidr & 0xff00ffffffULL;
    uint32_t flags;
    // Validate either the original or reversed physical ordering. MPIDR 0
    // occurs at opposite ends of the two lists and is valid in both encodings.
    unsigned physical=actual<8 ? (unsigned)actual : (unsigned)(actual>>8);
    if (cpu>=8 || actual!=expected || physical>=8 ||
        (actual!=physical && actual!=(physical<<8)) ||
        (physical!=cpu && physical!=7-cpu)) {
        flags=1u<<31;
    } else {
        flags=1u<<cpu;
#if CONFIG_SPARSE_IMAGE || CORAL_DSU
        uint64_t isa=__builtin_arm_rsr64("ID_AA64ISAR1_EL1");
        uint32_t reported=flags;
        if ((isa>>4)&0xff) reported|=flags<<8;    // APA or API
        if ((isa>>24)&0xff) reported|=flags<<16;  // GPA or GPI
        __atomic_fetch_or(&coral_isa_bits,reported,__ATOMIC_RELEASE);
#endif
        if (actual==(physical<<8)) flags|=1u<<(8+physical);
        if (cpu==0) flags|=physical<<24;
        flags|=physical==cpu ? 1u<<27 : 1u<<28;
    }
#if CORAL_DSU
    if (cpu<8) {
        coral_core_says[cpu].midr=__builtin_arm_rsr64("MIDR_EL1");
        coral_core_says[cpu].pfr1=__builtin_arm_rsr64("ID_AA64PFR1_EL1");
        coral_core_says[cpu].control=__builtin_arm_rsr64("SCTLR_EL1");
        coral_core_says[cpu].bypass=coral_bypass_allow(coral_core_says[cpu].pfr1,coral_ask_firmware);
    }
    // Every core can execute a synchronous read. An invalid CPU identity
    // or unsupported instruction set makes the fallback sticky.
    unsigned bit=(flags>>31) ? 1u<<31 :
        coral_sha2_flag(cpu,__builtin_arm_rsr64("ID_AA64ISAR0_EL1"));
    __atomic_fetch_or(&coral_sha2_bits,bit,__ATOMIC_RELEASE);
#endif
    __atomic_fetch_or(&coral_cpu_bits,flags,__ATOMIC_RELEASE);
}

static int sysctl_coral_cpu SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint32_t count=0;
    (void)PE_parse_boot_argn("cpus",&count,sizeof(count));
    uint32_t v=__atomic_load_n(&coral_cpu_bits,__ATOMIC_ACQUIRE);
    uint32_t first=0;
    (void)PE_parse_boot_argn("coral_first",&first,sizeof(first));
    if ((first!=0 && first!=7) || ((v>>24)&7)!=first ||
        ((v>>27)&3)!=(first ? 2 : 1) || (first && count!=8)) v|=1u<<31;
    v|=(count&0xff)<<16;
    return SYSCTL_OUT(req,&v,sizeof(v));
}

SYSCTL_DECL(_kern_hakios);
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_cpu, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
            NULL,0,sysctl_coral_cpu,"I","Coral CPU join and affinity masks");

#if CONFIG_SPARSE_IMAGE || CORAL_DSU
static int sysctl_coral_isa SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint32_t v=__atomic_load_n(&coral_isa_bits,__ATOMIC_ACQUIRE);
    return SYSCTL_OUT(req,&v,sizeof(v));
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_isa, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
            NULL,0,sysctl_coral_isa,"I","ISAR1 masks: sampled, address, generic");

// Verify the loader inputs as seen by the kernel itself. User space may
// receive a shortened kern.bootargs. Export only the matching bits.
static int sysctl_coral_profile SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint32_t mask=0, cores=0, first=0, console=0;
    uint64_t offset=0;
    char root[16]={0};
    if (PE_parse_boot_argn("cpus",&cores,sizeof(cores)) && cores==8) mask|=1u;
    if (PE_parse_boot_argn("coral_first",&first,sizeof(first)) && first==7) mask|=2u;
    if (PE_parse_boot_argn("console_screen",&console,sizeof(console)) && console==1) mask|=4u;
    if (PE_parse_boot_argn("rd",root,sizeof(root)) && !memcmp(root,"md0",4)) mask|=8u;
    if (PE_parse_boot_argn("apfs_sparse",&offset,sizeof(offset)) && offset==(4ULL<<20)) mask|=16u;
#if !CONFIG_QCOM_UFS && !CONFIG_VIRTIO_BLK && !CONFIG_IOKIT_MEDIA && !CONFIG_APFS_CHECK
#if CORAL_DSU
    mask|=128u;
#else
    mask|=32u;
#endif
#elif !CONFIG_QCOM_UFS && CONFIG_VIRTIO_BLK && !CONFIG_IOKIT_MEDIA && !CONFIG_APFS_CHECK
    mask|=64u;
#endif
    return SYSCTL_OUT(req,&mask,sizeof(mask));
}

SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_profile, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
            NULL,0,sysctl_coral_profile,"I","Coral RAM boot settings and storage isolation");
#endif
