// SPDX-License-Identifier: APSL-2.0
// Adapted 2026-12-26 from ios-flame patch 0062 (see NOTICE.md).
// Private to coral_fts.c. No general-purpose regulator interface.
#pragma once

enum {
    TCS_STRIDE = 0x2a0, TCS_CMD_STRIDE = 20,
    TCS_IRQ_EN = 0, TCS_IRQ_STATUS = 4, TCS_IRQ_CLEAR = 8,
    TCS_WAIT = 0x10, TCS_CONTROL = 0x14, TCS_IDLE = 0x18, TCS_ENABLE = 0x1c,
    TCS_MSG = 0x30, TCS_ADDR = 0x34, TCS_DATA = 0x38, TCS_RESULT = 0x3c,
    TCS_ARM = 1u << 16, TCS_START = 1u << 24,
    TCS_ACK = 0x10108, TCS_ISSUED_COMPLETE = 0x10100,
};

static uint32_t tcs_read(unsigned off)
{
    return read32(ft.rsc,CORAL_TCS+off);
}

static bool tcs_sync(unsigned off, uint32_t value)
{
    write32(ft.rsc,CORAL_TCS+off,value);
    for (unsigned i=0; i<1000; ++i) {
        if (tcs_read(off)==value) return true;
        delay(1);
    }
    return false;
}

static bool tcs_empty(unsigned slot)
{
    unsigned base=slot*TCS_STRIDE;
    return tcs_read(base+TCS_IDLE)==1 && !tcs_read(base+TCS_CONTROL) &&
           !tcs_read(base+TCS_ENABLE) && !tcs_read(base+TCS_WAIT) &&
           !(tcs_read(TCS_IRQ_STATUS)&(1u<<slot));
}

// Only the two ACTIVE slots belong to this request path. Never use a
// SLEEP/WAKE/CONTROL slot, even if it looks idle. Check BOTH addresses
// before requesting either rail to avoid starting a conflicting sequence.
static unsigned tcs_choose(void)
{
    unsigned chosen=2;
    for (unsigned t=0; t<2; ++t) {
        unsigned base=t*TCS_STRIDE;
        uint32_t mask=tcs_read(base+TCS_ENABLE);
        if (mask>>16) return 2;
        for (unsigned c=0; c<16; ++c) {
            if (!(mask & (1u<<c))) continue;
            uint32_t a=tcs_read(base+TCS_ADDR+c*TCS_CMD_STRIDE)&~15u;
            if (a==0xfffffff0 || a==ft.rails.digital || a==ft.rails.analog) return 2;
        }
        if (chosen==2 && tcs_empty(t)) chosen=t;
    }
    return chosen;
}

static bool tcs_complete(unsigned base, uint32_t bit)
{
    bool progress=false;
    for (unsigned us=0; us<50000; ++us) {
        uint32_t irq=tcs_read(TCS_IRQ_STATUS), idle=tcs_read(base+TCS_IDLE);
        if (irq==0xffffffff || idle>1) return false;
        bool complete=true;
        for (unsigned c=0; c<3; ++c) {
            uint32_t v=tcs_read(base+TCS_RESULT+c*TCS_CMD_STRIDE);
            if (v==0xffffffff) return false;
            if ((v & TCS_ISSUED_COMPLETE)!=TCS_ISSUED_COMPLETE) complete=false;
        }
        // A completion from an earlier boot is insufficient.
        if (!idle || !complete) progress=true;
        if (idle && complete && (progress || (irq&bit))) return true;
        delay(1);
    }
    return false;
}

static bool tcs_restore_irq(uint32_t bit, uint32_t saved)
{
    uint32_t current=tcs_read(TCS_IRQ_EN);
    return current!=0xffffffff && tcs_sync(TCS_IRQ_EN,(current&~bit)|(saved&bit));
}

// Called with the board RPMh mutex held. Voltage in mV, PMIC5 LDO HPM,
// then enable. These are the only two allowed requests. On an uncertain
// transaction we leave the slot quarantined and never send another.
static unsigned tcs_request(bool analog)
{
    if (ft.rails.digital!=0x42100 || ft.rails.analog!=0x41300 ||
        ft.report.rails!=(analog ? 1u : 0u)) return 40;
    unsigned slot=tcs_choose();
    if (slot>=2) return 41;
    unsigned base=slot*TCS_STRIDE, bit=1u<<slot;
    uint32_t saved=tcs_read(TCS_IRQ_EN);
    if (saved==0xffffffff || !tcs_empty(slot)) return 42;
    if (!tcs_sync(TCS_IRQ_EN,saved & ~bit)) return 43;
    if (!tcs_empty(slot)) {
        return tcs_restore_irq(bit,saved) ? 44 : 45;
    }
    uint32_t addr=analog ? ft.rails.analog : ft.rails.digital;
    const uint32_t msg[3][3]={
        {TCS_ACK,addr,analog ? 2856u : 1800u},
        {TCS_ACK,addr+8,7},
        {TCS_ACK,addr+4,1},
    };
    uint32_t old[3][3];
    for (unsigned c=0; c<3; ++c) {
        unsigned cmd=base+c*TCS_CMD_STRIDE+TCS_MSG;
        for (unsigned w=0; w<3; ++w) {
            old[c][w]=tcs_read(cmd+w*4);
            if (old[c][w]==0xffffffff) return tcs_restore_irq(bit,saved) ? 46 : 45;
        }
    }
    for (unsigned c=0; c<3; ++c) {
        for (unsigned w=0; w<3; ++w) {
            if (!tcs_sync(base+c*TCS_CMD_STRIDE+TCS_MSG+w*4,msg[c][w])) return 47;
        }
    }
    if (!tcs_sync(base+TCS_WAIT,7) || !tcs_sync(base+TCS_ENABLE,7) ||
        !tcs_sync(base+TCS_CONTROL,0) || !tcs_sync(base+TCS_CONTROL,TCS_ARM) ||
        (tcs_read(TCS_IRQ_STATUS)&bit)) return 48;
    write32(ft.rsc,CORAL_TCS+base+TCS_CONTROL,TCS_ARM|TCS_START);
    if (!tcs_complete(base,bit)) return 49;
    if (!tcs_sync(base+TCS_CONTROL,TCS_ARM) || !tcs_sync(base+TCS_CONTROL,0) ||
        !tcs_sync(base+TCS_ENABLE,0) || !tcs_sync(base+TCS_WAIT,0)) return 50;
    write32(ft.rsc,CORAL_TCS+TCS_IRQ_CLEAR,bit);
    if (!tcs_empty(slot)) return 51;
    for (unsigned c=0; c<3; ++c) {
        for (unsigned w=0; w<3; ++w) {
            if (!tcs_sync(base+c*TCS_CMD_STRIDE+TCS_MSG+w*4,old[c][w])) return 52;
        }
    }
    if (!tcs_restore_irq(bit,saved)) return 53;
    ft.report.rails++;
    return 0;
}
