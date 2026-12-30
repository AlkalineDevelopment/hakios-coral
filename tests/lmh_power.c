// SPDX-License-Identifier: MIT
// Emulate the two ACTIVE sequencer slots. No host hardware access.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../drivers/coral_vrm.h"

#define CORAL_TCS 0xd00u
static uint32_t words[0x4000/4];
// A request is under way for so many looks. Whoever is interrupted meanwhile comes back
// to a finished one, of which nothing tells: its interrupt is off and leaves no trace.
static unsigned going,slot_going;
static bool interrupts=true,quick;
static void finish(void);
static void tick(void) { if (going && !--going) finish(); }
static bool ml_set_interrupts_enabled(bool on)
{
    bool was=interrupts;
    interrupts=on;
    if (on && going) { going=0; finish(); }
    return was;
}
static uint32_t read32(uintptr_t base,unsigned offset)
{
    assert(base==(uintptr_t)words && offset%4==0 && offset<sizeof(words));
    uint32_t value=words[offset/4];
    tick();
    return value;
}
static void write32(uintptr_t base,unsigned offset,uint32_t value);
static void delay(unsigned us) { assert(us==1); }
#include "../drivers/coral_power.h"

static unsigned writes,commands;
static bool touch,timeout;
static void finish(void)
{
    uint32_t *s=words+(CORAL_TCS+slot_going*TCS_STRIDE)/4;
    for (unsigned i=0;i<3;i++) s[(i*TCS_CMD_STRIDE+TCS_RESULT)/4]=TCS_ISSUED_COMPLETE;
    s[TCS_IDLE/4]=1;
}
static void write32(uintptr_t base,unsigned offset,uint32_t value)
{
    assert(base==(uintptr_t)words && !(offset&3));
    assert(offset>=CORAL_TCS && offset<CORAL_TCS+2*TCS_STRIDE);
    ++writes;
    uint32_t *r=words+CORAL_TCS/4;
    unsigned off=offset-CORAL_TCS;
    if (off==TCS_IRQ_CLEAR) {
        assert(value==1 || value==2);
        r[TCS_IRQ_STATUS/4]&=~value;
        return;
    }
    r[off/4]=value;
    if (off%TCS_STRIDE!=TCS_CONTROL || value!=(TCS_ARM|TCS_START)) return;
    unsigned slot=off/TCS_STRIDE;
    assert(slot<2 && commands<2 && !(r[TCS_IRQ_EN/4]&(1u<<slot)));
    uint32_t *s=r+slot*TCS_STRIDE/4;
    assert(s[TCS_ENABLE/4]==7 && s[TCS_WAIT/4]==7);
    unsigned addr=touch ? (commands ? 0x41300 : 0x42100) : (commands ? 0x40330 : 0x40300);
    unsigned mv=commands ? (touch ? 2856u : 880u) : 1800u;
    for (unsigned i=0;i<3;i++) {
        unsigned pos=i*TCS_CMD_STRIDE/4;
        assert(s[pos+TCS_MSG/4]==TCS_ACK);
        assert(s[pos+TCS_ADDR/4]==addr+(i==0 ? 0 : i==1 ? 8 : 4));
        assert(s[pos+TCS_DATA/4]==(i==0 ? mv : i==1 ? 7 : 1));
        if (!timeout) s[pos+TCS_RESULT/4]=0;
    }
    ++commands;
    if (timeout) return;            // Never begins: idle, and complete from the time before
    s[TCS_IDLE/4]=0;
    slot_going=slot;
    going=quick ? 1 : 40;
    if (interrupts) { going=0; finish(); }
}

static struct coral_tcs fresh(bool isens)
{
    memset(words,0,sizeof(words));
    writes=commands=going=0;
    tcs_quarantined=timeout=false;
    interrupts=true;
    touch=!isens;
    uint32_t *r=words+CORAL_TCS/4;
    r[TCS_IRQ_EN/4]=0x23;
    r[TCS_IDLE/4]=r[(TCS_STRIDE+TCS_IDLE)/4]=1;
    for (unsigned i=0;i<6;i++)
        r[(i/3*TCS_STRIDE+i%3*TCS_CMD_STRIDE+TCS_RESULT)/4]=TCS_ISSUED_COMPLETE;     // Of an earlier one
    return (struct coral_tcs){.rsc=(uintptr_t)words,.isens=isens,
        .rails=isens ? (struct coral_rails){0x40300,0x40330} : (struct coral_rails){0x42100,0x41300}};
}

int main(void)
{
    uint32_t *r=words+CORAL_TCS/4;
    for (unsigned i=0;i<8;i++) {
        struct coral_tcs port=fresh(i&1);
        quick=i&4;
        if (i&2) r[TCS_IDLE/4]=0;
        assert(!tcs_request(&port) && !tcs_request(&port));
        assert(port.completed==2 && commands==2 && r[TCS_IRQ_EN/4]==0x23);
        assert(!r[TCS_IRQ_STATUS/4] && !tcs_quarantined && interrupts);
        assert(tcs_request(&port)==40 && commands==2);
        for (unsigned s=0;s<2;s++) {
            unsigned offset=s*TCS_STRIDE;
            assert(!r[(offset+TCS_ENABLE)/4] && !r[(offset+TCS_WAIT)/4]);
            for (unsigned c=0;c<3;c++) {
                unsigned pos=offset+c*TCS_CMD_STRIDE;
                assert(!r[(pos+TCS_MSG)/4] && !r[(pos+TCS_ADDR)/4] && !r[(pos+TCS_DATA)/4]);
            }
        }
    }
    struct coral_tcs p=fresh(true);
    r[TCS_ENABLE/4]=1;
    r[TCS_ADDR/4]=p.rails.analog+8;
    assert(tcs_request(&p)==41 && !writes);
    r[TCS_ADDR/4]=0;
    r[(TCS_STRIDE+TCS_IDLE)/4]=0;
    assert(tcs_request(&p)==41 && !writes);
    p=fresh(true);
    timeout=true;
    assert(tcs_request(&p)==49 && !p.completed && commands==1 && tcs_quarantined && interrupts);
    assert(tcs_request(&p)==40 && commands==1);
    puts("PASS ISENS and touch active requests, completion checks and quarantine");
}
