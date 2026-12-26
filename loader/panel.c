// SPDX-License-Identifier: MIT
// Sample the primary TE input. Never configure the pin, interrupt, DSI or panel.
#include "pixels.h"

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
#define SAMPLES 48
#define TE_GPIO UINT64_C(0x03908000)
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);

struct details {
    uint32_t modes, mux, output, edges, median, shortest, longest, in_band, hz, stable, done;
};
volatile struct details evidence;

static uint64_t counter(void)
{
    __asm__ volatile("isb" ::: "memory");
    return READ(cntvct_el0);
}

static uint32_t input(unsigned offset)
{
    uint32_t result=*(volatile const uint32_t *)(TE_GPIO+offset);
    __asm__ volatile("dmb oshld" ::: "memory");
    return result;
}

static uint32_t classify(uint32_t microseconds)
{
    if (microseconds>=10550 && microseconds<=11670) return 90;
    if (microseconds>=15830 && microseconds<=17500) return 60;
    return 0;
}

static void measure(struct details *d)
{
    d->modes=2;
    uint32_t cfg=input(0);
    d->mux=(cfg>>2)&15;
    d->output=(cfg>>9)&1;
    if (d->mux!=1 || d->output) return;

    uint32_t periods[SAMPLES];
    uint32_t before=input(4)&1;
    uint64_t start=counter(), last=0;
    while (d->edges<=SAMPLES && counter()-start<FREQ*5/4) {
        uint32_t level=input(4)&1;
        if (level && !before) {
            uint64_t now=counter();
            if (d->edges) {
                uint32_t us=(uint32_t)(((now-last)*1000000+FREQ/2)/FREQ);
                unsigned j=d->edges-1;
                while (j && periods[j-1]>us) {
                    periods[j]=periods[j-1];
                    --j;
                }
                periods[j]=us;
            }
            last=now;
            d->edges++;
        }
        before=level;
    }
    if (d->edges<2) return;
    unsigned n=d->edges-1;
    d->shortest=periods[0];
    d->longest=periods[n-1];
    d->median=periods[n/2];
    d->hz=classify(d->median);
    if (d->hz) {
        for (unsigned i=0; i<n; i++) d->in_band+=classify(periods[i])==d->hz;
        d->stable=n==SAMPLES && d->in_band>=46;
    }
}

static void line(volatile uint32_t *fb, unsigned y, const char *name, uint32_t v)
{
    char text[11];
    unsigned i=10;
    text[i]=0;
    do { text[--i]='0'+v%10; v/=10; } while (v);
    label(fb,SIDE,y,12,MUTED,name);
    label(fb,WIDTH-SIDE-78*(10-i),y,13,WHITE,text+i);
}

static void display(volatile uint32_t *fb, const struct details *d)
{
    uint32_t c=d->stable ? MINT : AMBER;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    fill(fb,0,0,WIDTH,26,c);
    fill(fb,0,HEIGHT-26,WIDTH,26,c);
    label(fb,SIDE,150,12,c,"HAKIOS / CORAL");
    label(fb,SIDE,325,23,WHITE,"PANEL TE");
    fill(fb,SIDE,580,WIDTH-2*SIDE,152,c);
    const char *status=!d->modes ? "CHECK FDT" :
        d->mux!=1 || d->output ? "CHECK MUX" :
        d->edges<2 ? "NO SIGNAL" :
        !d->stable ? "UNCONFIRMED" :
        d->hz==90 ? "90 HZ SIGNAL" : "60 HZ SIGNAL";
    label(fb,SIDE+44,613,12,DARK,status);
    line(fb,866,"DSC MODES",d->modes);
    line(fb,1028,"GPIO8 MUX",d->mux);
    line(fb,1190,"OUTPUT",d->output);
    line(fb,1352,"RISING",d->edges);
    line(fb,1514,"MEDIAN US",d->median);
    line(fb,1676,"MIN US",d->shortest);
    line(fb,1838,"MAX US",d->longest);
    line(fb,2000,"IN BAND",d->in_band);
    line(fb,2162,"STABLE",d->stable);
    line(fb,2324,"SIGNAL HZ",d->stable ? d->hz : 0);
    fill(fb,SIDE,2520,WIDTH-2*SIDE,4,MUTED);
    label(fb,SIDE,2650,10,c,"READ ONLY / TE");
    label(fb,SIDE,2820,10,WHITE,"RESET AFTER 30 S");
}

void coral_main(const void *tree)
{
    uintptr_t image=(uintptr_t)image_start, end=(uintptr_t)image_end;
    if ((uintptr_t)tree!=0x84500000 || image<0x80000000 || image>0x80500000 ||
        (image&4095) || end<=image || end>=(uintptr_t)tree || end-image>IMAGE_MAX ||
        READ(cntfrq_el0)!=FREQ || (READ(mpidr_el1)&0xff00ffffffULL)) return;
    struct report r;
    if (!inspect(tree,FDT_MAX,&r)) return;
    reset_on_fault();
    struct details d={0};
    if (r.panel) measure(&d);
    display((volatile uint32_t *)r.framebuffer,&d);
    evidence=d;
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done=1;
    uint64_t start=counter();
    while (counter()-start<30*FREQ) __asm__ volatile("yield");
    probe_reset();
}
