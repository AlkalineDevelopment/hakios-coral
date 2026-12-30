// SPDX-License-Identifier: APSL-2.0
// Adreno 640 bring-up, ring and recovery. Adapted 2026-12-28 from Project
// Relish's sweet_gpu.c and ios-flame's gpuprobe.c and sweet_a6xx.c, with the
// submission format of HakiOS adreno.c. See NOTICE.md and docs/gpu-port.md.
// Every access goes through coral_gpu_io, so tests/gpu_core.c runs this code
// against a model of the GMU, SMMU and command processor.
#pragma once
#include <string.h>
#include "coral_gpu.h"
#include "coral_gpu_space.h"
#include "coral_gpu_view.h"

struct coral_gpu_io {
    uint32_t (*read)(uint32_t address);
    void (*write)(uint32_t address,uint32_t value);     // Complete before the next access
    void (*pause)(unsigned us);
    void (*step)(unsigned step);                        // Shown before anything it names
    int (*secure)(uint32_t call,uint32_t arguments,uint64_t a,uint64_t b,uint64_t c,uint64_t *answer);
};

// Built from this phone's own files by tools/gpu_firmware.py.
struct coral_gpu_image {
    const uint32_t *gmu,*sqe,*zap_meta,*zap;
    unsigned gmu_bytes,sqe_bytes,zap_meta_bytes,zap_bytes;
};

// The private 4 MiB. The first and last pages only prove that the CPU and
// the GPU reach both ends. The metadata has a mapping of its own.
enum {
    PRIV_FIRST=0, PRIV_GMU_TABLES=0x8000, PRIV_ICACHE=0x10000, PRIV_DCACHE=0x50000,
    PRIV_DUMMY=0x90000, PRIV_LOG=0x91000, PRIV_HFI=0x95000,
    PRIV_ROOT=0x100000, PRIV_LEVEL2=0x101000, PRIV_LEVEL3=0x104000,
    PRIV_SQE=0x110000, PRIV_RING=0x120000, PRIV_SCRATCH=0x130000, PRIV_TEST=0x140000,
    PRIV_LAST=0x3ef000, PRIV_META=0x3f0000, PRIV_BYTES=0x400000,
    PRIV_META_BYTES=PRIV_BYTES-PRIV_META,
    CACHE_WINDOW=0x3c000, LOG_BYTES=0x4000, SQE_ROOM=0x10000,
};
_Static_assert(PRIV_META==0xbcbf0000-0xbc800000,"zap metadata place");
// GMU addresses. The two cache windows are fixed by the firmware.
enum { GMU_VA_ICACHE=0x4000, GMU_VA_DCACHE=0x44000, GMU_VA_DUMMY=0x60000000,
       GMU_VA_LOG=0x60001000, GMU_VA_HFI=0x60005000 };
// GPU addresses of the driver's own blocks, all in one 2 MiB table.
enum { GPU_VA_RING=0x01000000, GPU_VA_SCRATCH=0x01010000, GPU_VA_TEST=0x01020000,
       GPU_VA_FIRST=0x01030000, GPU_VA_LAST=0x01031000, GPU_VA_SQE=0x01100000 };
enum { RING_WORDS=8192, FENCE_AT=0x40, TIMES_AT=0x400, TIMES=64, TEST_WORD_AT=0x80 };

#define GPU_REG(n)  (0x02c00000u+4u*(n))
#define GMU_REG(n)  (CORAL_GPU_GMU+4u*(n))
#define RSC_REG(n)  (CORAL_GPU_GMU+0x23000u+4u*(n))
#define PDC_REG(n)  (0x0b290000u+4u*(n))
#define PDC_SEQ(n)  (0x0b490000u+4u*(n))
#define CC_REG(n)   (CORAL_GPU_CC+(n))
#define GCC_REG(n)  (CORAL_GPU_GCC+(n))
#define SMR_REG(n)  (CORAL_GPU_SMMU+0x800u+4u*(n))
#define S2CR_REG(n) (CORAL_GPU_SMMU+0xc00u+4u*(n))
#define BANK_REG(n) (CORAL_GPU_SMMU+0x8000u+0x1000u*(n))
enum {
    GMU_ICACHE_ON=0x4c00, GMU_DCACHE_ON=0x4c01, GMU_BUS=0x4c0f,
    GMU_RESET=0x5000, GMU_BOOT=0x5001, GMU_RESULT=0x501c, GMU_CORE_CFG=0x502d,
    GMU_FRAME=0x50c0, GMU_KEEP=0x50c3, GMU_SWITCH=0x50d0, GMU_RPMH=0x50e8,
    GMU_LOG=0x5100, GMU_LOG_AT=0x5101, GMU_HFI_STATUS=0x5180, GMU_CHIP=0x5182,
    GMU_QUEUES=0x5184, GMU_QUEUE_AT=0x5185, GMU_HFI_INIT=0x5186,
    GMU_ACK=0x5191, GMU_INFO=0x5192, GMU_RING=0x5194, GMU_RETAIN=0x51cc,
    GMU_RSC_ASK=0x9307, GMU_RSC_ACK=0x9308, GMU_FENCE=0x9310, GMU_FENCE_RANGE=0x9311,
    GMU_DROPPED=0x9313, GMU_DROPPED_CLEAR=0x9314, GMU_ITCM=0x0c00, GMU_DTCM=0x1c00,
};
enum {
    RBBM_CORE_HALT=0x16, RBBM_CORE_HALTED=0x17, RBBM_CLEAR=0x37, RBBM_MASK=0x38, RBBM_RESET=0x43,
    RBBM_INT=0x201, RBBM_STATUS=0x210, CP_RING=0x800, CP_RING_CFG=0x802, CP_READ=0x806,
    CP_WRITE=0x807, CP_SQE=0x808, CP_FAULT=0x821, CP_INT=0x823, CP_PROTECT=0x824,
    CP_SQE_AT=0x830, CP_IB1=0x928, CP_IB1_LEFT=0x92a, CP_IB2=0x92b, CP_IB2_LEFT=0x92d,
    CP_CLOCK=0x980, GBIF_SLICE=0x3c02, GBIF_HALT=0x3c45, GBIF_HALTED=0x3c46, CP_SCRATCH2=0x885,
};
enum { BANK_CTL=0, BANK_TCR2=0x10, BANK_TTBR0=0x20, BANK_TTBR1=0x28, BANK_TCR=0x30, BANK_ID=0x34,
       BANK_MAIR0=0x38, BANK_MAIR1=0x3c, BANK_FSR=0x58, BANK_FAR=0x60, BANK_SYNDROME=0x68,
       BANK_FORGET=0x618, BANK_SYNC=0x7f0, BANK_BUSY=0x7f4 };
enum { GMU_BANK=0, GPU_BANK=1, GPU_STREAM=2, FSR_FAULTS=0x1fe, STREAM_FAULTS=2<<16 };
// Three masked matches. The device tree gives GMU 4 and 5 and GPU 0.
static const struct { uint32_t match,bank; } coral_streams[]={
    {0x84000005,GMU_BANK}, {0x84000004,GMU_BANK}, {0x84010000,GPU_BANK},
};

