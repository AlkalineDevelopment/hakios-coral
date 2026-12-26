// SPDX-License-Identifier: MIT
// Measure the live board description without sampling peripheral registers.
#include "pixels.h"

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);

struct details {
    uint32_t available, banks, fixed, pools, timer, cpus, keys, touch, lse, ms, done;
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
    bool good = d->available >= 1024 && d->timer && d->cpus && d->keys && d->touch;
    uint32_t c = good ? MINT : AMBER;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    fill(fb,0,0,WIDTH,26,c);
    fill(fb,0,HEIGHT-26,WIDTH,26,c);
    label(fb,SIDE,150,12,c,"HAKIOS / CORAL");
    label(fb,SIDE,325,22,WHITE,"BOARD MAP");
    fill(fb,SIDE,580,WIDTH-2*SIDE,152,c);
    label(fb,SIDE+44,613,12,DARK,good ? "FDT MATCH" : "CHECK FDT");
    line(fb,866,"SPAN MIB",d->available);
    line(fb,1028,"BANKS",d->banks);
    line(fb,1190,"FIXED",d->fixed);
    line(fb,1352,"POOLS",d->pools);
    line(fb,1514,"TIMER IRQ",d->timer);
    line(fb,1676,"CPU MAP",d->cpus);
    line(fb,1838,"KEY MAP",d->keys);
    line(fb,2000,"ST FTS MAP",d->touch);
    line(fb,2162,"LSE FIELD",d->lse);
    line(fb,2324,"SCAN MS",d->ms);
    fill(fb,SIDE,2520,WIDTH-2*SIDE,4,MUTED);
    label(fb,SIDE,2650,10,c,"FROM 0X100000000");
    label(fb,SIDE,2820,10,WHITE,"RESET AFTER 30 S");
}

void coral_main(const void *tree)
{
    uint64_t start = counter();
    uintptr_t image = (uintptr_t)image_start, end = (uintptr_t)image_end;
    if ((uintptr_t)tree!=0x84500000 || image<0x80000000 || image>0x80500000 ||
        (image&4095) || end<=image || end>=(uintptr_t)tree || end-image>IMAGE_MAX ||
        READ(cntfrq_el0)!=FREQ || (READ(mpidr_el1) & 0xff00ffffffULL)) return;
    struct report r;
    if (!inspect(tree,FDT_MAX,&r)) return;
    reset_on_fault();
    struct details d = {0};
    d.available = (r.available >> 20) <= UINT32_MAX ? (uint32_t)(r.available>>20) : 0;
    d.banks = r.banks;
    d.fixed = r.fixed;
    d.pools = r.dynamic;
    d.timer = kernel_timer(tree) ? 16 + CORAL_VTIMER_PPI : 0;
    d.cpus = cpu_nodes(tree) ? 8 : 0;
    d.keys = button_nodes(tree) ? 3 : 0;
    d.touch = touch_nodes(tree);
    d.lse = (READ(id_aa64isar0_el1) >> 20) & 15;
    d.ms = (uint32_t)((counter()-start)/(FREQ/1000));
    display((volatile uint32_t *)r.framebuffer,&d);
    evidence = d;
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done = 1;
    start=counter();
    while (counter()-start < 30*FREQ) __asm__ volatile("yield");
    probe_reset();
}
