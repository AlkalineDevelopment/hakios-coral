// SPDX-License-Identifier: MIT
// Adreno 640 state as the bootloader left it. Reads only. Register facts from
// Google's SM8150 v2 tree and the qcom gcc/gpucc clock tables (docs/gpu-port.md).
// An access to a block with no clock never completes and no abort arrives, so
// every read behind a gate first checks the gate from the block in front of it.
#pragma once
#include "coral_vrm.h"

#define CORAL_GPU_GCC    0x00100000u
#define CORAL_GPU_CC     0x02c90000u
#define CORAL_GPU_GMU    0x02c6a000u
#define CORAL_GPU_SMMU   0x02ca0000u
#define CORAL_GPU_FUSE   0x00784130u
#define CORAL_GPU_CHIPID 0x06040001u
#define CORAL_GPU_ZAP    UINT64_C(0x9a915000)
#define CORAL_GPU_ZAP_BYTES UINT64_C(0x2000)

// RAM below XNU's window, clear of all 26 fixed reservations. Whole 2 MiB
// blocks, so no mapping of ours shares one with a firmware region. PRIVATE is
// for page tables, rings, GMU memory and the zap metadata. See docs/gpu-port.md.
struct coral_gpu_range { uint64_t start, end; };
static const struct coral_gpu_range coral_gpu_pool[]={
    {0xac800000,0xbc800000}, {0x9fc00000,0xa4600000},
};
static const struct coral_gpu_range coral_gpu_private={0xbc800000,0xbcc00000};

enum coral_gpu_reached {
    CORAL_GPU_READ_GCC=1, CORAL_GPU_READ_CC=2, CORAL_GPU_READ_FUSE=4,
    CORAL_GPU_READ_GMU=8, CORAL_GPU_READ_SMMU=16,
};

struct coral_gpu_state {
    uint32_t ahb, memnoc, snoc, axi;            // GCC branches
    uint32_t cx, cx_hw, gx, root, source;       // GPUCC power switches and GMU clock
    uint32_t cc_ahb, cc_cxo, cc_gmu, cc_gx;     // GPUCC branches
    uint32_t fuse, reset, init, power;          // speed bin, GMU core
    uint32_t scr0, idr0, idr1;                  // GPU SMMU identity
    uint32_t reached;
};

// Requested by software and reported running. A branch held by hardware
// alone can stop between this read and the next. All ones is not a clock.
static inline bool coral_gpu_runs(uint32_t branch)
{
    return (branch&0x80000001u)==1;
}

// Power good with the collapse request clear. Status alone also reads one
// while the switch is on its way down.
static inline bool coral_gpu_powered(uint32_t gdsc)
{
    return (gdsc&0x80000001u)==0x80000000u;
}

static inline bool coral_gpu_cc_ready(const struct coral_gpu_state *s)
{
    return (s->reached&CORAL_GPU_READ_GCC) && coral_gpu_runs(s->ahb);
}

static inline bool coral_gpu_gmu_ready(const struct coral_gpu_state *s)
{
    return coral_gpu_cc_ready(s) && (s->reached&CORAL_GPU_READ_CC) &&
           coral_gpu_powered(s->cx) && !(s->root>>31) && coral_gpu_runs(s->cc_ahb) &&
           coral_gpu_runs(s->cc_cxo) && coral_gpu_runs(s->cc_gmu);
}

// The table walker has two more clocks. A OnePlus 7 Pro crashed on the
// SMMU ID registers with only the second of them stopped.
static inline bool coral_gpu_smmu_ready(const struct coral_gpu_state *s)
{
    return coral_gpu_gmu_ready(s) && coral_gpu_runs(s->memnoc) && coral_gpu_runs(s->snoc);
}

// GCC is always clocked. The touch survey reads the same block.
static inline void coral_gpu_read_gcc(struct coral_gpu_state *s,coral_db_read reg)
{
    s->ahb=reg(CORAL_GPU_GCC,0x71004);
    s->memnoc=reg(CORAL_GPU_GCC,0x7100c);
    s->snoc=reg(CORAL_GPU_GCC,0x71018);
    s->axi=reg(CORAL_GPU_GCC,0x71154);
    s->reached|=CORAL_GPU_READ_GCC;
}

static inline bool coral_gpu_read_cc(struct coral_gpu_state *s,coral_db_read reg)
{
    if (!coral_gpu_cc_ready(s)) return false;
    s->cx=reg(CORAL_GPU_CC,0x106c);
    s->cx_hw=reg(CORAL_GPU_CC,0x1540);
    s->gx=reg(CORAL_GPU_CC,0x100c);
    s->root=reg(CORAL_GPU_CC,0x1120);
    s->source=reg(CORAL_GPU_CC,0x1124);
    s->cc_ahb=reg(CORAL_GPU_CC,0x1078);
    s->cc_cxo=reg(CORAL_GPU_CC,0x109c);
    s->cc_gmu=reg(CORAL_GPU_CC,0x1098);
    s->cc_gx=reg(CORAL_GPU_CC,0x1064);
    s->reached|=CORAL_GPU_READ_CC;
    return true;
}

static inline void coral_gpu_read_fuse(struct coral_gpu_state *s,coral_db_read reg)
{
    s->fuse=reg(CORAL_GPU_FUSE,0);
    s->reached|=CORAL_GPU_READ_FUSE;
}

