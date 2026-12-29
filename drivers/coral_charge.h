// SPDX-License-Identifier: MIT
// Trace-only classification of CPU that XNU already charged to a thread.
// Never hold a task or thread reference. No addresses or arguments are saved.
#pragma once
enum coral_cause { CORAL_OTHER_K, CORAL_EMU_K, CORAL_SVC_K, CORAL_VM_K, CORAL_KINDS };
enum { CORAL_CHARGE_TAGS=4096, CORAL_CHARGE_CPUS=8, CORAL_CHARGE_RUNS=8 };
_Static_assert(CORAL_CHARGE_RUNS==8 && !(CORAL_CHARGE_TAGS&(CORAL_CHARGE_TAGS-1)),
               "Three launch bits and a power-of-two thread table");
struct coral_charge {
    uint64_t kernel[CORAL_KINDS],user,handled;
};
struct coral_charge_view {
    struct coral_charge process,main;
    uint64_t elapsed,sampled,ready,user,system;
    bool have_ready;
};

// A new user-to-kernel transition starts unclassified. The synchronous
// handler supplies a category only for the thread selected at entry.
// A slot collision leaves unrecognized time in OTHER. Bits 0..1
// identify the cause, 2..17 select launch and window, 18..49 the TID.
extern uint64_t coral_charge_target,coral_cause_tags[CORAL_CHARGE_TAGS];
static inline uint64_t coral_charge_tag(uint64_t tid,uint64_t key)
{
    return (tid<<18)|((key&65535)<<2);
}
#define coral_mark_cause(tid,cause) do {                                       \
    uint64_t selected=__atomic_load_n(&coral_charge_target,__ATOMIC_RELAXED); \
    if (__builtin_expect(selected!=0,0)) coral_charge_mark(selected,(tid),(cause)); \
} while (0)

static inline void coral_charge_mark(uint64_t key,uint64_t tid,enum coral_cause cause)
{
    if (!tid || tid>UINT32_MAX) return;
    uint64_t *tag=&coral_cause_tags[tid&(CORAL_CHARGE_TAGS-1)];
    uint64_t base=coral_charge_tag(tid,key);
    if (__builtin_expect(__atomic_load_n(tag,__ATOMIC_RELAXED)==base,0))
        __atomic_store_n(tag,base|cause,__ATOMIC_RELAXED);
}

void coral_charge_read(uint64_t uid,uint64_t tid,uint64_t now,uint64_t ready,
                       uint64_t user,uint64_t system,bool valid,struct coral_charge_view *out);
