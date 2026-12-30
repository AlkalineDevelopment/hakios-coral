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

struct coral_tcs {
    uintptr_t rsc;
    struct coral_rails rails;
    bool isens;
    unsigned completed;
};

// Serialized by the board RPMh mutex. A timeout or an ambiguous
// completion quarantines the transaction path for both consumers.
static bool tcs_quarantined;
static uint32_t tcs_read(const struct coral_tcs *p,unsigned off)
{
    return read32(p->rsc,CORAL_TCS+off);
}

static bool tcs_sync(const struct coral_tcs *p,unsigned off, uint32_t value)
{
    write32(p->rsc,CORAL_TCS+off,value);
    for (unsigned i=0; i<1000; ++i) {
        if (tcs_read(p,off)==value) return true;
        delay(1);
    }
    return false;
}

static bool tcs_empty(const struct coral_tcs *p,unsigned slot)
{
    unsigned base=slot*TCS_STRIDE;
    return tcs_read(p,base+TCS_IDLE)==1 && !tcs_read(p,base+TCS_CONTROL) &&
           !tcs_read(p,base+TCS_ENABLE) && !tcs_read(p,base+TCS_WAIT) &&
           !(tcs_read(p,TCS_IRQ_STATUS)&(1u<<slot));
}

// Only the two ACTIVE slots belong to this request path. Never use a
// SLEEP/WAKE/CONTROL slot, even if it looks idle. Check BOTH addresses
// before requesting either rail to avoid starting a conflicting sequence.
// A regulator owns 16 bytes of addresses, a bus clock manager its own word.
static unsigned tcs_choose(const struct coral_tcs *p,const uint32_t *busy,unsigned count,uint32_t own)
{
    unsigned chosen=2;
    for (unsigned t=0; t<2; ++t) {
        unsigned base=t*TCS_STRIDE;
        uint32_t mask=tcs_read(p,base+TCS_ENABLE);
        if (mask>>16) return 2;
        for (unsigned c=0; c<16; ++c) {
            if (!(mask & (1u<<c))) continue;
            uint32_t a=tcs_read(p,base+TCS_ADDR+c*TCS_CMD_STRIDE);
            if (a==UINT32_MAX) return 2;
            for (unsigned i=0;i<count;i++) if ((a&own)==(busy[i]&own)) return 2;
        }
        if (chosen==2 && tcs_empty(p,t)) chosen=t;
    }
    return chosen;
}

// A request that has begun is not idle, or one of its three is not complete yet.
static bool tcs_under_way(const struct coral_tcs *p,unsigned base)
{
    if (tcs_read(p,base+TCS_IDLE)==0) return true;
    for (unsigned c=0; c<3; ++c) {
        uint32_t v=tcs_read(p,base+TCS_RESULT+c*TCS_CMD_STRIDE);
        if (v!=0xffffffff && (v & TCS_ISSUED_COMPLETE)!=TCS_ISSUED_COMPLETE) return true;
    }
    return false;
}

