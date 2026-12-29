// SPDX-License-Identifier: MIT
// Read the graphics power state ABL left behind. No register writes, no
// firmware and no TrustZone calls. A stopped block is reported, never started.
#include "pixels.h"
#include "gpu.h"

#define READ(reg) ({ uint64_t v_; __asm__ volatile("mrs %0," #reg : "=r"(v_)); v_; })
#define FREQ UINT64_C(19200000)
#define LOCATOR 0xc3f000cu
extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
extern void reset_on_fault(void);
extern _Noreturn void probe_reset(void);

struct sample {
    uint32_t failed, pool, branches, switches, cx, cx_hw, gx, clock;
    uint32_t fuse, rails, levels, gmu, idr0, idr1, reached, done;
};
volatile struct sample evidence;
_Static_assert(sizeof(struct sample)==64,"QEMU observation ABI");

static uint32_t read32(uintptr_t base, unsigned off)
{
    uint32_t v = *(const volatile uint32_t *)(base + off);
    __asm__ volatile("dmb oshld" ::: "memory");
    return v;
}

// Bit 7 off, bits 1 and 0 hardware control and enable, as in the touch survey.
static uint32_t branch(uint32_t v)
{
    return ((v>>31)<<7) | (v & 3);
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

// Painted and drained before each group of reads. If the bus never
// answers, the banner names the block that was being read.
static void banner(volatile uint32_t *fb, uint32_t color, const char *text)
{
    fill(fb,SIDE,530,WIDTH-2*SIDE,116,color);
    label(fb,SIDE+36,550,11,DARK,text);
    __asm__ volatile("dsb sy" ::: "memory");
}

static void survey(volatile uint32_t *fb, struct sample *s)
{
    struct coral_gpu_state g = {0};
    banner(fb,AMBER,"READING GCC");
    coral_gpu_read_gcc(&g,read32);
    s->branches = branch(g.ahb)<<24 | branch(g.memnoc)<<16 | branch(g.snoc)<<8 | branch(g.axi);
    field(fb,2,"GCC BRANCHES",s->branches);
    if (coral_gpu_cc_ready(&g)) {
        banner(fb,AMBER,"READING GPUCC");
        coral_gpu_read_cc(&g,read32);
        s->switches = branch(g.cc_ahb)<<24 | branch(g.cc_cxo)<<16 | branch(g.cc_gmu)<<8 | branch(g.cc_gx);
        s->cx = g.cx;
        s->cx_hw = g.cx_hw;
        s->gx = g.gx;
        // Bit 31 root off, bits 10..8 source, bits 4..0 divider.
        s->clock = (g.root&0x80000003u) | (g.source&0x71fu)<<8;
    }
    field(fb,3,"CC BRANCHES",s->switches);
    field(fb,4,"CX SWITCH",s->cx);
    field(fb,5,"CX CONTROL",s->cx_hw);
    field(fb,6,"GX SWITCH",s->gx);
    field(fb,7,"GMU CLOCK",s->clock);
    banner(fb,AMBER,"READING CMD DB");
    uint32_t db = read32(LOCATOR,0), bytes = read32(LOCATOR,4);
    struct coral_gpu_levels rail[CORAL_GPU_RAILS] = {{0}};
    unsigned error = coral_db_range(db,bytes) ? 0 : CORAL_DB_LOCATION;
    for (unsigned i=0; i<CORAL_GPU_RAILS && !error; i++)
        error = coral_gpu_rail(db,bytes,read32,(enum coral_gpu_rail)i,&rail[i]);
    // Three 0x300n0 addresses, one byte each. The low byte is the first error.
    s->rails = (rail[0].address&255)<<24 | (rail[1].address&255)<<16 |
               (rail[2].address&255)<<8 | error;
    s->levels = rail[0].count<<16 | rail[1].count<<8 | rail[2].count;
    banner(fb,AMBER,"READING FUSE");
    coral_gpu_read_fuse(&g,read32);
    s->fuse = g.fuse;
    if (!error && !coral_gpu_rails_short(rail,coral_gpu_bin(g.fuse))) s->levels |= 0x01000000;
    field(fb,8,"SPEED FUSE",s->fuse);
    field(fb,9,"RAILS",s->rails);
    field(fb,10,"CORNERS",s->levels);
    if (coral_gpu_gmu_ready(&g)) {
        banner(fb,AMBER,"READING GMU");
        coral_gpu_read_gmu(&g,read32);
        s->gmu = (g.init&0xffff)<<16 | (g.power&0xff)<<8 | (g.reset&0xff);
    }
    if (coral_gpu_smmu_ready(&g)) {
        banner(fb,AMBER,"READING SMMU");
        coral_gpu_read_smmu(&g,read32);
        s->idr0 = g.idr0;
        s->idr1 = g.idr1;
    }
    field(fb,11,"GMU",s->gmu);
    field(fb,12,"SMMU ID",s->idr0);
    s->reached = g.reached;
    field(fb,13,"READ MASK",s->reached);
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
    struct gpu_nodes nodes;
    gpu_nodes(tree,&r,&nodes);
    struct sample s = { .failed=nodes.failed, .pool=nodes.pool_mib };
    // Every register block, but not the pool, must match before the first read.
    bool board = !(nodes.failed&~(uint32_t)GPU_POOL) && r.timer && coral_tsens_allowed(&r,READ(midr_el1));
    volatile uint32_t *fb = (volatile uint32_t *)r.framebuffer;
    uint32_t c = board ? MINT : AMBER;
    fill(fb,0,0,WIDTH,HEIGHT,DARK);
    label(fb,SIDE,122,11,c,"HAKIOS / CORAL");
    label(fb,SIDE,268,23,WHITE,"GPU");
    field(fb,0,"TREE CHECK",s.failed);
    field(fb,1,"POOL MIB HEX",s.pool);
    if (board) survey(fb,&s);
    banner(fb,c,!board ? "TREE MISMATCH" : s.reached&CORAL_GPU_READ_GMU ? "GMU CLOCKED" : "GMU OFF / SAFE");
    fill(fb,0,0,WIDTH,26,c);
    fill(fb,0,HEIGHT-26,WIDTH,26,c);
    label(fb,SIDE,2840,10,c,"READ ONLY / 60 S");
    evidence = s;
    __asm__ volatile("dsb sy" ::: "memory");
    evidence.done = 1;
    uint64_t start=READ(cntvct_el0);
    while (READ(cntvct_el0)-start < 60*FREQ) __asm__ volatile("yield");
    probe_reset();
}