// Both speed bins have these rows. 675 MHz needs data the port lacks.
enum { CORAL_GPU_ROWS=6, CORAL_GPU_TOP=CORAL_GPU_ROWS-1 };
static const struct { uint32_t khz,corner; } coral_gpu_row[CORAL_GPU_ROWS]={
    {0,0},{257000,64},{345000,128},{427000,192},{499200,224},{585000,256}
};

struct coral_gpu {
    const struct coral_gpu_io *io;
    const struct coral_gpu_image *image;
    volatile uint8_t *mem;          // Private range, Normal non-cacheable
    volatile uint32_t *meta,*zap;   // Device memory, never speculated into
    uint64_t physical,tables;       // Of the private range and the client tables
    uintptr_t database;
    uint32_t database_bytes;
    coral_db_read database_read;
    struct coral_gpu_state state;
    struct coral_gpu_levels rail[CORAL_GPU_RAILS];
    unsigned step,failed,level;
    uint32_t detail,sequence,at,fence,timed,resets;
    uint32_t ran,ran_by[7];
    void (*note)(uint32_t fence,uint64_t ticks);        // Told of each one's time (gpu_times)
    uint64_t ticks,busy;
    bool cx,streams,gmu,gx,core,zapped;
    bool kept,walks_kept;           // Its slices of the system cache are on
};

static inline uint32_t gpu_read(const struct coral_gpu *g,uint32_t reg) { return g->io->read(reg); }
static inline void gpu_write(const struct coral_gpu *g,uint32_t reg,uint32_t v) { g->io->write(reg,v); }
static inline volatile uint32_t *gpu_words(const struct coral_gpu *g,uint32_t at)
{
    return (volatile uint32_t *)(g->mem+at);
}
static inline void gpu_write64(const struct coral_gpu *g,uint32_t reg,uint64_t v)
{
    gpu_write(g,reg,(uint32_t)v);
    gpu_write(g,reg+4,(uint32_t)(v>>32));
}

static inline bool gpu_wait(const struct coral_gpu *g,uint32_t reg,uint32_t mask,uint32_t want,unsigned us)
{
    // Short looks first, then sleeps. The last look follows the last pause.
    for (unsigned spent=0;;) {
        if ((gpu_read(g,reg)&mask)==want) return true;
        if (spent>=us) return false;
        unsigned nap=spent<200 ? 10 : 1000;
        g->io->pause(nap);
        spent+=nap;
    }
}

static inline bool gpu_begin(struct coral_gpu *g,unsigned step)
{
    g->step=step;
    g->io->step(step);
    return true;
}
static inline bool gpu_fail(struct coral_gpu *g,uint32_t detail)
{
    if (!g->failed) { g->failed=g->step; g->detail=detail; }
    return false;
}

// A branch that software may turn on. False if it does not report running.
static inline bool gpu_branch(const struct coral_gpu *g,uint32_t reg)
{
    gpu_write(g,reg,gpu_read(g,reg)|1);
    return gpu_wait(g,reg,0x80000000,0,10000);
}

static inline uint32_t gpu_state_read(const struct coral_gpu *g,uintptr_t base,unsigned off)
{
    return gpu_read(g,(uint32_t)base+off);
}

// ---- memory --------------------------------------------------------------

// Every 64-bit word of both 2 MiB blocks holds its own address, then the
// inverse. Zero at the end. The metadata page is not part of this mapping.
static inline bool gpu_memory(struct coral_gpu *g,uint32_t bytes)
{
    volatile uint64_t *p=(volatile uint64_t *)g->mem;
    for (unsigned pass=0;pass<3;pass++) {
        uint64_t flip=pass==1 ? UINT64_MAX : 0,keep=pass==2 ? 0 : UINT64_MAX;
        for (uint32_t i=0;i<bytes/8;i++) p[i]=((g->physical+8ull*i)^flip)&keep;
        for (uint32_t i=0;i<bytes/8;i++)
            if (p[i]!=(((g->physical+8ull*i)^flip)&keep)) return gpu_fail(g,8*i);
    }
    return true;
}

static inline void gpu_table(const struct coral_gpu *g,uint32_t table,unsigned entry,uint64_t value)
{
    ((volatile uint64_t *)(g->mem+table))[entry&511]=value;
}
static inline void gpu_table_run(const struct coral_gpu *g,uint32_t table,uint32_t va,uint32_t at,
                                 uint32_t bytes,uint64_t flags)
{
    for (uint32_t o=0;o<bytes;o+=4096)
        gpu_table(g,table,(va+o)>>12,(g->physical+at+o)|flags);
}

// ---- power ---------------------------------------------------------------

static inline bool gpu_clocks(struct coral_gpu *g,coral_db_read reg)
{
    gpu_begin(g,CORAL_STEP_CLOCKS);
    memset(&g->state,0,sizeof(g->state));
    coral_gpu_read_gcc(&g->state,reg);
    if (!coral_gpu_cc_ready(&g->state)) {
        // The register bus of the clock controller. GCC itself always runs.
        if (!gpu_branch(g,GCC_REG(0x71004))) return gpu_fail(g,g->state.ahb);
        coral_gpu_read_gcc(&g->state,reg);
    }
    if (!coral_gpu_read_cc(&g->state,reg)) return gpu_fail(g,g->state.ahb);
    // Nobody else may own the graphics side. ABL leaves both switches off.
    if (coral_gpu_powered(g->state.gx)) return gpu_fail(g,g->state.gx);
    coral_gpu_read_fuse(&g->state,reg);
    gpu_begin(g,CORAL_STEP_RAILS);
    for (unsigned i=0;i<CORAL_GPU_RAILS;i++) {
        enum coral_db_result r=coral_gpu_rail(g->database,g->database_bytes,g->database_read,
                                              (enum coral_gpu_rail)i,&g->rail[i]);
        if (r!=CORAL_DB_OK) return gpu_fail(g,(i<<8)|r);
    }
    uint32_t lacks=coral_gpu_rails_short(g->rail,coral_gpu_bin(g->state.fuse));
    return lacks ? gpu_fail(g,lacks) : true;
}

static inline bool gpu_cx(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_CX);
    gpu_write(g,CC_REG(0x106c),gpu_read(g,CC_REG(0x106c))&~1u);
    if (!gpu_wait(g,CC_REG(0x106c),0x80000001,0x80000000,100000))
        return gpu_fail(g,gpu_read(g,CC_REG(0x106c)));
    g->cx=true;
    // The two voted branches need not report. The SMMU needs the third, and
    // it only reports with the CX switch closed.
    gpu_write(g,GCC_REG(0x7100c),gpu_read(g,GCC_REG(0x7100c))|1);
    gpu_write(g,GCC_REG(0x71154),gpu_read(g,GCC_REG(0x71154))|1);
    if (!gpu_branch(g,GCC_REG(0x71018))) return gpu_fail(g,gpu_read(g,GCC_REG(0x71018)));
    gpu_begin(g,CORAL_STEP_GMU_CLOCK);
    // The crystal, as ios-flame runs it with Google's firmware. No PLL vote.
    gpu_write(g,CC_REG(0x1124),(gpu_read(g,CC_REG(0x1124))&~0x71fu)|1);
    gpu_write(g,CC_REG(0x1120),gpu_read(g,CC_REG(0x1120))|1);
    if (!gpu_wait(g,CC_REG(0x1120),1,0,10000)) return gpu_fail(g,gpu_read(g,CC_REG(0x1120)));
    static const uint16_t branch[]={0x1078,0x109c,0x1098};
    for (unsigned i=0;i<3;i++)
        if (!gpu_branch(g,CC_REG(branch[i]))) return gpu_fail(g,gpu_read(g,CC_REG(branch[i])));
    return true;
}

