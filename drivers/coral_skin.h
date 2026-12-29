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

// First three CPU7 loops and FCC run every 2 s. The high skin monitor
// runs every second, so keep the other three latches between samples.
static inline unsigned coral_skin_tick(unsigned flags,int mc,bool slow)
{
    unsigned next=coral_skin_steps(flags,mc);
    return slow ? next : ((flags&7)|(next&56));
}

// Normal-mode wired FCC vote. State zero contributes no vote.
static inline unsigned coral_fcc_level(unsigned level,int mc)
{
    static const int onset[]={39000,41000,43000,48000};
    static const int clear[]={38000,40000,42000,46000};
    if (level>4 || mc<0 || mc>=48000) return 4;
    while (level<4 && mc>=onset[level]) ++level;
    while (level && mc<=clear[level-1]) --level;
    return level;
}

// The installed Coral pack reports 3712 mAh design capacity. Use the
// floral temperature table and Google's initial voltage-tier selection.
// This is a ceiling only. It cannot raise, resume or set float voltage.
static inline unsigned coral_fcc_ceiling(unsigned level,int cell100,unsigned mv)
{
    static const unsigned ua[]={3700000,1850000,925000,500000};
    static const unsigned percent[][3]={{30,10,0},{50,30,30},{100,70,50},
                                         {80,50,50},{50,50,0},{30,0,0}};
    if (level>=4 || cell100<0 || cell100>=5500 || mv<2000 || mv>4400) return 0;
    unsigned row=cell100<1000 ? 0 : cell100<2000 ? 1 : cell100<4200 ? 2 :
                 cell100<4600 ? 3 : cell100<4800 ? 4 : 5;
    unsigned tier=mv>4225 ? 2 : mv>4125 ? 1 : 0;
    unsigned target=percent[row][tier]*3712u*10u;
    target=((target+12500)/25000)*25000;
    if (target>ua[level]) target=ua[level];
    return (target/1000)*(1000-25)/50000;
}

// Call under the SPMI lock. Only a stable initial value can be lowered.
// A second pass is safe. It reads the register first, so a write whose
// result was lost is settled before another one. Never raise a setting.
struct coral_fcc_bus {
    bool (*read_limit)(uint8_t *value);
    bool (*lower_limit)(uint8_t value);
    bool (*read_command)(uint8_t *value);
    bool (*disable)(uint8_t value);
};

