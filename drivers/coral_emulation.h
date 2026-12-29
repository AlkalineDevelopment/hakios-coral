// SPDX-License-Identifier: MIT
// What the EL0 emulator still does, by kind, for all processes. The order is
// that of the EMU_ list in HakiOS common's arch/arm64/kernel/a64emu.c.
#pragma once
enum { CORAL_EMU_RET, CORAL_EMU_BR, CORAL_EMU_BLR, CORAL_EMU_PAC, CORAL_EMU_PACGA, CORAL_EMU_LDRA,
       CORAL_EMU_RCPC, CORAL_EMU_JS, CORAL_EMU_SB, CORAL_EMU_KINDS };
enum { CORAL_EMU_CPUS=8 };

// One bank per CPU on lines of its own. The handler can be preempted between
// the CPU number and the add, so the add is atomic. It is not contended.
struct coral_emu_bank { uint64_t kind[CORAL_EMU_KINDS]; } __attribute__((aligned(128)));
void coral_emu_read(uint64_t total[CORAL_EMU_KINDS]);

static inline void coral_emu_count(struct coral_emu_bank *banks,unsigned cpu,unsigned kind)
{
    if (kind<CORAL_EMU_KINDS)
        __atomic_fetch_add(&banks[cpu%CORAL_EMU_CPUS].kind[kind],1,__ATOMIC_RELAXED);
}

static inline void coral_emu_sum(const struct coral_emu_bank *banks,uint64_t total[CORAL_EMU_KINDS])
{
    for (unsigned k=0;k<CORAL_EMU_KINDS;k++) {
        total[k]=0;
        for (unsigned i=0;i<CORAL_EMU_CPUS;i++)
            total[k]+=__atomic_load_n(&banks[i].kind[k],__ATOMIC_RELAXED);
    }
}

// Instructions a second, in thousands from 10000. At most five characters.
static inline void coral_emu_rate(char out[8],uint64_t count,uint64_t ns)
{
    uint64_t v=ns ? count*1000000/(ns/1000+!(ns/1000)) : 0;
    if (v<10000) snprintf(out,8,"%u",(unsigned)v);
    else snprintf(out,8,"%uK",v>=9999500 ? 9999u : (unsigned)((v+500)/1000));
}

// Three rows of at most 25 characters for one interval of the sampler.
struct coral_emu_sample { uint64_t total[CORAL_EMU_KINDS],ns; };
static inline void coral_emu_rows(char (*rows)[32],struct coral_emu_sample *last,
                                  const struct coral_emu_sample *now)
{
    static const char *const format[3]={"RET%s BR%s BL%s","PAC%s GA%s LD%s","RC%s JS%s SB%s"};
    char text[CORAL_EMU_KINDS][8];
    uint64_t ns=last->ns && now->ns>last->ns ? now->ns-last->ns : 0;
    for (unsigned i=0;i<CORAL_EMU_KINDS;i++)
        coral_emu_rate(text[i],now->total[i]-last->total[i],ns);
    for (unsigned i=0;i<3;i++)
        snprintf(rows[i],32,format[i],text[3*i],text[3*i+1],text[3*i+2]);
    *last=*now;
}

// Code groups filled, millions of instructions replaced and the time it took.
static inline void coral_rewrite_row(char row[32],bool on,unsigned groups,uint64_t words,uint64_t ticks)
{
    uint64_t ms=ticks/19200,millions=words/1000000;
    if (!on) snprintf(row,32,"REWRITE OFF");
    else snprintf(row,32,"RW G%u W%uM %uMS",groups>999999 ? 999999 : groups,
                  millions>9999 ? 9999u : (unsigned)millions,ms>99999 ? 99999u : (unsigned)ms);
}
