// SPDX-License-Identifier: MIT
// Sample the clock controller, TLMM and RPMh metadata. Never access the
// serial engine with its clocks off. No SPI, pin or power writes in this probe.
#include "pixels.h"
#include "../drivers/coral_report.h"
#include "../drivers/coral_vrm.h"

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
#define GCC 0x100000u
#define RSC 0x18220000u
#define SOUTH 0x03d00000u
#define LOCATOR 0xc3f000cu
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);

struct sample {
    uint32_t board, vote, gates, dfs, config, spi, control;
    uint32_t rsc, slots, idle, db, size, digital, analog, result, done;
};
volatile struct sample evidence;
_Static_assert(sizeof(struct sample)==64,"QEMU observation ABI");

static uint32_t read32(uintptr_t base, unsigned off)
{
    uint32_t v = *(const volatile uint32_t *)(base + off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}

// Bits 0..3 function, 4 input level, 5 output latch, 6 output enable.
static uint32_t pin(unsigned n)
{
    uint32_t cfg = read32(SOUTH, n*4096), io = read32(SOUTH, n*4096+4);
    return coral_pin_sample(cfg,io);
}

static uint32_t branch(unsigned off)
{
    uint32_t v = read32(GCC, off);
    return ((v>>31)<<7) | (v & 3);
}

static void survey(struct sample *s)
{
    s->vote = read32(GCC,0x5200c) & 0x43c0;
    s->gates = branch(0x17004)<<16 | branch(0x17008)<<8 | branch(0x17604);
    s->dfs = read32(GCC,0x1761c);
    s->config = read32(GCC,(s->dfs & 1) ? 0x17624 : 0x1760c);
    s->spi = pin(51)<<24 | pin(52)<<16 | pin(53)<<8 | pin(54);
    s->control = pin(122)<<24 | pin(126)<<16 | pin(127)<<8 | pin(128);
    s->rsc = read32(RSC,0);
    s->slots = read32(RSC,0xc);
    unsigned major = (s->rsc>>16)&255, slots = (s->slots>>12)&63;
    if ((major==1 || major==2) && slots>=8 && (s->slots>>27)>=3)
        s->idle = read32(RSC,0xd18);
    s->db = read32(LOCATOR,0);
    s->size = read32(LOCATOR,4);
    if (!coral_db_range(s->db,s->size)) {
        s->result = CORAL_DB_LOCATION;
        return;
    }
    struct coral_rails rails;
    s->result = coral_lookup(s->db,s->size,read32,&rails);
    s->digital = rails.digital;
    s->analog = rails.analog;
}

static void field(volatile uint32_t *fb, unsigned row, const char *key, uint32_t v)
{
    char s[9];
    for (unsigned i=0; i<8; i++) {
        s[7-i] = "0123456789ABCDEF"[v&15];
        v >>= 4;
    }
    s[8]=0;
    unsigned y = 712 + 146*row;
    label(fb,SIDE,y,10,MUTED,key);
    label(fb,WIDTH-SIDE-8*6*12,y,12,WHITE,s);
}

static void draw(volatile uint32_t *fb, const struct sample *s)
{
    uint32_t c = s->board && !s->result && s->idle ? MINT : AMBER;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    fill(fb,0,0,WIDTH,26,c);
    fill(fb,0,HEIGHT-26,WIDTH,26,c);
    label(fb,SIDE,122,11,c,"HAKIOS / CORAL");
    label(fb,SIDE,268,23,WHITE,"TOUCH");
    fill(fb,SIDE,530,WIDTH-2*SIDE,116,c);
    label(fb,SIDE+36,550,11,DARK,s->board ? "HARDWARE MAP" : "TREE MISMATCH");
    field(fb,0,"CLOCK VOTE",s->vote);
    field(fb,1,"BRANCHES",s->gates);
    field(fb,2,"DFS",s->dfs);
    field(fb,3,"SOURCE",s->config);
    field(fb,4,"SPI PINS",s->spi);
    field(fb,5,"CONTROL",s->control);
    field(fb,6,"RSC ID",s->rsc);
    field(fb,7,"SLOTS",s->slots);
    field(fb,8,"IDLE",s->idle);
    field(fb,9,"DB BASE",s->db);
    field(fb,10,"DB BYTES",s->size);
    field(fb,11,"L14",s->digital);
    field(fb,12,"L17",s->analog);
    field(fb,13,"DB CHECK",s->result);
    label(fb,SIDE,2840,10,c,"READ ONLY / 30 S");
}

void coral_main(const void *tree)
{
    uintptr_t image = (uintptr_t)image_start, end = (uintptr_t)image_end;
    if ((uintptr_t)tree!=0x84500000 || image<0x80000000 || image>0x80500000 ||
        (image&4095) || end<=image || end>=(uintptr_t)tree || end-image>IMAGE_MAX ||
        READ(cntfrq_el0)!=FREQ || (READ(mpidr_el1) & 0xff00ffffffULL)) return;
    struct report r;
    if (!inspect(tree,FDT_MAX,&r)) return;
    reset_on_fault();
    struct sample s = { .board = r.touch && r.buttons && r.timer };
    if (s.board) survey(&s);
    draw((volatile uint32_t *)r.framebuffer,&s);
    evidence = s;
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done = 1;
    uint64_t start=READ(cntvct_el0);
    while (READ(cntvct_el0)-start < 30*FREQ) __asm__ volatile("yield");
    probe_reset();
}