static inline bool coral_gpu_read_gmu(struct coral_gpu_state *s,coral_db_read reg)
{
    if (!coral_gpu_gmu_ready(s)) return false;
    s->reset=reg(CORAL_GPU_GMU,0x5000*4);   // CM3_SYSRESET, 1 while held
    s->init=reg(CORAL_GPU_GMU,0x501c*4);    // CM3_FW_INIT_RESULT
    s->power=reg(CORAL_GPU_GMU,0x50ec*4);   // RPMH_POWER_STATE
    s->reached|=CORAL_GPU_READ_GMU;
    return true;
}

// Identity only. Stream and context registers wait for the driver, since
// the hypervisor may emulate them.
static inline bool coral_gpu_read_smmu(struct coral_gpu_state *s,coral_db_read reg)
{
    if (!coral_gpu_smmu_ready(s)) return false;
    s->scr0=reg(CORAL_GPU_SMMU,0);
    s->idr0=reg(CORAL_GPU_SMMU,0x20);
    s->idr1=reg(CORAL_GPU_SMMU,0x24);
    s->reached|=CORAL_GPU_READ_SMMU;
    return true;
}

static inline unsigned coral_gpu_bin(uint32_t fuse) { return fuse>>29; }

enum coral_gpu_rail { CORAL_GPU_GFX, CORAL_GPU_CX, CORAL_GPU_MX, CORAL_GPU_RAILS };

struct coral_gpu_levels {
    uint32_t address;
    unsigned count;     // trailing zero padding removed
    uint16_t level[16];
};

// One ARC rail with its corner table. Exactly one match over the database.
static inline enum coral_db_result coral_gpu_rail(uintptr_t mapping,uint32_t bytes,
        coral_db_read reg,enum coral_gpu_rail which,struct coral_gpu_levels *out)
{
    *out=(struct coral_gpu_levels){0};
    if (!mapping || mapping%4 || bytes%4 || bytes<144 || bytes>0x20000 ||
        mapping>UINTPTR_MAX-bytes || which>=CORAL_GPU_RAILS) return CORAL_DB_LOCATION;
    if (reg(mapping,0)!=1 || reg(mapping,4)!=0x0c0330db || reg(mapping,140)&1)
        return CORAL_DB_HEADER;
    // Little-endian "gfx.lvl", "cx.lvl" or "mx.lvl", padded with zeroes.
    uint32_t first=which==CORAL_GPU_GFX ? 0x2e786667 : which==CORAL_GPU_CX ? 0x6c2e7863 : 0x6c2e786d;
    uint32_t second=which==CORAL_GPU_GFX ? 0x006c766c : 0x6c76;
    struct coral_gpu_levels found={0};
    for (unsigned i=0;i<8;i++) {
        uint32_t h=8+16*i,key=reg(mapping,h),layout=reg(mapping,h+4);
        unsigned kind=key&65535,count=layout>>16;
        if (!kind) break;
        if (kind!=3) continue;
        uint32_t entries=144+(key>>16),aux=144+(layout&65535);
        if (entries%4 || entries>bytes || count>512 || count>(bytes-entries)/24 || aux>bytes)
            return CORAL_DB_TABLE;
        for (unsigned j=0;j<count;j++) {
            uint32_t e=entries+24*j;
            if (reg(mapping,e)!=first || reg(mapping,e+4)!=second) continue;
            uint32_t addr=reg(mapping,e+16),data=reg(mapping,e+20);
            uint32_t length=data&65535,start=aux+(data>>16);
            if (found.address || (addr>>16)!=3 || (addr&15) || !length || length%2 || length>32 ||
                start%2 || start>bytes || length>bytes-start) return CORAL_DB_ENTRY;
            found.address=addr;
            for (unsigned k=0;k<length/2;k++) {
                uint32_t at=start+2*k;
                found.level[k]=(uint16_t)(reg(mapping,at&~3u)>>(8*(at&2)));
                if (found.level[k]) {
                    // Votes are indexes into this table, so a gap or a step
                    // back means it is not the table we think it is.
                    if (k && (found.level[k]<=found.level[k-1] || found.count<k)) return CORAL_DB_ENTRY;
                    found.count=k+1;
                } else if (!k) found.count=1;
            }
        }
    }
    if (!found.address) return CORAL_DB_NOT_FOUND;
    *out=found;
    return CORAL_DB_OK;
}

// The driver's top row, 585 MHz at NOM. Bin 1's 675 MHz is not offered.
enum { CORAL_GPU_TOP_CORNER=256 };

// Zero if both bins' shared rows can be voted. Otherwise 0x1000B for an unknown
// bin B, or 0x2LLLL, 0x3LLLL, 0x4LLLL for GFX, CX, MX that end at corner L.
// RPMh addresses are not compared: votes are indexes into the corner tables,
// and AOP numbers the rails. The 0x30090 in the GMU's power sequence is a
// constant of Google's kernel for this GPU, not where gfx.lvl lives (0x30050
// on Coral). Run 109 stopped here because the two were taken for one.
static inline uint32_t coral_gpu_rails_short(const struct coral_gpu_levels r[CORAL_GPU_RAILS],unsigned bin)
{
    static const uint16_t need[CORAL_GPU_RAILS]={CORAL_GPU_TOP_CORNER,48,CORAL_GPU_TOP_CORNER};
    if (bin>1) return 0x10000|bin;
    for (unsigned i=0;i<CORAL_GPU_RAILS;i++) {
        uint32_t top=r[i].count ? r[i].level[r[i].count-1] : 0;
        if (r[i].count<2 || top<need[i]) return (2+i)<<16|top;
    }
    return 0;
}
