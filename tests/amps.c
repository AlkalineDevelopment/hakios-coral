// SPDX-License-Identifier: MIT
// coral_amps.h against two amplifiers made of registers behind real I2C edges. Sound
// comes out only when all is right, never with the boost on, never above Android's
// gain, and whichever transfer fails, the amplifier ends in reset.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define printf(...) ((void)snprintf(NULL,0,__VA_ARGS__))     // What the driver has to say belongs in the kernel's log
#include "../drivers/coral_speaker.h"
#undef printf

static struct { uint32_t at,value; } pins[16];
static unsigned pinned;
static uint32_t *pin(uint32_t at)
{
    for (unsigned i=0;i<pinned;i++) if (pins[i].at==at) return &pins[i].value;
    assert(pinned<16);
    pins[pinned].at=at;
    pins[pinned].value=at&4 ? 2 : 0x1c5;
    return &pins[pinned++].value;
}
static bool low(unsigned n) { return *pin(coral_pin(n))&PIN_OUT && !(*pin(coral_pin(n)+4)&2); }

// ---- the chips -----------------------------------------------------------------
static struct chip { bool awake; struct { uint32_t at,value; } reg[64]; unsigned regs; bool patched; unsigned key; } chips[2];
static bool clock_runs,deaf;
static unsigned transfers,fail_at;
static uint32_t status;
static uint32_t *reg(struct chip *c,uint32_t at)
{
    for (unsigned i=0;i<c->regs;i++) if (c->reg[i].at==at) return &c->reg[i].value;
    assert(c->regs<64);
    c->reg[c->regs].at=at;
    c->reg[c->regs].value=at==AMP_REG_POWER2 ? 0x3321 : at==AMP_GAIN ? 0x273 : at==AMP_VOLUME ? 0x8000 : at==AMP_PLL ? 0x10 : at==AMP_ASP_FORMAT ? 2 :
                          at==AMP_ASP_WIDTH ? 0x180018 : at==AMP_ASP_RATE ? 0x90000 : at==AMP_ASP_PINS ? 0x28 : at==AMP_SOURCE ? 8 : at==AMP_RATE ? 3 : 0;
    return &c->reg[c->regs++].value;
}
static bool sounds(struct chip *c)
{
    return c->awake && *reg(c,AMP_REG_POWER1)&1 && !(*reg(c,AMP_MUTE)&0x10) && (*reg(c,AMP_SOURCE)&0x7f)==8;
}
static bool powered(struct chip *c) { return c->awake && *reg(c,AMP_REG_POWER1)&1; }
static int eighths(struct chip *c) { int v=(int)(*reg(c,AMP_VOLUME)>>3&0x7ff); return v&0x400 ? v-0x800 : v; }
static void check(struct chip *c)
{
    if (!sounds(c)) return;
    assert(c->patched && clock_runs && (*reg(c,AMP_REG_POWER2)&0x30)==0x10 && eighths(c)<=0 && (*reg(c,AMP_GAIN)>>5&0x1f)<=17);
    assert(*reg(c,AMP_PLL)==(0x28<<5|0x10) && !(*reg(c,AMP_ASP_FORMAT)&7) && (*reg(c,AMP_ASP_WIDTH)>>16&255)==32 && *reg(c,AMP_ASP_ON)&0x10000);
    assert((*reg(c,AMP_ASP_PINS)&0x2001c0)==0x200100 && !(*reg(c,AMP_ASP_RATE)&7) && (*reg(c,AMP_ASP_SLOT)&0x3f)==(unsigned)(c-chips));
}
static uint32_t given(struct chip *c,uint32_t at)
{
    if (at==AMP_REG_ID) return AMP_ID;
    if (at==AMP_INT4) return c->patched ? 0x10000 : 0;
    if (at==AMP_INT4_NOW) return clock_runs ? 0 : AMP_UNLOCKED;
    if (at==AMP_REG_INT1) return status;
    return *reg(c,at);
}
static void taken(struct chip *c,uint32_t at,uint32_t v)
{
    static const uint32_t keys[4]={0x5555,0xaaaa,0xcccc,0x3333};
    if (at==AMP_KEY) { assert(v==keys[c->key]); c->key=(c->key+1)&3; return; }
    // The corrections only behind the key, all else only with the door shut, but the one window.
    bool inside=at>=0x7000 && at<0x7400;
    if (inside || at==0x7418 || at==0x3854 || at==0x394c || at==AMP_PATCH || at==AMP_PAC1 || at==AMP_PAC3) assert(c->key==2);
    if (at==AMP_PATCH) c->patched=v==0x00dd0102;
    *reg(c,at)=v;
    check(c);
}