// Look again at everything in front of a block before the first access to it.
// Without its clock it would never answer. The status bit of the memory NoC
// branch is not reliable (HakiOS and Relish both say so), so only the request
// counts there.
static inline bool gpu_gates(struct coral_gpu *g,coral_db_read reg)
{
    struct coral_gpu_state *s=&g->state;
    coral_gpu_read_gcc(s,reg);
    unsigned bad=!coral_gpu_read_cc(s,reg);
    if (!bad) bad=(unsigned)!coral_gpu_powered(s->cx)<<1 | (unsigned)!coral_gpu_runs(s->cc_ahb)<<2 |
        (unsigned)!coral_gpu_runs(s->cc_cxo)<<3 | (unsigned)!coral_gpu_runs(s->cc_gmu)<<4 |
        (unsigned)!coral_gpu_runs(s->snoc)<<5 | (unsigned)!(s->memnoc&1)<<6;
    if (bad) return gpu_fail(g,bad);
    s->reset=gpu_read(g,GMU_REG(GMU_RESET));
    if (s->reset!=1) return gpu_fail(g,0x10000|(s->reset&0xffff));
    gpu_begin(g,CORAL_STEP_SMMU);
    s->scr0=gpu_read(g,CORAL_GPU_SMMU);
    s->idr0=gpu_read(g,CORAL_GPU_SMMU+0x20);
    s->idr1=gpu_read(g,CORAL_GPU_SMMU+0x24);
    s->reached|=CORAL_GPU_READ_GMU|CORAL_GPU_READ_SMMU;
    // 4 KiB pages, eight of them before the banks, and no client of another
    // owner. CLIENTPD set would let every stream past translation.
    unsigned matches=s->idr0&255,banks=s->idr1&255;
    if (matches<3 || matches>128 || banks<2 || (s->idr1&0xf0000000)!=0x20000000 ||
        (s->scr0&0x401)!=0x400)
        return gpu_fail(g,s->idr1);
    for (unsigned i=0;i<matches;i++) {
        uint32_t v=gpu_read(g,SMR_REG(i));
        if (v>>31) return gpu_fail(g,v);
    }
    for (unsigned i=0;i<2;i++) {
        uint32_t v=gpu_read(g,BANK_REG(i)+BANK_CTL);
        if (v&1) return gpu_fail(g,v);
    }
    return true;
}

static inline bool gpu_forget(const struct coral_gpu *g,unsigned bank)
{
    gpu_write(g,BANK_REG(bank)+BANK_FORGET,0);
    gpu_write(g,BANK_REG(bank)+BANK_SYNC,0);
    return gpu_wait(g,BANK_REG(bank)+BANK_BUSY,1,0,10000);
}

// Stage 1 only, AArch64 descriptors, walks of non-cacheable memory. SEP 7
// keeps addresses above 2 GiB in the first table. The bank stays closed
// until its registers read back, and the stream opens last.
static inline bool gpu_bank(struct coral_gpu *g,unsigned bank,uint64_t root,unsigned size)
{
    uint32_t b=BANK_REG(bank),gr1=CORAL_GPU_SMMU+0x1000+4*bank;
    uint32_t control=bank==GPU_BANK ? 0x1127 : 0x1027;  // The GPU goes on after a fault
    uint32_t tcr=size|(2u<<12)|(1u<<23)|(bank==GPU_BANK && g->walks_kept ? 1u<<10 : 0);
    gpu_write(g,b+BANK_CTL,0);
    gpu_write(g,gr1+0x800,1);
    gpu_write(g,gr1,(1u<<16)|(15u<<12)|(3u<<8)|(bank+1));
    gpu_write(g,b+BANK_TCR2,(7u<<15)|(1u<<4)|1);
    gpu_write64(g,b+BANK_TTBR0,root);
    gpu_write64(g,b+BANK_TTBR1,0);
    gpu_write(g,b+BANK_TCR,tcr);
    gpu_write(g,b+BANK_ID,0);
    gpu_write(g,b+BANK_MAIR0,0xf404ff44);
    gpu_write(g,b+BANK_MAIR1,0);
    gpu_write(g,b+BANK_FSR,gpu_read(g,b+BANK_FSR));
    if (!gpu_forget(g,bank)) return gpu_fail(g,0x100+bank);
    if (gpu_read(g,b+BANK_TTBR0)!=(uint32_t)root || (gpu_read(g,b+BANK_TCR)&0x80ffffff)!=tcr)
        return gpu_fail(g,0x200+bank);
    gpu_write(g,b+BANK_CTL,control);
    if ((gpu_read(g,b+BANK_CTL)&0x27)!=0x27) return gpu_fail(g,0x300+bank);
    g->streams=true;
    for (unsigned i=0;i<sizeof(coral_streams)/sizeof(*coral_streams);i++) {
        if (coral_streams[i].bank!=bank) continue;
        gpu_write(g,S2CR_REG(i),bank);
        gpu_write(g,SMR_REG(i),coral_streams[i].match);
        if (gpu_read(g,SMR_REG(i))!=coral_streams[i].match || (gpu_read(g,S2CR_REG(i))&0x300ff)!=bank)
            return gpu_fail(g,0x400+i);
    }
    return true;
}

static inline uint32_t gpu_faults(const struct coral_gpu *g,unsigned bank)
{
    return gpu_read(g,BANK_REG(bank)+BANK_FSR)&FSR_FAULTS;
}

// ---- the system cache --------------------------------------------------------

// 3 MiB before the RAM, in four banks, that every part of the chip goes through. A part
// keeps something there only with a slice of its own. The phone's device tree gives the GPU
// slice 12, and 11 for the walks through its page tables. Their sizes are Linux's for SM8150
// (llcc-qcom.c): 2560 and 512 KiB at most, any of the ways. True if the slice is on.
enum { KEEP=0x09600000, KEEP_BYTES=0x24000, KEEP_SLICE=12, KEEP_WALKS=11 };
static inline bool gpu_keep(const struct coral_gpu *g,unsigned slice,unsigned kib)
{
    const uint32_t control=KEEP+slice*0x1000,state=control+4,ways=KEEP+0x21000+8*slice,size=ways+4;
    const uint32_t want=(kib*1024/4/64)<<16|1u<<4|1u<<3;    // Lines of a bank, priority 1, never more
    if (gpu_read(g,state)&1) return gpu_read(g,size)==want; // On already
    gpu_write(g,size,want);
    gpu_write(g,ways,0xfffu<<16);
    gpu_write(g,control,2|1);
    gpu_write(g,control,2);
    return gpu_wait(g,state,3,1,1000);
}

// ---- GMU -----------------------------------------------------------------

