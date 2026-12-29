// SPDX-License-Identifier: MIT
// UniPro state of an idle controller whose request list belongs to Coral.
// ABL can leave one of the two wired lanes active. Read the link and at most
// once per boot ask for both lanes at the same gear, series and power mode.
// See NOTICE.md for the source of the change sequence.
#pragma once
#include "coral_dsu_queue.h"

enum {
    HC_AHIT=0x18, HC_UIC=0x90, HC_UIC_ATTR=0x94, HC_UIC_RESULT=0x98, HC_UIC_VALUE=0x9c,
    DME_GET=1, DME_SET=2, DME_PEER_GET=3,
    IS_POWER=1u<<4, IS_UIC=1u<<10,
    // Link lost, then the device, UTP, host and system bus fatal errors.
    IS_FATAL=1u<<7 | 1u<<11 | 1u<<12 | 1u<<16 | 1u<<17,
    PA_TX_LANES=0x1560, PA_RX_LANES=0x1580, PA_MODE=0x1571, UPMCRS_LOCAL=1
};
#define CORAL_UIC_LIMIT 19200000u

// The only stores are to the four UIC command registers and to the two
// write-one-to-clear status bits above. No interrupt enable is touched.
static void coral_link_store(struct coral_port *,unsigned,uint32_t);

// Clock first, as in coral_doorbell_wait. All ones is a dead bus, not an event.
static bool coral_link_wait(struct coral_port *p,unsigned reg,uint32_t bit)
{
    uint64_t start=coral_ticks();
    bool late;
    do {
        late=coral_ticks()-start>=CORAL_UIC_LIMIT;
        uint32_t v=coral_reg(p,reg);
        if (v==UINT32_MAX) return false;
        if (v&bit) return true;
    } while (!late);
    return false;
}

static bool coral_link_clear(struct coral_port *p,uint32_t event)
{
    coral_link_store(p,HC_IS,event);
    return !(coral_reg(p,HC_IS)&event);
}

// CORAL_LINK_REFUSED is a completed command with an error. The layer is idle
// and no attribute changed. A command that never completes is not.
static unsigned coral_uic(struct coral_port *p,unsigned op,unsigned attr,uint32_t *value)
{
    if (!coral_link_wait(p,HC_HCS,8) || !coral_ready(p) || !coral_queue_is(p,p->physical) ||
        !coral_link_clear(p,IS_UIC)) return CORAL_LINK_UIC;
    coral_link_store(p,HC_UIC_ATTR,attr<<16);
    coral_link_store(p,HC_UIC_RESULT,0);
    coral_link_store(p,HC_UIC_VALUE,op==DME_SET ? *value : 0);
    coral_link_store(p,HC_UIC,op);
    if (!coral_link_wait(p,HC_IS,IS_UIC)) return CORAL_LINK_UIC;
    uint32_t result=coral_reg(p,HC_UIC_RESULT)&255,answer=coral_reg(p,HC_UIC_VALUE);
    if (!coral_silent(p) || !coral_link_clear(p,IS_UIC)) return CORAL_LINK_UIC;
    if (result) return CORAL_LINK_REFUSED;
    if (op!=DME_SET) *value=answer;
    return 0;
}

// Same order as the report word. Entries 4 and 5 come from the flash device.
enum { LINK_TX,LINK_RX,LINK_HOST_TX,LINK_HOST_RX,LINK_PEER_TX,LINK_PEER_RX,
       LINK_TX_GEAR,LINK_RX_GEAR,LINK_SERIES,LINK_MODE,LINK_FIELDS };

static unsigned coral_link_read(struct coral_port *p,uint32_t v[LINK_FIELDS])
{
    static const uint16_t attr[LINK_FIELDS]={PA_TX_LANES,PA_RX_LANES,0x1561,0x1581,
        0x1561,0x1581,0x1568,0x1583,0x156a,PA_MODE};
    for (unsigned i=0;i<LINK_FIELDS;i++) {
        bool peer=i==LINK_PEER_TX || i==LINK_PEER_RX;
        unsigned rc=coral_uic(p,peer ? DME_PEER_GET : DME_GET,attr[i],&v[i]);
        if (rc) return rc;
    }
    return 0;
}

// Three bits per count, two for the series, then the receive and transmit
// modes. Values that do not fit saturate and are never accepted below.
static uint32_t coral_link_word(const uint32_t v[LINK_FIELDS])
{
    uint32_t out=0;
    for (unsigned i=0;i<LINK_SERIES;i++) out|=(v[i]>7 ? 7 : v[i])<<(3*i);
    return out | (v[LINK_SERIES]>3 ? 3 : v[LINK_SERIES])<<24 |
        (v[LINK_MODE]&7)<<26 | ((v[LINK_MODE]>>4)&7)<<29;
}

