// SPDX-License-Identifier: APSL-2.0
// HakiOS overlay, 2026-12-27. Only included by bsd/dev/board/input.c.
// The CPU join hook runs with interrupts masked. No allocations or prints.
#pragma once
#include "coral_ufs_profile.h"

#include "kconfig.h"

static uint32_t coral_cpu_bits;
#if CORAL_DSU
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