static inline bool gpu_gmu_tables(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GMU_TABLES);
    enum { L1=PRIV_GMU_TABLES,LOW=L1+0x1000,HIGH=L1+0x2000,CODE=L1+0x3000,DATA=L1+0x4000 };
    const uint64_t own=CORAL_PTE_PAGE|CORAL_PTE_USED|CORAL_PTE_SHARED;
    gpu_table(g,L1,0,(g->physical+LOW)|CORAL_PTE_TABLE);
    gpu_table(g,L1,1,(g->physical+HIGH)|CORAL_PTE_TABLE);
    gpu_table(g,LOW,0,(g->physical+CODE)|CORAL_PTE_TABLE);
    gpu_table(g,HIGH,(GMU_VA_DUMMY>>21)&511,(g->physical+DATA)|CORAL_PTE_TABLE);
    // Privileged only. A page user mode may write is never executable there.
    gpu_table_run(g,CODE,GMU_VA_ICACHE,PRIV_ICACHE,CACHE_WINDOW,own);
    gpu_table_run(g,CODE,GMU_VA_DCACHE,PRIV_DCACHE,CACHE_WINDOW,own);
    gpu_table_run(g,DATA,GMU_VA_DUMMY,PRIV_DUMMY,4096,own|CORAL_PTE_USER);
    gpu_table_run(g,DATA,GMU_VA_LOG,PRIV_LOG,LOG_BYTES,own|CORAL_PTE_USER);
    gpu_table_run(g,DATA,GMU_VA_HFI,PRIV_HFI,0x4000,own|CORAL_PTE_USER);
    return gpu_bank(g,GMU_BANK,g->physical+L1,32);
}

static inline bool gpu_gmu_power(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GMU_POWER);
    static const struct { uint16_t reg; uint32_t v; } rsc[]={
        {0x4,1u<<24},{0xb,1},{0xe,0},{0xd,0},{0x10,0},{0xf,0},{0x12,0x80000000},{0x11,0},
        {0x100,0},{0x8,0x4520},{0x9,0x4510},{0xa,0x4514},
        {0x180,0xa7a506a0},{0x181,0xa1e6a6e7},{0x182,0xa2e081e1},{0x183,0xe9a982e2},{0x184,0x20e8a8},
    };
    static const uint32_t sequence[]={0xfebea1e1,0xa5a4a3a2,0x8382a6e0,0xbce3e284,0x2081fc};
    // CX, MX and GFX levels for the way down and the way up.
    static const uint32_t rail[]={0x30010,0x30000,0x30090};
    static const uint8_t level[2][3]={{1,0,0},{2,3,3}};
    static const uint16_t slot[]={0x1572,0x15d6};
    for (unsigned i=0;i<sizeof(rsc)/sizeof(*rsc);i++) gpu_write(g,RSC_REG(rsc[i].reg),rsc[i].v);
    for (unsigned i=0;i<5;i++) gpu_write(g,PDC_SEQ(i),sequence[i]);
    for (unsigned s=0;s<2;s++) {
        gpu_write(g,PDC_REG(slot[s]+1),7);
        gpu_write(g,PDC_REG(slot[s]+2),0);
        gpu_write(g,PDC_REG(slot[s]),0);
        for (unsigned c=0;c<3;c++) {
            gpu_write(g,PDC_REG(slot[s]+3+4*c),0x10108);
            gpu_write(g,PDC_REG(slot[s]+4+4*c),rail[c]);
            gpu_write(g,PDC_REG(slot[s]+5+4*c),level[s][c]);
        }
    }
    gpu_write(g,PDC_REG(0x1148),0);
    gpu_write(g,PDC_REG(0x1140),0x80000001);
    if (gpu_read(g,RSC_REG(0x180))!=0xa7a506a0) return gpu_fail(g,gpu_read(g,RSC_REG(0x180)));

    volatile uint32_t *t=gpu_words(g,PRIV_HFI);
    static const uint32_t head[]={0,6*4+3*12*4,6,12,3,3};
    for (unsigned i=0;i<6;i++) t[i]=head[i];
    for (unsigned q=0;q<3;q++) {
        volatile uint32_t *h=t+6+12*q;
        h[0]=1;
        h[1]=GMU_VA_HFI+0x1000*(q+1);
        h[2]=10u<<8|q;
        h[3]=1024;
        h[6]=h[7]=h[8]=1;
    }
    gpu_write(g,GMU_REG(GMU_RETAIN),1);
    // Google's firmware never acknowledges this. ios-flame boots regardless.
    gpu_write(g,GMU_REG(GMU_RSC_ASK),2);
    (void)gpu_wait(g,GMU_REG(GMU_RSC_ACK),2,2,20000);
    (void)gpu_wait(g,RSC_REG(0x101),UINT32_MAX,0,10000);
    gpu_write(g,GMU_REG(GMU_RSC_ASK),0);
    return true;
}

static inline bool gpu_gmu_load(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GMU_LOAD);
    const uint32_t *p=g->image->gmu;
    unsigned words=g->image->gmu_bytes/4,at=0,blocks=0;
    while (at<words) {
        if (words-at<4) return gpu_fail(g,at);
        uint32_t to=p[at],bytes=p[at+1],n=bytes/4;
        at+=4;
        if (bytes%4 || to%4 || !n || n>words-at) return gpu_fail(g,at);
        if (to<0x4000 && bytes<=0x4000-to) {
            for (unsigned i=0;i<n;i++) gpu_write(g,GMU_REG(GMU_ITCM)+to+4*i,p[at+i]);
        } else if (to>=0x40000 && to<0x44000 && bytes<=0x44000-to) {
            for (unsigned i=0;i<n;i++) gpu_write(g,GMU_REG(GMU_DTCM)+to-0x40000+4*i,p[at+i]);
        } else if (to>=GMU_VA_ICACHE && to<GMU_VA_ICACHE+CACHE_WINDOW && bytes<=GMU_VA_ICACHE+CACHE_WINDOW-to) {
            for (unsigned i=0;i<n;i++) gpu_words(g,PRIV_ICACHE+to-GMU_VA_ICACHE)[i]=p[at+i];
        } else if (to>=GMU_VA_DCACHE && to<GMU_VA_DCACHE+CACHE_WINDOW && bytes<=GMU_VA_DCACHE+CACHE_WINDOW-to) {
            for (unsigned i=0;i<n;i++) gpu_words(g,PRIV_DCACHE+to-GMU_VA_DCACHE)[i]=p[at+i];
        } else return gpu_fail(g,to);
        at+=n;
        ++blocks;
    }
    if (!blocks) return gpu_fail(g,0);
    // Both memories of the core took their first word.
    if (gpu_read(g,GMU_REG(GMU_ITCM))!=g->image->gmu[4]) return gpu_fail(g,gpu_read(g,GMU_REG(GMU_ITCM)));
    return true;
}

