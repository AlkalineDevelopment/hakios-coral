// SPDX-License-Identifier: MIT
// Temporary handoff from ABL's physical CPU 0 to the prime core. Executed
// entirely with DAIF masked and translation and data caches off on both cores.
// CPU 0 never leaves a resident loader behind. XNU must start it again.
#pragma once
#if CORAL_CORES != 8 || !defined(CORAL_TIMED)
#error "The prime handoff requires eight CPUs and reset vectors"
#endif

#ifdef CORAL_VIRT
#define PRIME_ID 7u
#else
#define PRIME_ID 0x700u
#endif
#define PSCI_CPU_ON64 0xc4000003u
#define PSCI_CPU_OFF32 0x84000002u
#define PSCI_AFFINITY64 0xc4000004u
#define DSB() __asm__ volatile("dsb sy" ::: "memory")

extern __attribute__((visibility("hidden"))) void prime_start(void);
extern _Noreturn void probe_reset(void);

struct transfer {
    uint64_t entry, args, frequency;
    volatile uint32_t ready;
};
static struct transfer handoff __attribute__((aligned(64)));

static inline uint32_t on_prime(void)
{
    register uint64_t x0 __asm__("x0")=PSCI_CPU_ON64;
    register uint64_t x1 __asm__("x1")=PRIME_ID;
    register uint64_t x2 __asm__("x2")=(uintptr_t)prime_start;
    register uint64_t x3 __asm__("x3")=(uintptr_t)&handoff;
#ifdef CORAL_VIRT
    __asm__ volatile("hvc #0" : "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3) :: "memory");
#else
    __asm__ volatile("smc #0" : "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3) :: "memory");
#endif
    return (uint32_t)x0;
}

// Entered with a private stack by prime_start. Firmware supplies the context.
_Noreturn void prime_accept(struct transfer *context)
{
    DSB();
    if (context!=&handoff || (READ(mpidr_el1)&0xff00ffffffULL)!=PRIME_ID ||
        READ(cntfrq_el0)!=context->frequency ||
        context->entry<CORAL_HI || context->entry>=CORAL_HI_END ||
        context->args<CORAL_HI || context->args>=CORAL_HI_END) probe_reset();
    uint64_t start=READ(cntvct_el0);
    context->ready=1;
    DSB();
    for (;;) {
        uint32_t state=psci_query(PSCI_AFFINITY64,0);
        if (state==1) break;
        if (state!=0 || READ(cntvct_el0)-start>2*context->frequency) probe_reset();
    }
    // No other core is allowed to be executing when the kernel starts.
    for (unsigned i=1; i<=7; ++i) {
        unsigned mpidr=i*(PRIME_ID/7);
        if (psci_query(PSCI_AFFINITY64,mpidr)!=(i==7 ? 0u : 1u)) probe_reset();
    }
    jump(context->entry,context->args);
    __builtin_unreachable();
}

static _Noreturn void launch_prime(uint64_t entry, uint64_t args, uint64_t freq)
{
    handoff=(struct transfer){.entry=entry,.args=args,.frequency=freq};
    DSB();
    if (on_prime()) probe_reset();
    uint64_t start=READ(cntvct_el0);
    while (!handoff.ready)
        if (READ(cntvct_el0)-start>freq) probe_reset();
    DSB();
    (void)psci_query(PSCI_CPU_OFF32,0);
    probe_reset(); // CPU_OFF must not return
}
