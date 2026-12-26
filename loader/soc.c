// SPDX-License-Identifier: MIT
// Measure copies with the MMU and D-cache off, then query CPU affinity.
// No storage or peripheral register access. The buffers are in this Image.
#include "pixels.h"
#include "affinity.h"
#include <string.h>

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);

static uint8_t source[262144] __attribute__((aligned(64)));
static uint8_t scratch[sizeof(source)] __attribute__((aligned(64)));

struct details {
    struct affinity cpu;
    uint32_t tree_ms, bytes_us, word_us, fill_us, errors, done;
};
volatile struct details evidence;

static uint64_t ticks(void)
{
    __asm__ volatile("dsb sy; isb" ::: "memory");
    return READ(cntvct_el0);
}

static uint32_t elapsed_us(uint64_t before)
{
    return (uint32_t)((ticks()-before)*1000000/FREQ);
}

static void benchmark(struct details *d)
{
    // Four passes over 256 KiB per variant. Keep the reference byte-wise.
    for (unsigned i=0; i<sizeof(source); ++i) source[i]=(uint8_t)(37*i+11);
    uint64_t start=ticks();
    volatile uint8_t *out=scratch;
    const volatile uint8_t *in=source;
    for (unsigned j=0; j<4; ++j)
        for (unsigned i=0; i<sizeof(source); ++i) out[i]=in[i];
    d->bytes_us=elapsed_us(start);
    if (memcmp(source,scratch,sizeof(source))) d->errors|=1;
    start=ticks();
    for (unsigned j=0; j<4; ++j) memset(scratch,0xa5,sizeof(scratch));
    d->fill_us=elapsed_us(start);
    for (unsigned i=0; i<sizeof(scratch); ++i)
        if (out[i]!=0xa5) d->errors|=2;
    start=ticks();
    for (unsigned j=0; j<4; ++j) memcpy(scratch,source,sizeof(source));
    d->word_us=elapsed_us(start);
    if (memcmp(source,scratch,sizeof(source))) d->errors|=4;
}

static void line(volatile uint32_t *fb, unsigned y, const char *name, uint32_t v)
{
    char text[11];
    unsigned i=10;
    text[i]=0;
    do { text[--i]='0'+v%10; v/=10; } while (v);
    label(fb,SIDE,y,12,MUTED,name);
    label(fb,WIDTH-SIDE-72*(10-i),y,12,WHITE,text+i);
}

static void display(volatile uint32_t *fb, struct details *d, bool ok)
{
    uint32_t c=ok ? MINT : AMBER;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    fill(fb,0,0,WIDTH,26,c);
    fill(fb,0,HEIGHT-26,WIDTH,26,c);
    label(fb,SIDE,138,12,c,"HAKIOS / CORAL");
    label(fb,SIDE,325,24,WHITE,"CPU MAP");
    fill(fb,SIDE,606,WIDTH-2*SIDE,152,c);
    label(fb,SIDE+44,639,12,DARK,ok ? "7 CORES OFF" : "CHECK MAP");
    line(fb,894,"PSCI",d->cpu.version);
    line(fb,1046,"ON MASK",d->cpu.on);
    line(fb,1198,"OFF MASK",d->cpu.off);
    line(fb,1350,"PENDING",d->cpu.pending);
    line(fb,1502,"UNKNOWN",d->cpu.missing);
    fill(fb,SIDE,1680,WIDTH-2*SIDE,4,MUTED);
    label(fb,SIDE,1770,11,c,"1 MIB / USEC");
    line(fb,1930,"BYTE",d->bytes_us);
    line(fb,2082,"WIDE",d->word_us);
    line(fb,2234,"FILL",d->fill_us);
    line(fb,2386,"ERRORS",d->errors);
    line(fb,2538,"FDT MS",d->tree_ms);
    label(fb,SIDE,2820,11,c,"RESET AFTER 30 S");
}

void coral_main(const void *tree)
{
    uint64_t start=ticks();
    uintptr_t image=(uintptr_t)image_start, end=(uintptr_t)image_end;
    if ((uintptr_t)tree!=0x84500000 || image<0x80000000 || image>0x80500000 ||
        (image&4095) || end<=image || end>=(uintptr_t)tree || end-image>IMAGE_MAX ||
        READ(cntfrq_el0)!=FREQ || (READ(mpidr_el1)&0xff00ffffffULL)) return;
    struct report r;
    if (!inspect(tree,FDT_MAX,&r)) return;
    reset_on_fault();
    struct details d={0};
    d.tree_ms=elapsed_us(start)/1000;
    bool ok=r.cpus && r.timer && r.arena_free && affinity_map(&d.cpu,8);
    benchmark(&d);
    display((volatile uint32_t *)r.framebuffer,&d,ok && !d.errors);
    evidence=d;
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done=1;
    start=ticks();
    while (ticks()-start<30*FREQ) __asm__ volatile("yield");
    probe_reset();
}