static inline bool gpu_gmu_start(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GMU_START);
    static const struct { uint16_t reg; uint32_t v; } setup[]={
        {GMU_RESULT,0},{GMU_BOOT,2},{GMU_QUEUE_AT,GMU_VA_HFI},{GMU_QUEUES,1},
        {GMU_FENCE_RANGE,(1u<<31)|(10u<<18)|0xa0},{GMU_CORE_CFG,0x4052},
        {GMU_CHIP,0x06040100},{GMU_LOG,GMU_VA_LOG|(LOG_BYTES/4096-1)},
        // Stay active. No power collapse between frames.
        {GMU_BUS,1},{GMU_ICACHE_ON,1},{GMU_DCACHE_ON,1},{GMU_FRAME,0x9c40400},
    };
    for (unsigned i=0;i<sizeof(setup)/sizeof(*setup);i++) gpu_write(g,GMU_REG(setup[i].reg),setup[i].v);
    for (unsigned i=0;i<4;i++) gpu_write(g,GPU_REG(0x3c03+i),0x71620);  // Bus queue limits, on CX
    gpu_write(g,GMU_REG(GMU_RPMH),gpu_read(g,GMU_REG(GMU_RPMH))|0xf11);
    uint32_t version=gpu_read(g,GMU_REG(GMU_DTCM+0xff8));
    bool old=version<=0x20010004;
    gpu_write(g,GMU_REG(GMU_RESET),1);
    gpu_write(g,GMU_REG(GMU_LOG_AT),0);
    g->gmu=true;
    gpu_write(g,GMU_REG(GMU_RESET),0);
    if (!gpu_wait(g,GMU_REG(GMU_RESULT),old ? UINT32_MAX : 0x1ff,old ? 0xbabeface : 0x100,500000)) {
        uint32_t fault=gpu_faults(g,GMU_BANK);
        return gpu_fail(g,fault ? fault : gpu_read(g,GMU_REG(GMU_RESULT)));
    }
    if (!gpu_wait(g,GMU_REG(GMU_HFI_STATUS),1,1,10000)) {
        gpu_write(g,GMU_REG(GMU_HFI_INIT),1);
        if (!gpu_wait(g,GMU_REG(GMU_HFI_STATUS),1,1,50000))
            return gpu_fail(g,gpu_read(g,GMU_REG(GMU_HFI_STATUS)));
    }
    uint32_t fault=gpu_faults(g,GMU_BANK);
    return fault ? gpu_fail(g,fault) : true;
}

// One request and its acknowledgement. Zero, or a code for the panel.
// Not reentrant. The caller holds the GPU lock once the service runs.
static inline uint32_t gpu_message(struct coral_gpu *g,uint32_t *msg,unsigned words,unsigned id,unsigned us)
{
    volatile uint32_t *t=gpu_words(g,PRIV_HFI),*to=t+6,*from=t+18,*out=t+1024,*in=t+2048;
    uint32_t seq=g->sequence=(g->sequence+1)&0xfff,w=to[11];
    if (w>=1024 || to[10]>=1024 || ((to[10]-w-1)&1023)<words+4) return 0x10000|id;
    msg[0]=seq<<20|words<<8|id;
    for (unsigned i=0;i<words;i++,w=(w+1)&1023) out[w]=msg[i];
    for (;w&3;w=(w+1)&1023) out[w]=0xfafafafa;
    to[11]=w;
    gpu_write(g,GMU_REG(GMU_RING),1);
    for (unsigned spent=0;;) {
        if (gpu_read(g,GMU_REG(GMU_INFO))&1) {
            gpu_write(g,GMU_REG(GMU_ACK),1);
            // At most one full queue. A broken index cannot hold us here.
            for (unsigned most=0;most<256 && from[10]!=from[11];most++) {
                uint32_t r=from[10],reply[3]={0};
                if (r>=1024 || from[11]>=1024) return 0x20000|id;
                uint32_t head=in[r],n=(head>>8)&255;
                for (unsigned i=0;i<n && i<3;i++) reply[i]=in[(r+i)&1023];
                from[10]=(r+((n ? n : 1)+3))&1020;
                if ((head&255)==100) continue;          // An error report has no sequence
                if ((reply[1]>>20)==seq) return reply[2] ? 0x30000|(reply[2]&0xffff) : 0;
            }
        }
        if (spent>=us) return 0x40000|id;
        unsigned nap=spent<500 ? 20 : 1000;
        g->io->pause(nap);
        spent+=nap;
    }
}

// The rail's first corner that is high enough, and the memory rail's own.
static inline bool gpu_vote(const struct coral_gpu_levels *rail,const struct coral_gpu_levels *mx,
                            unsigned corner,uint32_t *vote)
{
    unsigned i=0,j=0;
    while (i<rail->count && rail->level[i]<corner) ++i;
    if (i==rail->count || !mx->count) return false;
    while (j+1<mx->count && mx->level[j]<corner) ++j;
    *vote=(uint32_t)rail->level[i]<<16|j<<8|i;
    return true;
}

static inline uint32_t gpu_set_level(struct coral_gpu *g,unsigned level)
{
    if (level<1 || level>CORAL_GPU_TOP) return 0x50000|level;
    uint32_t msg[4]={0,1,level,0};
    uint32_t error=gpu_message(g,msg,4,30,100000);
    if (!error) g->level=level;
    return error;
}

static inline bool gpu_hfi(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_HFI);
    uint32_t msg[160]={0},error;
    msg[1]=CORAL_GPU_ROWS;
    msg[2]=2;
    for (unsigned i=0;i<CORAL_GPU_ROWS;i++) {
        if (!gpu_vote(&g->rail[CORAL_GPU_GFX],&g->rail[CORAL_GPU_MX],coral_gpu_row[i].corner,&msg[3+3*i]))
            return gpu_fail(g,i);
        msg[4+3*i]=UINT32_MAX;
        msg[5+3*i]=coral_gpu_row[i].khz;
    }
    if (!gpu_vote(&g->rail[CORAL_GPU_CX],&g->rail[CORAL_GPU_MX],0,&msg[51]) ||
        !gpu_vote(&g->rail[CORAL_GPU_CX],&g->rail[CORAL_GPU_MX],48,&msg[53])) return gpu_fail(g,16);
    msg[54]=200000;
    gpu_write(g,GMU_REG(GMU_ACK),UINT32_MAX);
    if ((error=gpu_message(g,msg,59,4,1000000))) return gpu_fail(g,error);
    // One bandwidth row, off. Google's memory driver votes the rest.
    memset(msg,0,sizeof(msg));
    static const struct { uint8_t at; uint32_t v; } bus[]={
        {1,1},{2,3},{3,3},{4,1},{5,1},{6,0x50034},{7,0x5007c},{8,0x5004c},{12,0x40000000},{14,0x40000000},
        {18,0x60000001},{19,0x20000001},{20,0x60000001},{24,0x50000},{25,0x5003c},{26,0x5000c},
        {32,0x40000000},{33,0x40000000},{34,0x40000000},
    };
    for (unsigned i=0;i<sizeof(bus)/sizeof(*bus);i++) msg[bus[i].at]=bus[i].v;
    if ((error=gpu_message(g,msg,160,3,1000000))) return gpu_fail(g,error);
    msg[1]=0;
    if ((error=gpu_message(g,msg,2,14,1000000)) || (error=gpu_message(g,msg,1,10,1000000)) ||
        (error=gpu_set_level(g,1))) return gpu_fail(g,error);
    error=gpu_faults(g,GMU_BANK);
    return error ? gpu_fail(g,error) : true;
}

// Every later access to a GPU register asks this first.
static inline bool gpu_gx_on(const struct coral_gpu *g)
{
    return g->gx && coral_gpu_powered(gpu_read(g,CC_REG(0x100c)));
}

