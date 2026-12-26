// SPDX-License-Identifier: MIT
// Inspect both banks and the proposed placement. No sample writes to either region.
#include "pixels.h"

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);

struct details {
    uint32_t low, high_start, high, total, fixed, count, pools, mask, clear, ready, done;
};
volatile struct details evidence;

static uint64_t counter(void)
{
    __asm__ volatile("isb" ::: "memory");
    return READ(cntvct_el0);
}

static void line(volatile uint32_t *fb, unsigned y, const char *name, uint32_t v)
{
    char text[11];
    unsigned i = 10;
    text[i] = 0;
    do { text[--i] = '0' + v%10; v/=10; } while (v);
    label(fb, SIDE, y, 12, MUTED, name);
    label(fb, WIDTH-SIDE-78*(10-i), y, 13, WHITE, text+i);
}

static void display(volatile uint32_t *fb, const struct details *d)
{
    bool good = d->ready;
    uint32_t c = good ? MINT : AMBER;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    fill(fb,0,0,WIDTH,26,c);
    fill(fb,0,HEIGHT-26,WIDTH,26,c);
    label(fb,SIDE,150,12,c,"HAKIOS / CORAL");
    label(fb,SIDE,325,23,WHITE,"RAM MAP");
    fill(fb,SIDE,580,WIDTH-2*SIDE,152,c);
    label(fb,SIDE+44,613,12,DARK,good ? "BANKS CLEAR" : "CHECK BANKS");
    line(fb,866,"LOW MIB",d->low);
    line(fb,1028,"HIGH BASE",d->high_start);
    line(fb,1190,"HIGH MIB",d->high);
    line(fb,1352,"TOTAL MIB",d->total);
    line(fb,1514,"FIXED",d->fixed);
    line(fb,1676,"POOLS",d->count);
    line(fb,1838,"DMA MIB",d->pools);
    line(fb,2000,"POOL MASK",d->mask);
    line(fb,2162,"CLEAR",d->clear);
    line(fb,2324,"MAP READY",d->ready);
    fill(fb,SIDE,2520,WIDTH-2*SIDE,4,MUTED);
    label(fb,SIDE,2650,10,c,"READ ONLY / FDT");
    label(fb,SIDE,2820,10,WHITE,"RESET AFTER 30 S");
}

void coral_main(const void *tree)
{
    uint64_t start;
    uintptr_t image = (uintptr_t)image_start, end = (uintptr_t)image_end;
    if ((uintptr_t)tree!=0x84500000 || image<0x80000000 || image>0x80500000 ||
        (image&4095) || end<=image || end>=(uintptr_t)tree || end-image>IMAGE_MAX ||
        READ(cntfrq_el0)!=FREQ || (READ(mpidr_el1) & 0xff00ffffffULL)) return;
    struct report r;
    if (!inspect(tree,FDT_MAX,&r)) return;
    reset_on_fault();
    struct details d = {0};
    const struct bank_plan *p=&r.ram;
    if (p->low_end>0x80000000 && p->low_end<=CORAL_HI_END)
        d.low=(p->low_end-CORAL_LO)>>20;
    d.high_start=p->high_start>>20;
    if (p->high_end>=p->high_start && p->high_end<=CORAL_HI_END)
        d.high=(p->high_end-p->high_start)>>20;
    d.total=d.low+d.high;
    d.fixed=r.fixed;
    d.count=r.dynamic;
    d.pools=p->pools>>20;
    d.mask=p->mask;
    d.clear=p->clear;
    d.ready=p->ready;
    display((volatile uint32_t *)r.framebuffer,&d);
    evidence = d;
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done = 1;
    start=counter();
    while (counter()-start < 30*FREQ) __asm__ volatile("yield");
    probe_reset();
}
