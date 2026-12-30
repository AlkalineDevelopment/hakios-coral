// SPDX-License-Identifier: MIT
// Another function in the place of one of Apple's, in a program's own copy of the shared cache.
// Calls inside the cache go straight to their target, and dyld's interposing does not see them.
// The first four words are compared, so another iOS build is left as it is. They move into a
// function of ours that goes on behind them: the way to the original.
#pragma once
#include "words.h"

// These have pages of their own, between ENTRY_PAGE and ENTRY_PAGE_END: while one is written
// nothing on it can run, and the code that writes it must.
#define ENTRY_SECTION ".section __TEXT,__entries,regular,pure_instructions\n"
#define ENTRY_PAGE __asm__(ENTRY_SECTION ".p2align 14\n.text\n")
#define ENTRY_ORIGINAL(name) __asm__(ENTRY_SECTION ".globl _" #name "\n_" #name ":\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n nop\n.text\n")
#define ENTRY_PAGE_END __asm__(ENTRY_SECTION ".p2align 14\n.text\n")
struct entry { uint64_t at; uint32_t was[4]; const void *ours,*original; };

static bool entry_words(uintptr_t at,const uint32_t *words,unsigned count)
{
    const size_t bytes=count*4;
    vm_address_t first=at&~(vm_page_size-1);
    vm_size_t length=((at+bytes+vm_page_size-1)&~(vm_page_size-1))-first;
    if (vm_protect(mach_task_self(),first,length,false,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY)) return false;
    memcpy((void *)at,words,bytes);
    if (vm_protect(mach_task_self(),first,length,false,VM_PROT_READ|VM_PROT_EXECUTE)) return false;
    sys_icache_invalidate((void *)at,bytes);
    return true;
}
// ldr x16 with the address two words on, br x16, and the address
static void entry_jump(uint32_t to[4],uintptr_t target)
{
    to[0]=0x58000050;
    to[1]=0xd61f0200;
    memcpy(to+2,&target,8);
}
static uintptr_t entry_plain(const void *f) { return (uintptr_t)f&0x7fffffffffUL; }    // No signature in the upper bits
static bool entry_apart(uintptr_t a,uintptr_t b) { return (a^b)&~(uintptr_t)(vm_page_size-1); }
static enum coral_words_result entry_put(const struct entry *e,uintptr_t slide)
{
    const uintptr_t at=(uintptr_t)e->at+slide;
    uint32_t back[8],jump[4];
    if (memcmp((void *)at,e->was,16)) return CORAL_WORDS_OTHER;
    if (!entry_apart(entry_plain(e->original),entry_plain((const void *)entry_words)) || !entry_apart(entry_plain(e->original)+31,entry_plain((const void *)entry_put)) ||
        entry_apart(entry_plain(e->original),entry_plain(e->original)+31)) return CORAL_WORDS_LOCKED;
    memcpy(back,e->was,16);
    entry_jump(back+4,at+16);
    entry_jump(jump,entry_plain(e->ours));
    // The way back first: from the last word on the other may be called.
    if (!entry_words(entry_plain(e->original),back,8) || !entry_words(at,jump,4)) return CORAL_WORDS_LOCKED;
    return CORAL_WORDS_PUT;
}