static inline bool gpu_gx(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GX);
    gpu_write(g,GMU_REG(GMU_FENCE),0);
    gpu_write(g,GMU_REG(GMU_RING),1u<<30);
    bool ack=gpu_wait(g,GMU_REG(GMU_INFO),1u<<31,1u<<31,1000000);
    gpu_write(g,GMU_REG(GMU_ACK),1u<<31);
    if (!ack) return gpu_fail(g,1);
    // The switch, then the shader part's own power and clock (HakiOS).
    if (!gpu_wait(g,CC_REG(0x100c),0x80000001,0x80000000,20000)) return gpu_fail(g,gpu_read(g,CC_REG(0x100c)));
    if (!gpu_wait(g,GMU_REG(GMU_SWITCH),0xc0,0,20000)) return gpu_fail(g,gpu_read(g,GMU_REG(GMU_SWITCH)));
    g->gx=true;
    uint32_t status=gpu_read(g,GPU_REG(RBBM_STATUS));
    return status==UINT32_MAX ? gpu_fail(g,status) : true;
}

// ---- command processor ---------------------------------------------------

static inline uint32_t gpu_odd(uint32_t v)
{
    v^=v>>16; v^=v>>8; v^=v>>4;
    return (0x9669u>>(v&15))&1;
}
static inline uint32_t gpu_packet(uint32_t op,uint32_t words)
{
    return 7u<<28|words|gpu_odd(words)<<15|op<<16|gpu_odd(op)<<23;
}
static inline void gpu_ring(struct coral_gpu *g,uint32_t word)
{
    gpu_words(g,PRIV_RING)[g->at]=word;
    g->at=(g->at+1)%RING_WORDS;
}
static inline void gpu_command(struct coral_gpu *g,uint32_t op,uint32_t words) { gpu_ring(g,gpu_packet(op,words)); }
enum { OP_IDLE=0x26, OP_WRITE=0x3d, OP_REG_TO_MEM=0x3e, OP_BUFFER=0x3f, OP_EVENT=0x46, OP_INIT=0x48, OP_SECURE=0x66 };
enum { EVENT_FLUSH=4, EVENT_DROP_DEPTH=0x18, EVENT_DROP_COLOR=0x19 };
// The event that writes the fence can also ring the processor (CP_EVENT_WRITE's top bit),
// when its cause is let through: number 20, a flush with a time stamp.
#define EVENT_RINGS (1u<<31)
enum { RBBM_DONE=1<<20 };

static inline uint32_t gpu_ring_free(const struct coral_gpu *g)
{
    return (gpu_read(g,GPU_REG(CP_READ))+RING_WORDS-g->at-1)%RING_WORDS;
}

// Send what is in the ring and wait until the processor has read it all.
static inline uint32_t gpu_drain(struct coral_gpu *g,unsigned us)
{
    gpu_write(g,GPU_REG(CP_WRITE),g->at);
    bool done=gpu_wait(g,GPU_REG(CP_READ),UINT32_MAX,g->at,us) &&
        gpu_wait(g,GPU_REG(RBBM_STATUS),1u<<23,0,us);
    uint32_t bank=gpu_faults(g,GPU_BANK);
    if (bank) return 0x10000|bank;
    if (done) return 0;
    // An interrupt bit alone can be left over from a reset. It only explains
    // a processor that did not finish.
    uint32_t fault=gpu_read(g,GPU_REG(CP_FAULT))|gpu_read(g,GPU_REG(CP_INT));
    return fault ? 0x20000|(fault&0xffff) : 0x40000|gpu_read(g,GPU_REG(CP_READ));
}

static inline bool gpu_tables(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GPU_TABLES);
    const uint64_t readonly=CORAL_PTE_BUFFER|CORAL_PTE_READONLY;
    gpu_table(g,PRIV_ROOT,0,(g->physical+PRIV_LEVEL2)|CORAL_PTE_TABLE);
    gpu_table(g,PRIV_LEVEL2,GPU_VA_RING>>21,(g->physical+PRIV_LEVEL3)|CORAL_PTE_TABLE);
    gpu_table_run(g,PRIV_LEVEL3,GPU_VA_RING,PRIV_RING,4*RING_WORDS,CORAL_PTE_BUFFER);
    gpu_table_run(g,PRIV_LEVEL3,GPU_VA_SCRATCH,PRIV_SCRATCH,4096,CORAL_PTE_BUFFER);
    gpu_table_run(g,PRIV_LEVEL3,GPU_VA_TEST,PRIV_TEST,4096,CORAL_PTE_BUFFER);
    gpu_table_run(g,PRIV_LEVEL3,GPU_VA_FIRST,PRIV_FIRST,4096,CORAL_PTE_BUFFER);
    gpu_table_run(g,PRIV_LEVEL3,GPU_VA_LAST,PRIV_LAST,4096,CORAL_PTE_BUFFER);
    gpu_table_run(g,PRIV_LEVEL3,GPU_VA_SQE,PRIV_SQE,SQE_ROOM,readonly);
    // Two directories for the clients' 2 GiB, each entry already filled.
    _Static_assert(CORAL_GPU_TABLES==1024 && (CORAL_GPU_VA>>30)==1,"client directories");
    for (unsigned d=0;d<2;d++) {
        uint32_t dir=PRIV_LEVEL2+0x1000*(d+1);
        gpu_table(g,PRIV_ROOT,1+d,(g->physical+dir)|CORAL_PTE_TABLE);
        for (unsigned i=0;i<512;i++) gpu_table(g,dir,i,(g->tables+4096ull*(512*d+i))|CORAL_PTE_TABLE);
    }
    unsigned words=g->image->sqe_bytes/4;
    if (words<4 || words-1>SQE_ROOM/4) return gpu_fail(g,g->image->sqe_bytes);
    // The first word is the file's own and not microcode.
    for (unsigned i=1;i<words;i++) gpu_words(g,PRIV_SQE)[i-1]=g->image->sqe[i];
    return gpu_bank(g,GPU_BANK,g->physical+PRIV_ROOT,25);
}

// Shared by the first start and a recovery. No clock gating and no register
// protection. ios-flame runs without both, and the known tables are GPL.
static inline void gpu_registers(struct coral_gpu *g)
{
    static const struct { uint16_t reg; uint32_t v; } setup[]={
        {GBIF_HALT,0},{RBBM_CORE_HALT,0},{0xf803,0},{0xf800,0},{0xf801,0},{0xf802,0},
        {0x842,1},{0xc01,1},{0x8601,1},{0x8e05,1},{0x9e01,1},{0xbe05,1},{0xa601,1},{0x9601,1},
        {0xe00,1},{0xae01,1},{0xb601,1},{0xf810,1},     // 64-bit addresses in every block
        {0x3c03,0x71620},{0x3c04,0x71620},{0x3c05,0x71620},{0x3c06,0x71620},{0x11,3},{0x50b,UINT32_MAX},
        {0xe05,0xffffffc0},{0xe06,0x1ffff},{0xe09,0xfffff000},{0xe0a,0x1ffff},{0xe07,0xfffff000},{0xe08,0x1ffff},
        {0xe0b,0x100000},{0xe0c,0},{0xe0d,0x1fffff},{0xe0e,0},      // 1 MiB of GMEM at 1 MiB
        {0xe18,0x804},{0xe17,4},{0x8c2,0x2000140},{0x8c1,0x8040362c},{0x8c3,128},{0x98d,1},{0x500,1},{0x8d0,0},
        {0x1f,(1u<<30)|0x1fffff},{0xe19,0x81},{0x9e00,0x180000},
        // Highest bank bit 15, UBWC 3
        {0x8e08,(1u<<4)|(2u<<1)},{0xb604,2u<<1},{0xae02,2u<<1},{0xe01,2u<<21},{0x534,0},
        {RBBM_MASK,RBBM_DONE},
        {CP_SQE_AT,GPU_VA_SQE},{CP_SQE_AT+1,0},{CP_RING,GPU_VA_RING},{CP_RING+1,0},{CP_RING_CFG,0x800020c},
    };
    for (unsigned i=0;i<sizeof(setup)/sizeof(*setup);i++) gpu_write(g,GPU_REG(setup[i].reg),setup[i].v);
    // The slice's number for each of the five kinds of traffic
    if (g->kept) gpu_write(g,GPU_REG(GBIF_SLICE),(gpu_read(g,GPU_REG(GBIF_SLICE))&~0x1ffffffu)|KEEP_SLICE*0x108421u);
}

