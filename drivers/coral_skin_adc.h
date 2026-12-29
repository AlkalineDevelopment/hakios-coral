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
static bool fcc_stopped;
// Bits 0 to 15 the current in mA, 16 a valid reading, 17 the cable, 24 to 26
// the charger's state as the PM8150B names it. For iOS and the panel only.
static vm_offset_t power_observer;
static uint64_t coral_power;
static unsigned power_bits;
static struct coral_skin_loan skin_loan;

// SM8150 BMS permits a lower FCC vote or clearing the charging-enable bit.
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
    // The power path beside it. Read only.
    channel=hakios_spmi_find(arb,0x211,&ours);
    if (channel>=0 && channel<512 && SPMI_ID_OF(hakios_spmi_channel_map(arb,channel))==0x211)
        power_observer=hakios_spmi_observer(arb,channel);
}

static bool fcc_read_limit(uint8_t *value)
{
    return !hakios_spmi_read(fcc_observer,0x61,value,1);
}

static bool fcc_lower_limit(uint8_t value)
{
    return value && !hakios_spmi_write(fcc_control,0x61,value);
}

static bool fcc_read_command(uint8_t *value)
{
    return !hakios_spmi_read(fcc_observer,0x42,value,1);
}

static bool fcc_disable(uint8_t value)
{
    return !(value&1) && !hakios_spmi_write(fcc_control,0x42,value);
}

enum { CORAL_FCC_RETRY_MS=10 };
static void fcc_poll(int mc,int cell100,unsigned mv)
{
    static const struct coral_fcc_bus bus={fcc_read_limit,fcc_lower_limit,
                                           fcc_read_command,fcc_disable};
    uint8_t state=0,setting=0;
    fcc_level=coral_fcc_level(fcc_level,mc);
    unsigned ceiling=fcc_stopped ? 0 : coral_fcc_ceiling(fcc_level,cell100,mv);
    fcc_error=1;
    // One lost transfer is not a lost charger. Look again from the start.
    for (unsigned i=0;i<2 && fcc_error && fcc_observer && fcc_control;i++) {
        if (i) delay_for_interval(CORAL_FCC_RETRY_MS,NSEC_PER_MSEC);
        hakios_spmi_lock();
        const char *e=hakios_spmi_read(fcc_observer,6,&state,1);
        fcc_error=e ? 2 : coral_fcc_update(&bus,ceiling,&setting,&fcc_changes);
        // USBIN in use from a valid source, POWER_PATH_STATUS 0x110b.
        uint8_t path=0;
        if (!e && power_observer && !hakios_spmi_read(power_observer,0x0b,&path,1))
            power_bits=1u|((path&0x11)==0x11 ? 2u : 0)|(state&7u)<<8;
        else power_bits=0;
        hakios_spmi_unlock();
    }
    if (!fcc_error && !ceiling) fcc_stopped=true;
    uint32_t v=setting | ((state&7u)<<8) | (fcc_level<<12) |
        ((fcc_changes&255)<<16) | (fcc_error<<24);
    __atomic_store_n(&fcc_status,v,__ATOMIC_RELEASE);
    // Charging without a verified limit must not go on.
    if (fcc_error) {
        char text[24];
        coral_guard_label(text,&(struct coral_guard_state){.fcc=v});
        coral_guard_reset(text);
    }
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

static void skin_poll(bool slow,int cell100,unsigned mv)
{
    static const struct coral_adc_bus bus={skin_read,skin_command,skin_pause};
    static unsigned peak,samples;
    unsigned code=0;
    int mc=0;
    skin_error=coral_skin_next(&bus,&skin_loan,skin_error,&code,&mc);
    if (!skin_error && (mc<0 || mc>125000)) skin_error=SKIN_RANGE;
    if (!skin_error) {
        ++samples;
        if ((unsigned)mc>peak) peak=(unsigned)mc;
        skin_flags=coral_skin_tick(skin_flags,mc,slow);
        if (mc>=CORAL_SKIN_SHUTDOWN) { coral_thermal_off(); return; }
        if (slow) fcc_poll(mc,cell100,mv);
    }
    uint64_t snapshot=(uint64_t)skin_error<<60 | (uint64_t)(samples&1023)<<50 |
        (uint64_t)(skin_flags&63)<<44 | (uint64_t)(code&65535)<<28 |
        (uint64_t)(peak/10)<<14 | (skin_error ? 0u : (unsigned)mc/10);
    __atomic_store_n(&skin_reading,snapshot,__ATOMIC_RELEASE);
}
