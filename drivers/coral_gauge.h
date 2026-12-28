// SPDX-License-Identifier: APSL-2.0
// Pixel 4 XL SE7. See the Google kernel and Maxim references in docs/relay.md.
// Only register-address reads at 0x36. No gauge configuration, flash, alert
// clearing, charging commands or access to the second (NVRAM) address.
#pragma once
#include "geni_i2c.h"

struct coral_gauge_bus {
    vm_offset_t gcc, south, se7;
};

struct coral_gauge_sample {
    unsigned detail;
    int centigrade100;
    unsigned mv, percent;
};

enum coral_gauge_code {
    FG_OK, FG_UNMAPPED, FG_PINS, FG_LINES, FG_VOTES, FG_DFS, FG_CLOCK,
    FG_PROTOCOL, FG_FIFO, FG_BUSY, FG_SETUP, FG_MUX, FG_READ, FG_MODEL,
    FG_STATUS, FG_RANGE, FG_RESTORE
};

static inline bool coral_gauge_word(struct hakios_geni_i2c *bus, uint8_t reg, uint16_t *word)
{
    const struct hakios_geni_se *se=&bus->se;
    struct hakios_geni_i2c_msg pointer={0x36,false,&reg,1};
    if (!bus->timing || (rd(se->base+GENI_SE_STATUS)&0x1001) ||
        hakios_geni_i2c_one(bus,&pointer,false)) return false;
    // A one-byte short read takes as many FIFO words as a two-byte
    // response. Check the LAST and valid-byte fields before using it.
    wr(se->base+GENI_I2C_RX_TRANS_LEN,2);
    wr(se->base+GENI_SE_M_CMD0,(GENI_I2C_READ<<27)|(0x36u<<9));
    for (unsigned i=0; i<200; ++i) {
        uint32_t irq=rd(se->base+GENI_SE_M_IRQ_STATUS);
        if (irq&(GENI_I2C_ERRORS|GENI_SE_M_ERRORS)) break;
        if (irq&GENI_SE_M_CMD_DONE) {
            uint32_t fifo=rd(se->base+GENI_SE_RX_FIFO_STATUS);
            if ((fifo&0xf1ffffffu)!=0xa0000001u) break;
            *word=(uint16_t)rd(se->base+GENI_SE_RX_FIFO);
            wr(se->base+GENI_SE_M_IRQ_CLEAR,irq);
            return true;
        }
        spin_us(10);
    }
    (void)hakios_geni_se_cancel(se);
    return false;
}

static inline unsigned coral_gauge_measure(struct hakios_geni_i2c *bus,
                                           struct coral_gauge_sample *s)
{
    uint16_t model, status, voltage, temp, charge, again;
    s->detail=0x21;
    if (!coral_gauge_word(bus,0x21,&model)) return FG_READ;
    // Only single-cell parts. Google selects the register map using the
    // revision field. Leave unrecognized versions entirely alone.
    bool newer=(model>>4)>=0x404 && (model>>4)<=0x406;
    // Coral run 67 returned 0x1101. Use Google's MAX1720x register
    // selection for this ID, without accepting every unknown revision.
    bool older=model==0x1101 || model==0x4011 || model==0x4031;
    if ((model&15)!=1 || (!newer && !older)) {
        s->detail=model;
        return FG_MODEL;
    }
    s->detail=0;
    if (!coral_gauge_word(bus,0,&status)) return FG_READ;
    if (status&0x0a) { s->detail=status; return FG_STATUS; } // reset or battery absent
    s->detail=newer ? 0x1b : 0x08;
    if (!coral_gauge_word(bus,(uint8_t)s->detail,&temp)) return FG_READ;
    s->detail=newer ? 0x1a : 0x09;
    if (!coral_gauge_word(bus,(uint8_t)s->detail,&voltage)) return FG_READ;
    s->detail=6;
    if (!coral_gauge_word(bus,6,&charge)) return FG_READ;
    s->detail=0;
    if (!coral_gauge_word(bus,0,&again)) return FG_READ;
    if (again&0x0a) { s->detail=again; return FG_STATUS; }
    int t=(int16_t)temp*100/256;
    unsigned mv=(unsigned)voltage*5/64;
    // The Pixel driver reads the integer byte of RepSOC. Testing the
    // whole Q8.8 word against 100 << 8 rejects every fractional low
    // byte when the integer capacity is already 100.
    unsigned percent=charge>>8;
    if (t < -4000 || t>10000) { s->detail=newer ? 0x1b : 0x08; return FG_RANGE; }
    if (mv<2000 || mv>5000) { s->detail=newer ? 0x1a : 0x09; return FG_RANGE; }
    if (percent>100) { s->detail=6; return FG_RANGE; }
    s->centigrade100=t;
    s->mv=mv;
    s->percent=percent;
    return FG_OK;
}