static inline bool gpu_core(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_GPU_SETUP);
    if (!gpu_gx_on(g)) return gpu_fail(g,1);
    gpu_registers(g);
    if (gpu_read(g,GPU_REG(CP_SQE_AT))!=GPU_VA_SQE || gpu_read(g,GPU_REG(CP_RING))!=GPU_VA_RING)
        return gpu_fail(g,gpu_read(g,GPU_REG(CP_SQE_AT)));
    gpu_begin(g,CORAL_STEP_SQE);
    g->at=0;
    g->core=true;
    gpu_write(g,GPU_REG(CP_WRITE),0);
    gpu_write(g,GPU_REG(CP_SQE),1);
    static const uint32_t init[]={0x2f,3,0x20000000,0,0,0,0,0};
    gpu_command(g,OP_INIT,8);
    for (unsigned i=0;i<8;i++) gpu_ring(g,init[i]);
    uint32_t error=gpu_drain(g,500000);
    return error ? gpu_fail(g,error) : true;
}

static inline bool gpu_unsecure(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_SECURE);
    gpu_command(g,OP_SECURE,1);
    gpu_ring(g,0);
    uint32_t error=gpu_drain(g,500000);
    return error ? gpu_fail(g,error) : true;
}

// TrustZone checks the signed image and starts it. Once per boot, whatever
// the result. Plain word stores to device memory, nothing may read ahead
// into a region that TrustZone is taking.
static inline bool gpu_zap(struct coral_gpu *g)
{
    enum { PAS=13, IMAGE=2<<8|1, MEMORY=2<<8|2, START=2<<8|5, BUFFER=2|2<<6 };
    const struct coral_gpu_image *m=g->image;
    uint64_t answer=0;
    int rc;
    gpu_begin(g,CORAL_STEP_ZAP_INIT);
    if (g->zapped || !m->zap_meta_bytes || m->zap_meta_bytes%4 || m->zap_meta_bytes>PRIV_META_BYTES ||
        !m->zap_bytes || m->zap_bytes%4 || m->zap_bytes>CORAL_GPU_ZAP_BYTES) return gpu_fail(g,UINT32_MAX);
    g->zapped=true;
    for (unsigned i=0;i<m->zap_meta_bytes/4;i++) g->meta[i]=m->zap_meta[i];
    if ((rc=g->io->secure(IMAGE,BUFFER,PAS,g->physical+PRIV_META,0,&answer)) || answer)
        return gpu_fail(g,rc ? (uint32_t)rc : (uint32_t)answer);
    gpu_begin(g,CORAL_STEP_ZAP_MEMORY);
    if ((rc=g->io->secure(MEMORY,3,PAS,CORAL_GPU_ZAP,CORAL_GPU_ZAP_BYTES,&answer)) || answer)
        return gpu_fail(g,rc ? (uint32_t)rc : (uint32_t)answer);
    gpu_begin(g,CORAL_STEP_ZAP_COPY);
    for (unsigned i=0;i<CORAL_GPU_ZAP_BYTES/4;i++) g->zap[i]=i<m->zap_bytes/4 ? m->zap[i] : 0;
    gpu_begin(g,CORAL_STEP_ZAP_START);
    if ((rc=g->io->secure(START,1,PAS,0,0,&answer)) || answer)
        return gpu_fail(g,rc ? (uint32_t)rc : (uint32_t)answer);
    return true;
}

// ---- submissions ---------------------------------------------------------

static inline uint32_t gpu_done(const struct coral_gpu *g) { return gpu_words(g,PRIV_SCRATCH)[FENCE_AT/4]; }
static inline bool gpu_passed(const struct coral_gpu *g,uint32_t fence) { return (int32_t)(gpu_done(g)-fence)>=0; }

static inline void gpu_stamp(struct coral_gpu *g,uint32_t fence,unsigned end)
{
    gpu_command(g,OP_REG_TO_MEM,3);
    gpu_ring(g,CP_CLOCK|2u<<18|1u<<30);         // Two words of a 64-bit counter
    gpu_ring(g,GPU_VA_SCRATCH+TIMES_AT+16*(fence%TIMES)+8*end);
    gpu_ring(g,0);
}

static inline uint32_t gpu_words_needed(unsigned count) { return 26+4*count; }

// Zero while the ring has no room or GX is off. The caller decides how long
// that may last. At most RING_WORDS/4 buffers.
static inline uint32_t gpu_submit(struct coral_gpu *g,const uint64_t *buffer,const uint32_t *words,unsigned count)
{
    if (!count || count>RING_WORDS/8 || !gpu_gx_on(g) || gpu_ring_free(g)<gpu_words_needed(count)) return 0;
    if (!++g->fence) g->fence=1;
    gpu_stamp(g,g->fence,0);
    gpu_command(g,OP_EVENT,1);
    gpu_ring(g,EVENT_DROP_DEPTH);
    gpu_command(g,OP_EVENT,1);
    gpu_ring(g,EVENT_DROP_COLOR);
    for (unsigned i=0;i<count;i++) {
        gpu_command(g,OP_BUFFER,3);
        gpu_ring(g,(uint32_t)buffer[i]);
        gpu_ring(g,(uint32_t)(buffer[i]>>32));
        gpu_ring(g,words[i]);
    }
    gpu_command(g,OP_IDLE,0);
    gpu_stamp(g,g->fence,1);
    gpu_ring(g,4u<<28|1|gpu_odd(1)<<7|CP_SCRATCH2<<8|gpu_odd(CP_SCRATCH2)<<27);
    gpu_ring(g,g->fence);
    gpu_command(g,OP_EVENT,4);
    gpu_ring(g,EVENT_FLUSH|EVENT_RINGS);
    gpu_ring(g,GPU_VA_SCRATCH+FENCE_AT);
    gpu_ring(g,0);
    gpu_ring(g,g->fence);
    gpu_write(g,GPU_REG(CP_WRITE),g->at);
    return g->fence;
}

static inline bool gpu_finish(const struct coral_gpu *g,uint32_t fence,unsigned us)
{
    for (unsigned spent=0;!gpu_passed(g,fence);) {
        if (spent>=us) return false;
        unsigned nap=spent<200 ? 10 : 1000;
        g->io->pause(nap);
        spent+=nap;
    }
    return true;
}