static bool tcs_complete(const struct coral_tcs *p,unsigned base, uint32_t bit, bool progress)
{
    for (unsigned us=0; us<50000; ++us) {
        uint32_t irq=tcs_read(p,TCS_IRQ_STATUS), idle=tcs_read(p,base+TCS_IDLE);
        if (irq==0xffffffff || idle>1) return false;
        bool complete=true;
        for (unsigned c=0; c<3; ++c) {
            uint32_t v=tcs_read(p,base+TCS_RESULT+c*TCS_CMD_STRIDE);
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

static bool tcs_restore_irq(const struct coral_tcs *p,uint32_t bit, uint32_t saved)
{
    uint32_t current=tcs_read(p,TCS_IRQ_EN);
    return current!=0xffffffff && tcs_sync(p,TCS_IRQ_EN,(current&~bit)|(saved&bit));
}

// Three commands in one empty ACTIVE slot, acknowledged by the hardware. The
// slot goes back exactly as it was found.
static unsigned tcs_send(const struct coral_tcs *p,const uint32_t msg[3][3],
                         const uint32_t *busy,unsigned count,uint32_t own)
{
    if (!p->rsc || tcs_quarantined) return 40;
    unsigned slot=tcs_choose(p,busy,count,own);
    if (slot>=2) return 41;
    unsigned base=slot*TCS_STRIDE, bit=1u<<slot;
    uint32_t saved=tcs_read(p,TCS_IRQ_EN);
    if (saved==0xffffffff || !tcs_empty(p,slot)) return 42;
    tcs_quarantined=true;
    if (!tcs_sync(p,TCS_IRQ_EN,saved & ~bit)) return 43;
    if (!tcs_empty(p,slot)) {
        return tcs_restore_irq(p,bit,saved) ? 44 : 45;
    }
    uint32_t old[3][3];
    for (unsigned c=0; c<3; ++c) {
        unsigned cmd=base+c*TCS_CMD_STRIDE+TCS_MSG;
        for (unsigned w=0; w<3; ++w) {
            old[c][w]=tcs_read(p,cmd+w*4);
            if (old[c][w]==0xffffffff) return tcs_restore_irq(p,bit,saved) ? 46 : 45;
        }
    }
    for (unsigned c=0; c<3; ++c) {
        for (unsigned w=0; w<3; ++w) {
            if (!tcs_sync(p,base+c*TCS_CMD_STRIDE+TCS_MSG+w*4,msg[c][w])) return 47;
        }
    }
    if (!tcs_sync(p,base+TCS_WAIT,7) || !tcs_sync(p,base+TCS_ENABLE,7) ||
        !tcs_sync(p,base+TCS_CONTROL,0) || !tcs_sync(p,base+TCS_CONTROL,TCS_ARM) ||
        (tcs_read(p,TCS_IRQ_STATUS)&bit)) return 48;
    // It takes some ten microseconds, and with its interrupt off only this shows afterwards that
    // it ran. A thread that was interrupted between the two came back to a finished request, took
    // it for one that never began, and nothing was sent any more until the next start: the RAM
    // stayed at 451 MHz (runs 239 and 252).
    bool allowed=ml_set_interrupts_enabled(false),begun=false;
    write32(p->rsc,CORAL_TCS+base+TCS_CONTROL,TCS_ARM|TCS_START);
    for (unsigned i=0; i<8 && !begun; ++i) {
        begun=tcs_under_way(p,base);
        if (!begun) delay(1);
    }
    (void)ml_set_interrupts_enabled(allowed);
    if (!tcs_complete(p,base,bit,begun)) return 49;
    if (!tcs_sync(p,base+TCS_CONTROL,TCS_ARM) || !tcs_sync(p,base+TCS_CONTROL,0) ||
        !tcs_sync(p,base+TCS_ENABLE,0) || !tcs_sync(p,base+TCS_WAIT,0)) return 50;
    write32(p->rsc,CORAL_TCS+TCS_IRQ_CLEAR,bit);
    if (!tcs_empty(p,slot)) return 51;
    for (unsigned c=0; c<3; ++c) {
        for (unsigned w=0; w<3; ++w) {
            if (!tcs_sync(p,base+c*TCS_CMD_STRIDE+TCS_MSG+w*4,old[c][w])) return 52;
        }
    }
    if (!tcs_restore_irq(p,bit,saved)) return 53;
    tcs_quarantined=false;
    return 0;
}

// Voltage in mV, PMIC5 LDO HPM, then enable. No sleep or wake votes.
// The ISENS pair is ordered 1.8 V then 0.88 V as in msm_lmh_dcvs.c.
static unsigned tcs_request(struct coral_tcs *p)
{
    if (!p->rsc || tcs_quarantined || p->completed>=2 ||
        !p->rails.digital || !p->rails.analog || p->rails.digital==p->rails.analog ||
        (!p->isens && (p->rails.digital!=0x42100 || p->rails.analog!=0x41300))) return 40;
    bool second=p->completed==1;
    uint32_t addr=second ? p->rails.analog : p->rails.digital;
    uint32_t mv=p->isens ? (second ? 880u : 1800u) : (second ? 2856u : 1800u);
    const uint32_t msg[3][3]={{TCS_ACK,addr,mv},{TCS_ACK,addr+8,7},{TCS_ACK,addr+4,1}};
    const uint32_t busy[2]={p->rails.digital,p->rails.analog};
    unsigned rc=tcs_send(p,msg,busy,2,~15u);
    if (!rc) p->completed++;
    return rc;
}
