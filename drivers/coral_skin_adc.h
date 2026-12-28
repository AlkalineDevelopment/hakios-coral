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
        if (mc>=48000) psci_system_reset();
    }
    uint64_t snapshot=(uint64_t)skin_error<<60 | (uint64_t)(samples&1023)<<50 |
        (uint64_t)(skin_flags&63)<<44 | (uint64_t)(code&65535)<<28 |
        (uint64_t)(peak/10)<<14 | (skin_error ? 0u : (unsigned)mc/10);
    __atomic_store_n(&skin_reading,snapshot,__ATOMIC_RELEASE);
}
