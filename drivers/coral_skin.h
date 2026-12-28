// SPDX-License-Identifier: MIT
// Pixel 4 XL PM8150L AMUX_THM2_PU2. ADC5 ratiometric conversion, 1:1.
// The table is the 100k NTC characteristic at the 1.875 V reference.
#pragma once
#include <stdint.h>
#include <stdbool.h>

static inline bool coral_skin_temperature(unsigned code,int *mc)
{
    // 5 degree steps, from -40 through 125 C, in millivolts.
    static const uint16_t mv[]={1831,1814,1791,1761,1723,1675,1616,1545,1463,
        1370,1268,1160,1049,937,828,726,630,544,467,399,340,290,247,209,179,
        153,130,112,96,82,71,62,53,46};
    if (!mc || !code || code>0x7fff) return false;
    unsigned uv=(unsigned)((uint64_t)code*1875000/0x70e4);
    for (unsigned i=1;i<sizeof(mv)/sizeof(*mv);i++) {
        unsigned hi=mv[i-1]*1000u,lo=mv[i]*1000u;
        if (uv<=hi && uv>=lo) {
            *mc=-40000+5000*(int)(i-1)+(int)((hi-uv)*5000/(hi-lo));
            return true;
        }
    }
    return false;
}

// Independent hysteresis per threshold, including simultaneous crossings.
static inline unsigned coral_skin_steps(unsigned flags,int mc)
{
    static const int trip[]={40000,42000,44000,46000,47000,48000};
    static const int clear[]={39000,41000,43000,44000,46000,47000};
    for (unsigned i=0;i<6;i++) {
        if (mc>=trip[i]) flags|=1u<<i;
        else if (mc<=clear[i]) flags&=~(1u<<i);
    }
    return flags&63;
}

// CPU ceilings from the phone's normal-mode engine, kHz. A zero means
// this input has no additional ceiling. Never raise a requested clock.
static inline unsigned coral_skin_cap(unsigned flags,unsigned group)
{
    if (group==0 && (flags&56)) return flags&32 ? 672000 : 940800;
    if (group!=2) return 0;
    return flags&32 ? 825600 : flags&24 ? 1056000 : flags&4 ? 1401600 :
           flags&2 ? 1804800 : flags&1 ? 2131200 : 0;
}

// Normal-mode wired FCC vote. State zero contributes no vote. At the
// fourth step Android stops charging. This port returns to Android.
static inline unsigned coral_fcc_level(unsigned level,int mc)
{
    static const int onset[]={39000,41000,43000,48000};
    static const int clear[]={38000,40000,42000,46000};
    if (level>4 || mc<0 || mc>=48000) return 4;
    while (level<4 && mc>=onset[level]) ++level;
    while (level && mc<=clear[level-1]) --level;
    return level;
}

// Match chg_update_charger() before SM8150's 50 mA conversion. The Coral
// tree supplies 25 parts per thousand of headroom. Apply this only to
// the new thermal vote, never repeatedly to the inherited hardware value.
// A zero return here means leave the hardware alone.
static inline unsigned coral_fcc_reduction(unsigned level,unsigned present)
{
    static const unsigned ua[]={0,1850000,925000,500000};
    if (!level || level>=4 || !present) return 0;
    unsigned limit=(ua[level]/1000)*(1000-25)/50000;
    return present>limit ? limit : 0;
}

// Call under the SPMI lock. Only a stable initial value can be lowered.
// Never retry a write with an unknown outcome or report an unverified change.
struct coral_fcc_bus {
    bool (*read_limit)(uint8_t *value);
    bool (*lower_limit)(uint8_t value);
};

