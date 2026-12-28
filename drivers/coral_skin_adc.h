// SPDX-License-Identifier: APSL-2.0
// One writer, the sensor thread. Only the PM8150L user ADC can receive a
// conversion request. Do not advertise a general PMIC write aperture.
#pragma once
#include "spmi.h"
#include "coral_skin.h"
extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);
static vm_offset_t skin_read_port,skin_request_port;
static unsigned skin_error=SKIN_TREE,skin_flags;
static uint64_t skin_reading;
static vm_offset_t fcc_observer,fcc_control;
static unsigned fcc_level,fcc_error,fcc_changes,fcc_status;

// Only the SM8150 BMS charge-current ceiling is addressable for writing.
// A lower inherited setting wins. No enable, resume or voltage writes.
static void fcc_route(const struct hakios_spmi *arb)
{
    uint32_t enabled=0;
    bool ours=false;
    if (!PE_parse_boot_argn("coral_fcc",&enabled,sizeof(enabled)) || enabled!=1) return;
    int channel=hakios_spmi_find(arb,0x210,&ours);
    if (channel<0 || channel>=512 || !ours ||
        SPMI_ID_OF(hakios_spmi_channel_map(arb,channel))!=0x210 ||
        hakios_spmi_channel_owner(arb,channel)!=0) return;
    fcc_observer=hakios_spmi_observer(arb,channel);
    fcc_control=ml_io_map(0x0c600000UL+ARB_WRITE_CHANNEL*(unsigned)channel,ARB_WRITE_SIZE);
}

static void fcc_poll(int mc)
{
    uint8_t state=0,setting=0,confirm=0;
    fcc_level=coral_fcc_level(fcc_level,mc);
    if (fcc_level>=4) { psci_system_reset(); return; }
    fcc_error=1;
    if (fcc_observer && fcc_control) {
        hakios_spmi_lock();
        const char *e=hakios_spmi_read(fcc_observer,6,&state,1);
        if (!e) e=hakios_spmi_read(fcc_observer,0x61,&setting,1);
        fcc_error=e ? 2 : 0;
        unsigned lower=coral_fcc_reduction(fcc_level,setting);
        if (!e && lower) {
            // A second read prevents acting on a changed limit. Hold the
            // bus only for the transaction, never during ADC settling.
            fcc_error=3;
            if (!hakios_spmi_read(fcc_observer,0x61,&confirm,1) && confirm==setting &&
                lower<confirm && !hakios_spmi_write(fcc_control,0x61,(uint8_t)lower) &&
                !hakios_spmi_read(fcc_observer,0x61,&confirm,1) && confirm==lower) {
                fcc_error=0;
                setting=confirm;
                ++fcc_changes;
            }
        }
        hakios_spmi_unlock();
    }
    uint32_t v=setting | ((state&7u)<<8) | (fcc_level<<12) |
        ((fcc_changes&255)<<16) | (fcc_error<<24);
    __atomic_store_n(&fcc_status,v,__ATOMIC_RELEASE);
    if (fcc_level && fcc_error) psci_system_reset();
}

static bool skin_read(unsigned reg,uint8_t *bytes,unsigned size)
{
    hakios_spmi_lock();
    const char *error=hakios_spmi_read(skin_read_port,(uint8_t)reg,bytes,size);
    hakios_spmi_unlock();
    return !error;
}

static bool skin_command(unsigned reg,uint8_t value)
{
    if (reg<0x42 || reg>0x47 || (reg==0x47 && value!=0x80)) return false;
    hakios_spmi_lock();
    const char *error=hakios_spmi_write(skin_request_port,(uint8_t)reg,value);
    hakios_spmi_unlock();
    return !error;
}

static void skin_pause(void)
{
    delay_for_interval(1,NSEC_PER_MSEC);
}

static unsigned skin_route(void)
{
    uint32_t enabled=0;
    if (!PE_parse_boot_argn("coral_skin",&enabled,sizeof(enabled)) || enabled!=1)
        return SKIN_TREE;
    struct hakios_spmi arb={0};
    if (!hakios_spmi_map(&arb) || arb.version<ARB_VERSION_5 || arb.version>=ARB_VERSION_7 ||
        arb.system || !arb.observer || !arb.cnfg || !arb.core || arb.map) return SKIN_ROUTE;
    bool ours=false;
    int channel=hakios_spmi_find(&arb,0x431,&ours);
    if (channel<0 || channel>=512 || !ours ||
        SPMI_ID_OF(hakios_spmi_channel_map(&arb,channel))!=0x431 ||
        hakios_spmi_channel_owner(&arb,channel)!=0) return SKIN_OWNER;
    skin_read_port=hakios_spmi_observer(&arb,channel);
    skin_request_port=ml_io_map(0x0c600000UL+ARB_WRITE_CHANNEL*(unsigned)channel,ARB_WRITE_SIZE);
    fcc_route(&arb);
    return skin_read_port && skin_request_port ? SKIN_OK : SKIN_ROUTE;
}

static void skin_poll(void)
{
    static const struct coral_adc_bus bus={skin_read,skin_command,skin_pause};
    static unsigned peak,samples;
    unsigned code=0;
    int mc=0;
    if (!skin_error) skin_error=coral_skin_sample(&bus,&code,&mc);
    if (!skin_error && (mc<0 || mc>125000)) skin_error=SKIN_RANGE;
    if (!skin_error) {
        ++samples;
        if ((unsigned)mc>peak) peak=(unsigned)mc;
        skin_flags=coral_skin_steps(skin_flags,mc);
        fcc_poll(mc);
    }
    uint64_t snapshot=(uint64_t)skin_error<<60 | (uint64_t)(samples&1023)<<50 |
        (uint64_t)(skin_flags&63)<<44 | (uint64_t)(code&65535)<<28 |
        (uint64_t)(peak/10)<<14 | (skin_error ? 0u : (unsigned)mc/10);
    __atomic_store_n(&skin_reading,snapshot,__ATOMIC_RELEASE);
}