// Exactly one of two lanes, in a known high-speed gear and mode.
static bool coral_link_half(const uint32_t v[LINK_FIELDS])
{
    for (unsigned i=LINK_HOST_TX;i<=LINK_PEER_RX;i++) if (v[i]!=2) return false;
    return v[LINK_TX]==1 && v[LINK_RX]==1 && v[LINK_TX_GEAR] && v[LINK_TX_GEAR]<=4 &&
        v[LINK_RX_GEAR] && v[LINK_RX_GEAR]<=4 && (v[LINK_SERIES]==1 || v[LINK_SERIES]==2) &&
        (v[LINK_MODE]==0x11 || v[LINK_MODE]==0x44);
}

static unsigned coral_link_fail(struct coral_port *p,unsigned code)
{
    p->report.hc_status=coral_reg(p,HC_HCS);
    p->report.hc_events=coral_reg(p,HC_IS);
    return code;
}

// Call between coral_acquire and coral_release with nothing in flight. Zero
// means the link is as ABL left it or proven on two lanes. link_note says why
// it was left alone. Anything else quarantines the controller until reset.
static unsigned coral_link_setup(struct coral_port *p,bool change)
{
    struct coral_ufs_report *r=&p->report;
    uint32_t before[LINK_FIELDS],after[LINK_FIELDS],two=2;
    if (!coral_queue_is(p,p->physical) || !coral_ready(p)) return coral_link_fail(p,CORAL_LINK_UIC);
    // An armed idle timer can put the link to sleep under a UIC command.
    // The capability word checked by coral_acquire includes this register.
    if (coral_reg(p,HC_AHIT)&1023) { r->link_note=CORAL_LINK_ASLEEP; return 0; }
    unsigned rc=coral_link_read(p,before);
    if (rc==CORAL_LINK_REFUSED) { r->link_note=rc; return 0; }
    if (rc) return coral_link_fail(p,rc);
    r->link=r->link_was=coral_link_word(before);
    if (!change || (before[LINK_TX]==2 && before[LINK_RX]==2)) return 0;
    if (!coral_link_half(before)) { r->link_note=CORAL_LINK_SHAPE; return 0; }
    // An older fatal event belongs to ABL and could hide a new one.
    if (coral_reg(p,HC_IS)&IS_FATAL) { r->link_note=CORAL_LINK_EVENT; return 0; }

    // The two lane attributes are staged. Writing the mode applies them on
    // both ends. The device keeps power and no command is in flight.
    if ((rc=coral_uic(p,DME_SET,PA_TX_LANES,&two)) || (rc=coral_uic(p,DME_SET,PA_RX_LANES,&two)))
        return coral_link_fail(p,rc==CORAL_LINK_REFUSED ? CORAL_LINK_SET : rc);
    if (!coral_link_clear(p,IS_POWER)) return coral_link_fail(p,CORAL_LINK_UIC);
    uint64_t start=coral_ticks();
    if ((rc=coral_uic(p,DME_SET,PA_MODE,&before[LINK_MODE])))
        return coral_link_fail(p,rc==CORAL_LINK_REFUSED ? CORAL_LINK_SET : rc);
    if (!coral_link_wait(p,HC_IS,IS_POWER)) return coral_link_fail(p,CORAL_LINK_POWER);
    r->link_us=(uint32_t)((coral_ticks()-start)*10/192);
    if (((coral_reg(p,HC_HCS)>>8)&7)!=UPMCRS_LOCAL || (coral_reg(p,HC_IS)&IS_FATAL))
        return coral_link_fail(p,CORAL_LINK_STATUS);
    if (!coral_link_clear(p,IS_POWER)) return coral_link_fail(p,CORAL_LINK_UIC);
    if ((rc=coral_link_read(p,after)))
        return coral_link_fail(p,rc==CORAL_LINK_REFUSED ? CORAL_LINK_READBACK : rc);
    r->link=coral_link_word(after);
    before[LINK_TX]=before[LINK_RX]=2;
    if (memcmp(before,after,sizeof(after))) return coral_link_fail(p,CORAL_LINK_READBACK);
    if ((coral_reg(p,HC_IS)&IS_FATAL) || !coral_link_wait(p,HC_HCS,8) || !coral_ready(p) ||
        !coral_queue_is(p,p->physical)) return coral_link_fail(p,CORAL_LINK_STATUS);
    return 0;
}
