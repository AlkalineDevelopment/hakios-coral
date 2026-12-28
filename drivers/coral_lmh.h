// SPDX-License-Identifier: MIT
// SM8150 LMH-DCVSh configuration for the two Coral CPU clusters.
// Wire format per Google's msm_lmh_dcvs.c and drivers/soc/qcom/scm.c.
// No voltage controls, legacy enable commands or arbitrary SCM requests.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "coral_lmh_report.h"

enum {
    CORAL_LMH_ARM=60000, CORAL_LMH_HIGH=85000, CORAL_LMH_LOW=84500,
    CORAL_LMH_LIMIT=0x704,
    CORAL_LMH_UNCHECKED=0, CORAL_LMH_READY=1, CORAL_LMH_BOARD=2,
    CORAL_LMH_BUFFER=3, CORAL_LMH_ABI=4, CORAL_LMH_MISSING=5,
    CORAL_LMH_COMMAND=6, CORAL_LMH_TOPOLOGY=12, CORAL_LMH_TABLE=13,
    CORAL_LMH_WORKER=14, CORAL_LMH_INPUT=15,
    CORAL_LMH_REGISTER=16, CORAL_LMH_IRQ0=17, CORAL_LMH_IRQ1=18,
    CORAL_LMH_REFERENCE=19, CORAL_LMH_FREQ_CAP=20
};

// Each region occupies a separate cache line in one dedicated wired page.
// x5 addresses SCM arguments 3..9 as 64-bit words, even for this 5-arg call.
struct coral_lmh_page {
    uint32_t value[6],pad[10];
    uint64_t extra[8];
    uint8_t reserved[16384-128];
};
_Static_assert(sizeof(struct coral_lmh_page)==16384,"one LMH page");
_Static_assert(__builtin_offsetof(struct coral_lmh_page,extra)==64,"SCM alignment");

// The linked Mach-O can place its bss on a 4 KiB boundary. Select a full
// 16 KiB page *after* relocation instead of trusting symbol alignment.
struct coral_lmh_storage { uint8_t bytes[2*sizeof(struct coral_lmh_page)-1]; };
static inline struct coral_lmh_page *coral_lmh_buffer(struct coral_lmh_storage *area)
{
    uintptr_t mask=sizeof(struct coral_lmh_page)-1;
    return (struct coral_lmh_page *)(void *)(area->bytes+(-(uintptr_t)area->bytes&mask));
}

struct coral_lmh_bus {
    int (*invoke)(uint32_t function,uint32_t info,uint64_t a,uint64_t b,
                  uint64_t c,uint64_t ext,uint64_t *answer);
    void (*publish)(struct coral_lmh_page *page);
};

static inline bool coral_lmh_address(const struct coral_lmh_page *page,uint64_t physical)
{
    return page && !((uintptr_t)page&16383) && !(physical&16383) &&
        physical>=0xc0000000ULL && physical<=0x200000000ULL-sizeof(*page);
}

// Both the virtual temperature (75 C) and the 25 C hysteresis are inputs
// to Android's trip calculation. The resulting arm point is 85 - 25 = 60 C.
// HIGH - 0.5 C is the lower limit of the hardware loop.
static inline unsigned coral_lmh_configure(const struct coral_lmh_bus *bus,
        struct coral_lmh_page *page,uint64_t physical,bool board,int *result)
{
    *result=0;
    if (!board) return CORAL_LMH_BOARD;
    if (!coral_lmh_address(page,physical)) return CORAL_LMH_BUFFER;
    uint64_t answer=0;
    // Probe for the 64-bit convention before handing over physical addresses.
    *result=bus->invoke(0xc2000601,1,0x82000601,0,0,0,&answer);
    if (*result || answer!=1) return CORAL_LMH_ABI;
    answer=0;
    *result=bus->invoke(0x42000601,1,0x02001310,0,0,0,&answer);
    if (*result || answer!=1) return CORAL_LMH_MISSING;
    static const uint32_t keys[]={0x41524d00,0x48494748,0x4c4f5700};
    static const uint32_t settings[]={CORAL_LMH_ARM,CORAL_LMH_HIGH,CORAL_LMH_LOW};
    for (unsigned group=0;group<2;group++) {
        for (unsigned step=0;step<3;step++) {
            page->value[0]=0x54484d4c; // Thermal algorithm
            page->value[1]=0;
            page->value[2]=keys[step];
            page->value[3]=1;
            page->value[4]=settings[step];
            page->value[5]=0;
            page->extra[0]=group ? 0x6370312d : 0x6370302d;
            for (unsigned j=1;j<8;j++) page->extra[j]=0;
            bus->publish(page);
            *result=bus->invoke(0x42001310,0x15,physical,5*sizeof(uint32_t),
                                0x44435653,physical+64,&answer);
            if (*result) return CORAL_LMH_COMMAND+3*group+step;
        }
    }
    return CORAL_LMH_READY;
}

// The LMH limit is separate from the CPU's requested state. Values above
// the table ceiling mean no further restriction. Zero cannot prove a rate.
static inline unsigned coral_lmh_khz(uint32_t raw)
{
    return raw==UINT32_MAX ? 0 : (raw&1023u)*19200u;
}

static inline bool coral_lmh_recovered(unsigned group,unsigned khz)
{
    // CPU4..6 and CPU7 share the upper controller. Wait for the prime
    // operating point before re-enabling notifications for this group.
    return group<2 && khz>=(group ? 2841600u : 1785600u);
}
