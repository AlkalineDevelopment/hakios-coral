// SPDX-License-Identifier: MIT
#include "bridge.h"
#ifdef CORAL_GPU
#include "gpu.h"
#endif
#ifdef CORAL_UFS
#include "ufshc.h"
#include <string.h>
#if defined(CORAL_VIRT) || defined(CORAL_SYSTEM) || !defined(CORAL_PRIME)
#error "UFS diagnostic requires the native eight-core bootstrap"
#endif
// Reserve aligned scratch inside the original Image below XNU RAM.
// Rounding also works if the firmware loads at only 4 KiB alignment.
#ifdef CORAL_DSU
#define CORAL_DMA_POOL CORAL_DSU_POOL
#define CORAL_DMA_ATTR __attribute__((section(".ufs_pool"),aligned(4096)))
#else
#define CORAL_DMA_POOL 16384u
#define CORAL_DMA_ATTR __attribute__((aligned(4096)))
#endif
static uint8_t ufs_page[CORAL_DMA_POOL+16384] CORAL_DMA_ATTR;
#endif
#if CORAL_CORES > 1
#include "affinity.h"
#ifndef CORAL_VIRT
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);
#endif
#endif

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], payload_start[], image_end[];

static void jump(uint64_t entry, uint64_t args)
{
    register uint64_t x0 __asm__("x0") = args;
    // MMU and data cache are still off. Synchronize instruction fetch on the boot CPU.
    __asm__ volatile("dsb sy; ic iallu; dsb sy; isb; mov x30, xzr; br %1"
                     :: "r"(x0), "r"(entry) : "memory", "x30");
    __builtin_unreachable();
}

#ifdef CORAL_PRIME
#include "prime.h"
#endif

void coral_main(const void *tree)
{
    uintptr_t image = (uintptr_t)image_start, end = (uintptr_t)image_end;
    uintptr_t payload = (uintptr_t)payload_start;
    if ((uintptr_t)tree != 0x84500000 || image < 0x80000000 || image > 0x80500000 ||
        payload <= image || end <= payload || end - image > IMAGE_MAX ||
        end > (uintptr_t)tree || (uintptr_t)tree + FDT_MAX > CORAL_FB) return;
    struct report r;
    if (!inspect(tree, FDT_MAX, &r) || !r.ram.ready || !r.timer) return;
#ifdef CORAL_FTS
    if (!r.touch || !r.buttons) return;
#elif defined(CORAL_BUTTONS)
    if (!r.buttons) return;
#endif
    unsigned granule = (READ(id_aa64mmfr0_el1) >> 20) & 15;
    uint64_t freq = READ(cntfrq_el0);
    if ((granule != 1 && granule != 2) || (READ(mpidr_el1) & 0xff00ffffffULL) ||
        READ(CurrentEL) != 4 || (READ(sctlr_el1) & 5)) return;
#ifdef CORAL_VIRT
    if (freq != 62500000) return;
#else
    if (freq != 19200000) return;
#endif
#if CORAL_CORES > 1
    struct affinity map;
#ifndef CORAL_VIRT
    reset_on_fault();
#endif
    if (!r.cpus || !affinity_map(&map,CORAL_CORES)) {
#ifdef CORAL_VIRT
        return;
#else
        probe_reset();
#endif
    }
#endif
    struct plan p;
    bool valid=plan_payload(payload_start, end-payload, &p);
#if (defined(CORAL_RAM_STARTUP) || defined(CORAL_BENCH)) && !defined(CORAL_VIRT)
    p.tsens=valid && coral_tsens_allowed(&r,READ(midr_el1));
    p.gauge=p.tsens && r.gauge;
    p.digitizer=p.gauge && r.touch && r.buttons;
#if defined(CORAL_DSU)
    p.osm=p.gauge && r.osm && r.timer && r.cpus;
    p.skin=p.osm && r.skin;
    p.fcc=p.skin && r.fcc;
    p.lmh=p.fcc && r.lmh;
#ifdef CORAL_GPU
    // The survey's whole comparison. The kernel has no device tree of its own.
    if (p.lmh) {
        struct gpu_nodes nodes;
        gpu_nodes(tree,&r,&nodes);
        p.gpu=0x1000|nodes.failed;
    }
#endif
#ifdef CORAL_BENCH
    p.digitizer=false;
#endif
#endif
#endif
#ifdef CORAL_UFS
    if (valid) p.tsens=coral_tsens_allowed(&r,READ(midr_el1));
    if (valid && r.storage && (READ(midr_el1)&0xff00fff0u)==0x51008050u) {
        uintptr_t dma=((uintptr_t)ufs_page+16383)&~(uintptr_t)16383;
        struct ufs_regs first,second;
        snapshot(&first);
        uint64_t start=ticks();
        while (ticks()-start<freq/100) __asm__ volatile("yield");
        snapshot(&second);
        if (dma>=image && dma+CORAL_DMA_POOL<=payload && !memcmp(&first,&second,sizeof(first)) &&
            idle(&first) && first.cap==0x1587031f && first.ver==0x300 &&
            first.run==1 && !first.task_run && !first.high &&
            ((uint64_t)first.base+1024<=image || first.base>=end))
            p.ufs_dma=(uint32_t)dma;
    }
#endif
    if (!valid || !materialize((uint8_t *)CORAL_XNU_BASE, &p, freq, 0)) {
#ifdef CORAL_RESIDENT
        extern _Noreturn void probe_reset(void);
        probe_reset();
#else
        return;
#endif
    }
    marker((volatile uint32_t *)r.framebuffer, &r, 2, 1, granule, freq/100000);
#ifdef CORAL_PRIME
    launch_prime(CORAL_XNU_BASE+p.entry,CORAL_XNU_BASE+p.args,freq);
#else
    jump(CORAL_XNU_BASE + p.entry, CORAL_XNU_BASE + p.args);
#endif
}