static inline unsigned coral_fcc_update(const struct coral_fcc_bus *bus,unsigned level,
                                        uint8_t *setting,unsigned *changes)
{
    uint8_t check=0;
    if (!bus->read_limit(setting)) return 2;
    unsigned lower=coral_fcc_reduction(level,*setting);
    if (!lower) return 0;
    if (!bus->read_limit(&check) || check!=*setting || lower>=check ||
        !bus->lower_limit((uint8_t)lower) ||
        !bus->read_limit(&check) || check!=lower) return 3;
    *setting=check;
    ++*changes;
    return 0;
}

enum { SKIN_OK,SKIN_TREE,SKIN_ROUTE,SKIN_OWNER,SKIN_READ,SKIN_BUSY,SKIN_CONFIG,
       SKIN_REQUEST,SKIN_TIMEOUT,SKIN_CHANGED,SKIN_RANGE,SKIN_RESTORE };

struct coral_adc_bus {
    bool (*read)(unsigned offset,uint8_t *data,unsigned n);
    bool (*write)(unsigned offset,uint8_t byte);
    void (*pause)(void);
};

// No interrupt programming or thermal-monitor changes. Control belongs
// only to this ADC's user peripheral. Save the selector and restore the
// previous idle settings after completion, including on bad readings.
static inline unsigned coral_skin_sample(const struct coral_adc_bus *bus,unsigned *code,int *mc)
{
    uint8_t saved[5],check[5],status,raw[2];
    *code=0;
    if (!bus->read(8,&status,1)) return SKIN_READ;
    if (status&2) return SKIN_BUSY;
    if (!bus->read(0x42,saved,5)) return SKIN_READ;
    uint8_t config[5]={(uint8_t)((saved[0]&0x83)|0x18),(uint8_t)(saved[1]&0xf8),
                       0x4e,(uint8_t)((saved[3]&0xf0)|2),(uint8_t)(saved[4]|0x80)};
    unsigned result=SKIN_CONFIG;
    for (unsigned i=0;i<5;i++)
        if (config[i]!=saved[i] && !bus->write(0x42+i,config[i])) goto restore;
    if (!bus->read(0x42,check,5)) goto restore;
    for (unsigned i=0;i<5;i++) if (check[i]!=config[i]) goto restore;
    if (!bus->write(0x47,0x80)) return SKIN_REQUEST;
    for (unsigned poll=0;poll<10;poll++) {
        bus->pause();
        if (!bus->read(8,&status,1)) return SKIN_READ;
        if (status&0x80) return SKIN_READ;
        if ((status&3)!=1) continue;
        if (!bus->read(0x42,check,5)) return SKIN_READ;
        for (unsigned i=0;i<4;i++) if (check[i]!=config[i]) return SKIN_CHANGED;
        result=SKIN_READ;
        if (bus->read(0x50,raw,2)) {
            *code=(unsigned)raw[0]|((unsigned)raw[1]<<8);
            result=coral_skin_temperature(*code,mc) ? SKIN_OK : SKIN_RANGE;
        }
        goto restore;
    }
    return SKIN_TIMEOUT;
restore:
    if (!bus->read(8,&status,1) || (status&2)) return SKIN_RESTORE;
    for (unsigned i=5;i>0;i--) {
        unsigned j=i-1;
        if (config[j]!=saved[j] && !bus->write(0x42+j,saved[j])) return SKIN_RESTORE;
    }
    if (!bus->read(0x42,check,5)) return SKIN_RESTORE;
    for (unsigned i=0;i<5;i++) if (check[i]!=saved[i]) return SKIN_RESTORE;
    return result;
}

// BUSY is detected before this driver touches the selector. A foreign
// conversion can finish between polls. Never retry an ambiguous command,
// timeout, ownership loss or failed restoration as if it were an idle ADC.
static inline unsigned coral_skin_next(const struct coral_adc_bus *bus,unsigned previous,
                                       unsigned *raw,int *mc)
{
    *raw=0;
    *mc=0;
    if (previous!=SKIN_OK && previous!=SKIN_BUSY) return previous;
    return coral_skin_sample(bus,raw,mc);
}