static inline unsigned coral_gauge_poll(const struct coral_gauge_bus *port,
                                        struct coral_gauge_sample *s)
{
    *s=(struct coral_gauge_sample){0};
    if (!port->gcc || !port->south || !port->se7) return FG_UNMAPPED;
    vm_offset_t pins[2]={port->south+98*4096,port->south+99*4096};
    uint32_t previous[2]={rd(pins[0]),rd(pins[1])};
    for (unsigned i=0; i<2; i++) {
        // TLMM GPIO98/99, drive 2 mA, output disabled. Direct ABL keeps
        // QUP7 selected (mux 1 << 2) with pull-ups (3). Preserve that mux
        // and bias. The relay instead leaves GPIO inputs or plain QUP7.
        uint32_t config=previous[i]&0x3ff;
        if (config!=0 && config!=3 && config!=4 && config!=7) {
            s->detail=config;
            return FG_PINS;
        }
        if (!(rd(pins[i]+4)&1)) { s->detail=98+i; return FG_LINES; }
    }
    vm_offset_t vote=port->gcc+0x5200c;
    const uint32_t wrapper=15u<<6, engine=1u<<17;
    uint32_t before=rd(vote);
    if (before==UINT32_MAX || (before&wrapper)!=wrapper) {
        s->detail=(before&wrapper)|((before&engine)>>2);
        return FG_VOTES;
    }
    // The relay can leave SE7 enabled. Check the branch and sequencer
    // in either case. Never write the vote register for an inherited clock.
    bool requested=!(before&engine);
    uint32_t dfs=rd(port->gcc+0x179ac);
    if (dfs!=0x21) { s->detail=dfs&0xffff; return FG_DFS; }
    struct hakios_geni_i2c bus={
        .se={.name="coral-se7",.base=port->se7}, .source_hz=19200000, .clock_select=0
    };
    bool changed[2]={false,false};
    unsigned code=FG_CLOCK;
    if (requested) wr(vote,before|engine);
    if (rd(vote)!=(before|engine)) goto restore;
    static const unsigned branches[]={0x17004,0x17008,0x17994};
    for (unsigned i=0; i<3; ++i) {
        unsigned wait=0;
        for (; wait<2000; ++wait) {
            uint32_t v=rd(port->gcc+branches[i]);
            if (v!=UINT32_MAX && (!(v>>31) || (i==1 && (v&2)))) break;
            spin_us(1);
        }
        if (wait==2000) { s->detail=i+1; goto restore; }
    }
    // No SE accesses before all clock votes have taken effect.
    s->detail=rd(port->se7+GENI_SE_FW_REVISION_RO)&0xffff;
    if ((s->detail>>8)!=GENI_SE_I2C) { code=FG_PROTOCOL; goto restore; }
    if (hakios_geni_se_check(&bus.se,GENI_SE_I2C)) { code=FG_FIFO; goto restore; }
    if ((rd(port->se7+GENI_SE_STATUS)&0x1001) ||
        (rd(port->se7+GENI_SE_TX_FIFO_STATUS)&0xfffffff) ||
        (rd(port->se7+GENI_SE_RX_FIFO_STATUS)&0x1ffffff) ||
        (rd(port->se7+GENI_SE_GSI_EVENT_EN)&0xf)) {
        code=FG_BUSY;
        goto restore;
    }
    code=FG_SETUP;
    if (hakios_geni_i2c_setup(&bus,400000)) goto restore;
    // The Pixel driver uses different low and cycle counts from common.
    const uint32_t scl=(5u<<20)|(12u<<10)|24u;
    wr(port->se7+GENI_I2C_SCL_COUNTERS,scl);
    if (rd(port->se7+GENI_I2C_SCL_COUNTERS)!=scl ||
        rd(port->se7+GENI_SE_M_CLK_CFG)!=0x21 || rd(port->se7+GENI_SE_CLK_SEL)!=0) goto restore;
    code=FG_MUX;
    for (unsigned i=0; i<2; ++i) {
        uint32_t active=(previous[i]&~0x3ffu)|4u;
        if (rd(pins[i])!=previous[i]) goto restore;
        if ((previous[i]&4)!=0) continue; // already QUP7 with or without pulls
        changed[i]=true;
        wr(pins[i],active);
        if (rd(pins[i])!=active) goto restore;
    }
    code=coral_gauge_measure(&bus,s);
restore:
    for (unsigned i=0; i<2; ++i) {
        if (!changed[i]) continue;
        wr(pins[i],previous[i]);
        if (rd(pins[i])!=previous[i]) code=FG_RESTORE;
    }
    if (bus.se.saved) hakios_geni_i2c_release(&bus);
    uint32_t current=rd(vote);
    if (requested && current!=UINT32_MAX && (current&engine)) wr(vote,current&~engine);
    if (current==UINT32_MAX || ((rd(vote)^before)&engine)) code=FG_RESTORE;
    return code;
}
