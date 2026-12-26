// SPDX-License-Identifier: APSL-2.0
// HakiOS overlay, 2026-12-26. Only included by bsd/dev/board/input.c.
// Runs on the joining CPU with interrupts masked. No allocations or prints.
#pragma once

static uint32_t coral_cpu_bits;

void coral_cpu_join(uint32_t cpu, uint32_t expected, uint64_t mpidr);
void coral_cpu_join(uint32_t cpu, uint32_t expected, uint64_t mpidr)
{
    uint64_t actual=mpidr & 0xff00ffffffULL;
    uint32_t flags;
    if (cpu>=8 || actual!=expected || (actual!=cpu && actual!=(cpu<<8))) {
        flags=1u<<31;
    } else {
        flags=1u<<cpu;
        if (actual==(cpu<<8)) flags|=1u<<(8+cpu);
    }
    __atomic_fetch_or(&coral_cpu_bits,flags,__ATOMIC_RELEASE);
}

static int sysctl_coral_cpu SYSCTL_HANDLER_ARGS
{
#pragma unused(oidp,arg1,arg2)
    uint32_t count=0;
    (void)PE_parse_boot_argn("cpus",&count,sizeof(count));
    uint32_t v=__atomic_load_n(&coral_cpu_bits,__ATOMIC_ACQUIRE);
    v|=(count&0xff)<<16;
    return SYSCTL_OUT(req,&v,sizeof(v));
}

SYSCTL_DECL(_kern_hakios);
SYSCTL_PROC(_kern_hakios, OID_AUTO, coral_cpu, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
            NULL,0,sysctl_coral_cpu,"I","Coral CPU join and affinity masks");