// Add up the core's own times of finished work, in 19.2 MHz ticks.
static inline void gpu_times(struct coral_gpu *g)
{
    volatile uint64_t *t=(volatile uint64_t *)(g->mem+PRIV_SCRATCH+TIMES_AT);
    uint32_t done=gpu_done(g);
    if (done-g->timed>TIMES) g->timed=done-TIMES;
    while (g->timed!=done) {
        static const uint32_t under[]={1920,4800,9600,19200,38400,76800};
        uint32_t f=++g->timed;
        uint64_t begin=t[2*(f%TIMES)],end=t[2*(f%TIMES)+1];
        if (!f || end<=begin) continue;
        uint64_t took=end-begin;
        unsigned by=0;
        while (by<6 && took>=under[by]) ++by;
        g->ran_by[by]++;
        g->ran++;
        g->ticks+=took;
        g->busy+=took;
        if (g->note) g->note(f,took);
    }
}

// Commands for the client ring format: an indirect buffer that writes words.
static inline unsigned gpu_store(volatile uint32_t *to,uint64_t address,uint32_t value)
{
    to[0]=gpu_packet(OP_WRITE,3);
    to[1]=(uint32_t)address;
    to[2]=(uint32_t)(address>>32);
    to[3]=value;
    return 4;
}

// The first and last page of the private range, written by an indirect
// buffer, then the fence and both times.
static inline bool gpu_self_test(struct coral_gpu *g)
{
    gpu_begin(g,CORAL_STEP_FENCE);
    volatile uint32_t *ib=gpu_words(g,PRIV_TEST);
    static const struct { uint32_t va,at; } where[]={
        {GPU_VA_FIRST,PRIV_FIRST},{GPU_VA_FIRST+4092,PRIV_FIRST+4092},
        {GPU_VA_LAST,PRIV_LAST},{GPU_VA_LAST+4092,PRIV_LAST+4092},
    };
    unsigned n=0;
    for (unsigned i=0;i<4;i++) {
        gpu_words(g,where[i].at)[0]=0;
        n+=gpu_store(ib+n,where[i].va,0xc0a10000+i);
    }
    for (unsigned i=0;i<4096/4;i++) gpu_words(g,PRIV_SCRATCH)[i]=0;
    g->fence=g->timed=0;
    uint64_t va=GPU_VA_TEST;
    uint32_t fence=gpu_submit(g,&va,&n,1);
    if (!fence || !gpu_finish(g,fence,500000)) {
        uint32_t fault=gpu_faults(g,GPU_BANK);
        return gpu_fail(g,fault ? 0x10000|fault : gpu_read(g,GPU_REG(CP_INT))|0x40000000);
    }
    for (unsigned i=0;i<4;i++) {
        uint32_t v=gpu_words(g,where[i].at)[0];
        if (v!=0xc0a10000+i) return gpu_fail(g,v);
    }
    gpu_times(g);
    if (g->ran!=1) return gpu_fail(g,0x20000000);
    uint32_t fault=gpu_faults(g,GPU_BANK)|gpu_faults(g,GMU_BANK);
    return fault ? gpu_fail(g,fault) : true;
}

// ---- stop and recover ----------------------------------------------------

// Take memory away first, then stop the two processors. Only touches what
// was started, and GPU registers only with GX still on.
static inline void coral_gpu_park(struct coral_gpu *g)
{
    if (!g->cx || !coral_gpu_powered(gpu_read(g,CC_REG(0x106c)))) return;
    if (g->core && gpu_gx_on(g)) gpu_write(g,GPU_REG(CP_SQE),3);
    if (g->streams) {
        // Fault first, then stop matching. gpu_gates requires SCR0 to fault
        // unmatched streams too.
        gpu_write(g,S2CR_REG(GPU_STREAM),STREAM_FAULTS);
        gpu_write(g,SMR_REG(GPU_STREAM),0);
    }
    if (g->gmu) gpu_write(g,GMU_REG(GMU_RESET),1);
    if (g->streams) {
        for (unsigned i=0;i<GPU_STREAM;i++) {
            gpu_write(g,SMR_REG(i),0);
            gpu_write(g,S2CR_REG(i),STREAM_FAULTS);
        }
        (void)gpu_forget(g,GPU_BANK);
    }
    g->core=g->gmu=g->streams=false;
}

// True once the GPU's stream no longer matches, so its memory can go back.
static inline bool coral_gpu_parked(const struct coral_gpu *g)
{
    return !g->cx || (gpu_read(g,SMR_REG(GPU_STREAM))>>31)==0;
}

static inline bool coral_gpu_bring_up(struct coral_gpu *g,coral_db_read reg)
{
    return gpu_clocks(g,reg) && gpu_cx(g) && gpu_gates(g,reg) && gpu_gmu_tables(g) && gpu_gmu_power(g) &&
           gpu_gmu_load(g) && gpu_gmu_start(g) && gpu_hfi(g) && gpu_gx(g) && gpu_tables(g) &&
           gpu_core(g) && gpu_zap(g) && gpu_unsecure(g) && gpu_self_test(g);
}

// The graphics half alone goes through reset. Page tables, the GMU and
// TrustZone's image stay. Everything queued is given up as done.
static inline bool coral_gpu_recover(struct coral_gpu *g)
{
    enum { REMOTE_STATE=1<<8|10 };
    uint64_t answer=0;
    if (!g->core || !gpu_gx_on(g)) return false;
    g->failed=0;
    gpu_write(g,GPU_REG(CP_SQE),3);
    gpu_write(g,GMU_REG(GMU_KEEP),1);
    // Nothing may be under way on the bus when the reset line goes down.
    gpu_write(g,GPU_REG(RBBM_CORE_HALT),1);
    bool quiet=gpu_wait(g,GPU_REG(RBBM_CORE_HALTED),1,1,100000);
    gpu_write(g,GPU_REG(GBIF_HALT),1);
    quiet=gpu_wait(g,GPU_REG(GBIF_HALTED),1,1,100000) && quiet;
    gpu_write(g,GPU_REG(GBIF_HALT),2);
    quiet=gpu_wait(g,GPU_REG(GBIF_HALTED),2,2,100000) && quiet;
    if (!quiet) return gpu_fail(g,0x50000000);
    gpu_write(g,GPU_REG(RBBM_RESET),1);
    (void)gpu_read(g,GPU_REG(RBBM_RESET));
    g->resets++;
    g->io->pause(200);
    gpu_write(g,GPU_REG(RBBM_RESET),0);
    (void)gpu_read(g,GPU_REG(RBBM_RESET));
    g->io->pause(1000);
    gpu_write(g,GMU_REG(GMU_DROPPED_CLEAR),7);
    gpu_write(g,GMU_REG(GMU_FENCE),0);
    gpu_write(g,BANK_REG(GPU_BANK)+BANK_FSR,gpu_read(g,BANK_REG(GPU_BANK)+BANK_FSR));
    if (!gpu_forget(g,GPU_BANK)) return gpu_fail(g,0x60000000);
    gpu_write(g,GPU_REG(RBBM_CLEAR),gpu_read(g,GPU_REG(RBBM_INT)));
    bool ok=gpu_core(g) && !g->io->secure(REMOTE_STATE,2,0,13,0,&answer) && gpu_unsecure(g);
    gpu_write(g,GMU_REG(GMU_KEEP),0);
    if (!ok) return gpu_fail(g,0x70000000);
    for (unsigned i=0;i<4096/4;i++) gpu_words(g,PRIV_SCRATCH)[i]=0;
    gpu_words(g,PRIV_SCRATCH)[FENCE_AT/4]=g->fence;
    g->timed=g->fence;
    g->step=CORAL_STEP_READY;
    return true;
}
