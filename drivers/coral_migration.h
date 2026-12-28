// SPDX-License-Identifier: MIT
// Observe SIGKILL requests and committed exits without retaining proc pointers,
// names, user strings or kernel addresses. No scheduling or signal changes.
#pragma once

enum { CORAL_DM=0, CORAL_PL=1, CORAL_OTHER=2 };
enum { CORAL_JETSAM_NS=1 };

static inline unsigned coral_migration_role(const char *name)
{
    if (name && !strcmp(name,"com.apple.datamigrator")) return CORAL_DM;
    if (name && !strcmp(name,"com.apple.migrationpluginwrapper")) return CORAL_PL;
    return CORAL_OTHER;
}

struct coral_migration_trace {
    uint64_t pending[16], first[2];
};

// Current process at psignal_internal. A kernel request can run in an
// unrelated context. The committed reason namespace is recorded separately.
static inline unsigned coral_migration_actor(const char *name)
{
    static const char *const known[]={"launchd","watchdogd","runningboardd","backboardd",
        "SpringBoard","com.apple.datamigrator","kernel_task"};
    if (!name) return 0;
    for (unsigned i=0;i<sizeof(known)/sizeof(*known);i++)
        if (!strcmp(name,known[i])) return i+1;
    return 8;
}

// p_uniqueid is a per-boot counter, independent of PID reuse. Collisions
// can lose a sample, but never attribute it to the next user of the slot.
static inline void coral_migration_request(struct coral_migration_trace *t,uint64_t uid,
                                            unsigned actor,unsigned sender)
{
    if (!uid || uid>>40 || actor>8 || sender>99999) return;
    uint64_t v=(uid<<24)|(actor<<17)|sender;
    __atomic_store_n(&t->pending[uid%16],v,__ATOMIC_RELEASE);
}

static inline void coral_migration_commit(struct coral_migration_trace *t,unsigned role,
                                           uint64_t uid,unsigned pid,unsigned ns,uint64_t code)
{
    if (role>=CORAL_OTHER || !pid || pid>99999) return;
    uint64_t req=__atomic_load_n(&t->pending[uid%16],__ATOMIC_ACQUIRE);
    if (!uid || (req>>24)!=uid) req=0;
    uint64_t value=((uint64_t)pid<<32)|((ns>255 ? 255u : ns)<<24)|(req&0xffffffu);
    // Bits 32..48 hold the PID. Keep only the numeric Jetsam reason in
    // the spare bits of the same first-exit sample. Never truncate to a valid code.
    if (ns==CORAL_JETSAM_NS) value|=(code<255 ? code : 255ULL)<<49;
    uint64_t empty=0;
    __atomic_compare_exchange_n(&t->first[role],&empty,value,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

static inline void coral_migration_label(char out[32],unsigned role,uint64_t v)
{
    static const char *const tags[]={"UNK","LD","WD","RB","BB","SB","DM","K","P"};
    unsigned actor=(unsigned)(v>>17)&15;
    if (!v || actor>=sizeof(tags)/sizeof(*tags)) { out[0]=0; return; }
    unsigned pid=(unsigned)(v>>32)&0x1ffff,ns=(unsigned)(v>>24)&255;
    const char *tag=role==CORAL_DM ? "DM":"PL";
    if (ns==CORAL_JETSAM_NS)
        snprintf(out,32,"%s%u S9 N1 J%u",tag,pid,(unsigned)(v>>49)&255);
    else
        snprintf(out,32,"%s%u S9 N%u %s%u",tag,pid,ns,tags[actor],(unsigned)v&0x1ffff);
}
