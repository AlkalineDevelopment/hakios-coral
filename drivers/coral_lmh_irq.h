// SPDX-License-Identifier: APSL-2.0
// The live Coral FDT has level-high GIC SPI 32 and 33. The PDC passes
// these specifiers through to the GIC whose SPI INTIDs start at 32.
#pragma once
extern kern_return_t gic_v3_spi_attach(uint32_t,bool,void (*)(void *,uint32_t),void *);
extern void gic_v3_spi_detach(uint32_t);
extern void gic_v3_spi_mask(uint32_t);
extern void gic_v3_spi_unmask(uint32_t);
static volatile uint32_t *coral_lmh_ack[2];
static unsigned coral_lmh_pending,coral_lmh_events[2];

static void coral_lmh_interrupt(void *context,uint32_t intid)
{
#pragma unused(context)
    if (intid<64 || intid>65) return;
    unsigned g=intid-64;
    gic_v3_spi_mask(intid);
    __atomic_add_fetch(&coral_lmh_events[g],1,__ATOMIC_RELAXED);
    __atomic_fetch_or(&coral_lmh_pending,1u<<g,__ATOMIC_RELEASE);
}

static unsigned coral_lmh_attach(void)
{
    const uint32_t address[]={0x18358808,0x18350808};
    for (unsigned g=0;g<2;g++) {
        coral_lmh_ack[g]=(volatile uint32_t *)ml_io_map(address[g],sizeof(uint32_t));
        if (!coral_lmh_ack[g] ||
            coral_clock_domains[g][CORAL_LMH_LIMIT/4]==UINT32_MAX)
            return CORAL_LMH_REGISTER;
    }
    if (gic_v3_spi_attach(64,false,coral_lmh_interrupt,NULL)!=KERN_SUCCESS)
        return CORAL_LMH_IRQ0;
    if (gic_v3_spi_attach(65,false,coral_lmh_interrupt,NULL)!=KERN_SUCCESS) {
        gic_v3_spi_detach(64);
        return CORAL_LMH_IRQ1;
    }
    return CORAL_LMH_READY;
}

// Only the worker may acknowledge an interrupt, with its line masked.
// Do not unmask a stale, invalid or still-restricted clock reading.
static void coral_lmh_rearm(unsigned group)
{
    *coral_lmh_ack[group]=0xff;
    hakios_barrier();
    __atomic_fetch_and(&coral_lmh_pending,~(1u<<group),__ATOMIC_RELEASE);
    gic_v3_spi_unmask(64+group);
}