static inline unsigned coral_fcc_update(const struct coral_fcc_bus *bus,unsigned ceiling,
                                        uint8_t *setting,unsigned *changes)
{
    uint8_t check=0;
    if (!ceiling) {
        uint8_t cmd;
        *setting=0;
        if (!bus->read_command(&cmd)) return 4;
        if (!(cmd&1)) return 0;
        if (!bus->read_command(&check) || check!=cmd ||
            !bus->disable((uint8_t)(cmd&~1u)) ||
            !bus->read_command(&check) || check!=(cmd&~1u)) return 5;
        ++*changes;
        return 0;
    }
    if (!bus->read_limit(setting)) return 2;
    if (*setting<=ceiling) return 0;
    unsigned lower=ceiling;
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

// The previous owner's selector, held from the first write until it reads
// back again. An attempt that stops in between leaves the loan active.
struct coral_skin_loan {
    uint8_t saved[5],config[5];
    bool active;
};

static inline unsigned coral_skin_return(const struct coral_adc_bus *bus,struct coral_skin_loan *loan)
{
    uint8_t status,check[5];
    if (!bus->read(8,&status,1) || (status&2)) return SKIN_RESTORE;
    for (unsigned i=5;i>0;i--) {
        unsigned j=i-1;
        if (loan->config[j]!=loan->saved[j] && !bus->write(0x42+j,loan->saved[j])) return SKIN_RESTORE;
    }
    if (!bus->read(0x42,check,5)) return SKIN_RESTORE;
    for (unsigned i=0;i<5;i++) if (check[i]!=loan->saved[i]) return SKIN_RESTORE;
    loan->active=false;
    return SKIN_OK;
}

// No interrupt programming or thermal-monitor changes. Control belongs
// only to this ADC's user peripheral. Save the selector and restore the
// previous idle settings after completion, including on bad readings.
static inline unsigned coral_skin_sample(const struct coral_adc_bus *bus,struct coral_skin_loan *loan,
                                         unsigned *code,int *mc)
{
    uint8_t check[5],status,raw[2];
    unsigned result;
    *code=0;
    if (!bus->read(8,&status,1)) return SKIN_READ;
    if (status&2) return SKIN_BUSY;
    if (loan->active) {
        // The conversion of an interrupted attempt is over. Every byte must
        // be ours or the owner's. The ADC may clear its own enable bit.
        if (!bus->read(0x42,check,5)) return SKIN_READ;
        for (unsigned i=0;i<5;i++) {
            unsigned mask=i==4 ? 0x7f : 0xff;
            if (((check[i]^loan->saved[i])&mask) && ((check[i]^loan->config[i])&mask))
                return SKIN_CHANGED;
        }
        if ((result=coral_skin_return(bus,loan))) return result;
    }
    if (!bus->read(0x42,loan->saved,5)) return SKIN_READ;
    const uint8_t *saved=loan->saved;
    uint8_t *config=loan->config;
    config[0]=(uint8_t)((saved[0]&0x83)|0x18);
    config[1]=(uint8_t)(saved[1]&0xf8);
    config[2]=0x4e;
    config[3]=(uint8_t)((saved[3]&0xf0)|2);
    config[4]=(uint8_t)(saved[4]|0x80);
    loan->active=true;
    result=SKIN_CONFIG;
    for (unsigned i=0;i<5;i++)
        if (config[i]!=saved[i] && !bus->write(0x42+i,config[i])) goto restore;
    if (!bus->read(0x42,check,5)) goto restore;
    for (unsigned i=0;i<5;i++) if (check[i]!=config[i]) goto restore;
    if (!bus->write(0x47,0x80)) return SKIN_REQUEST;
    // A lost status read costs one poll, not the conversion.
    for (unsigned poll=0;poll<10;poll++) {
        bus->pause();
        if (!bus->read(8,&status,1)) continue;
        if (status&0x80) return SKIN_READ;
        if ((status&3)!=1 || !bus->read(0x42,check,5)) continue;
        for (unsigned i=0;i<4;i++) if (check[i]!=config[i]) return SKIN_CHANGED;
        result=SKIN_READ;
        if (bus->read(0x50,raw,2)) {
            *code=(unsigned)raw[0]|((unsigned)raw[1]<<8);
            result=coral_skin_temperature(*code,mc) ? SKIN_OK : SKIN_RANGE;
        }
        goto restore;
    }
    return SKIN_TIMEOUT;
restore:;
    unsigned rc=coral_skin_return(bus,loan);
    return rc ? rc : result;
}

// Wrong hardware, a lost selector and an impossible temperature are final.
// The rest can pass. coral_skin_sample never starts a conversion over one
// still in flight and gives a borrowed selector back before anything else.
static inline bool coral_skin_transient(unsigned error)
{
    return error==SKIN_BUSY || error==SKIN_READ || error==SKIN_CONFIG ||
        error==SKIN_REQUEST || error==SKIN_TIMEOUT || error==SKIN_RESTORE;
}

// One failed reading is repeated after a wait longer than a conversion.
// Only a second failure is reported. The next second starts afresh.
enum { CORAL_SKIN_RETRY_MS=20 };
static inline unsigned coral_skin_next(const struct coral_adc_bus *bus,struct coral_skin_loan *loan,
                                       unsigned previous,unsigned *raw,int *mc)
{
    *raw=0;
    *mc=0;
    if (previous!=SKIN_OK && !coral_skin_transient(previous)) return previous;
    unsigned result=coral_skin_sample(bus,loan,raw,mc);
    if (!coral_skin_transient(result)) return result;
    for (unsigned i=0;i<CORAL_SKIN_RETRY_MS;i++) bus->pause();
    return coral_skin_sample(bus,loan,raw,mc);
}