// ---- the bus -------------------------------------------------------------------
static struct { bool pull,sda,scl,talking,reading,mine; unsigned bit,byte,n; uint8_t shift,at[8],out; struct chip *c; } b;
static uint32_t word32(const uint8_t *p) { return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static void edge(void)
{
    bool sda=!low(AMP_SDA),scl=!low(AMP_SCL);
    if (scl && b.scl && sda!=b.sda && !b.pull) {
        if (sda && b.talking && b.mine && !b.reading && b.n==8) taken(b.c,word32(b.at),word32(b.at+4));
        b.talking=!sda; b.bit=b.byte=0; b.reading=false;
    } else if (b.talking && scl && !b.scl) {
        if (b.bit<8 && !(b.reading && b.byte)) b.shift=(uint8_t)(b.shift<<1|sda);
        if (b.bit==8 && b.reading && b.byte>1 && sda) b.mine=false;
        b.bit++;
    } else if (b.talking && !scl && b.scl) {
        if (b.bit==8 && !(b.reading && b.byte)) {
            if (!b.byte) {
                unsigned address=b.shift>>1;
                assert(address==0x40 || address==0x41);
                b.c=&chips[address==0x40];
                b.reading=b.shift&1;
                if (!b.reading) { b.n=0; transfers++; }
                b.mine=b.c->awake && !deaf && !(fail_at && transfers>=fail_at);
                b.out=0;
            } else { assert(b.n<8); b.at[b.n++]=b.shift; }
            b.byte++;
            b.pull=b.mine;
        } else if (b.bit==8) { b.pull=false; b.byte++; }
        else if (b.bit==9) {
            b.bit=0;
            b.pull=false;
            if (b.reading && b.mine) { b.shift=(uint8_t)(given(b.c,word32(b.at))>>(24-8*(b.out++&3))); b.pull=!(b.shift&0x80); }
        } else if (b.reading && b.byte && b.mine) b.pull=!(b.shift>>(7-b.bit)&1);
    }
    b.sda=sda;
    b.scl=scl;
}
static uint32_t rd(uint32_t at)
{
    if (at==coral_pin(AMP_SDA)+4) return !low(AMP_SDA) && !b.pull;
    if (at==coral_pin(AMP_SCL)+4) return !low(AMP_SCL);
    return *pin(at);
}
static void wr(uint32_t at,uint32_t v)
{
    *pin(at)=v;
    for (unsigned i=0;i<2;i++) {
        bool up=!low(coral_amps[i].reset);
        if (up && !chips[i].awake) chips[i]=(struct chip){.awake=true};     // Fresh from its reset
        chips[i].awake=up;
    }
    if (at>>12==coral_pin(AMP_SDA)>>12 || at>>12==coral_pin(AMP_SCL)>>12) edge();
}
static void nap(unsigned us) { (void)us; }
static const struct coral_io io={rd,wr,nap};

static struct coral_amp_unit u[2];
static void fresh(void)
{
    pinned=0;
    memset(chips,0,sizeof(chips));
    memset(u,0,sizeof(u));
    memset(&b,0,sizeof(b));
    b.sda=b.scl=true;
    clock_runs=true;
    deaf=false;
    status=transfers=fail_at=0;
}
static bool play(uint32_t below)
{
    for (unsigned i=0;i<2;i++) if (coral_amp_prepare(&u[i],&io,&coral_amps[i],i)) return false;
    for (unsigned i=0;i<2;i++) { assert(!sounds(&chips[i]) && eighths(&chips[i])==-816); if (coral_amp_start(&u[i])) return false; }
    for (unsigned i=0;i<2;i++) { assert(eighths(&chips[i])==-816); if (!coral_amp_volume(&u[i],below)) return false; }
    for (unsigned i=0;i<2;i++) if (coral_amp_look_after(&u[i])) return false;
    return true;
}
int main(void)
{
    static const uint32_t loud[]={320,0,8,816,5000,~0u};
    for (unsigned i=0;i<sizeof(loud)/sizeof(loud[0]);i++) {
        fresh();
        assert(play(loud[i]) && sounds(&chips[0]) && sounds(&chips[1]));
        assert(eighths(&chips[0])==-(int)(loud[i]>816 ? 816 : loud[i]) && eighths(&chips[1])==eighths(&chips[0]));
        for (unsigned k=0;k<2;k++) { coral_amp_stop(&u[k]); assert(!chips[k].awake && !u[k].on); }
        // And once more from the start, as for the next song.
        assert(play(320));
        for (unsigned k=0;k<2;k++) coral_amp_cut(&u[k]);
        assert(!chips[0].awake && !chips[1].awake);
    }
    // Every transfer may be the last one that is answered.
    fresh();
    assert(play(320));
    unsigned all=transfers;
    for (unsigned at=1;at<=all;at++) {
        fresh();
        fail_at=at;
        assert(!play(320));
        for (unsigned i=0;i<2;i++) {
            // The one that failed is off already. The other is taken off by its owner.
            if (u[i].on && coral_amp_look_after(&u[i])) assert(!chips[i].awake);
            coral_amp_stop(&u[i]);
            assert(!chips[i].awake || !u[i].reset.count);
            assert(!sounds(&chips[i]));
        }
    }
    // No clock: it never starts. A short or heat while it plays: off at once.
    fresh();
    clock_runs=false;
    assert(!play(320) && !chips[0].awake);
    for (unsigned bit=0;bit<32;bit++) {
        fresh();
        assert(play(320));
        status=1u<<bit;
        bool bad=AMP_BAD>>bit&1;
        assert((coral_amp_look_after(&u[0])!=AMP_FINE)==bad && chips[0].awake==!bad);
    }
    // Nothing but its own registers.
    fresh();
    assert(play(320) && !amp_put(&u[0],0x3800,1) && !amp_put(&u[0],0,0x5a000000) && !amp_put(&u[0],0x500,1));
    // Both together, as the sound asks for them. Nobody has allowed a sound: found and set up, never powered up.
    fresh();
    struct coral_speakers both={0};
    assert(coral_speakers_prepare(&both,&io));
    for (unsigned song=0;song<3;song++) {
        assert(coral_speakers_start(&both) && coral_speakers_volume(&both,320) && coral_speakers_healthy(&both));
        for (unsigned i=0;i<2;i++) assert(!powered(&chips[i]) && !sounds(&chips[i]) && eighths(&chips[i])==-816 && *reg(&chips[i],AMP_MUTE)&0x10);
        coral_speakers_rest(&both);
    }
    // Allowed: heard, at rest between two songs without a new start from nothing, and off at the end.
    both.aloud=true;
    for (unsigned song=0;song<3;song++) {
        assert(coral_speakers_start(&both) && coral_speakers_volume(&both,320) && coral_speakers_healthy(&both));
        for (unsigned i=0;i<2;i++) assert(sounds(&chips[i]) && eighths(&chips[i])==-320);
        coral_speakers_rest(&both);
        for (unsigned i=0;i<2;i++) assert(!powered(&chips[i]) && !sounds(&chips[i]) && both.unit[i].ready);
    }
    // One of them in trouble takes both down, for good until they are set up again.
    assert(coral_speakers_start(&both) && coral_speakers_volume(&both,320));
    status=AMP_BAD&-AMP_BAD;
    assert(!coral_speakers_healthy(&both) && !chips[0].awake && !chips[1].awake && !coral_speakers_start(&both) && !coral_speakers_volume(&both,320));
    status=0;
    assert(coral_speakers_prepare(&both,&io) && coral_speakers_start(&both));
    coral_speakers_cut(&both);
    assert(!chips[0].awake && !chips[1].awake && !coral_speakers_prepare(&both,NULL) && !coral_speakers_start(&both));
    // Whatever transfer is the last one that is answered: nothing goes on sounding once it has been noticed.
    fresh();
    both=(struct coral_speakers){.aloud=true};
    assert(coral_speakers_prepare(&both,&io) && coral_speakers_start(&both) && coral_speakers_volume(&both,320) && coral_speakers_healthy(&both));
    coral_speakers_rest(&both);
    all=transfers;
    for (unsigned at=1;at<=all;at++) {
        fresh();
        both=(struct coral_speakers){.aloud=true};
        fail_at=at;
        bool ok=coral_speakers_prepare(&both,&io) && coral_speakers_start(&both) && coral_speakers_volume(&both,320) && coral_speakers_healthy(&both);
        if (ok) coral_speakers_rest(&both);
        assert(both.broken && !sounds(&chips[0]) && !sounds(&chips[1]));
    }
    puts("AMPS PASS");
}
