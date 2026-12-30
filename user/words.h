// SPDX-License-Identifier: APSL-2.0
// A few instructions replaced in a program's own copy of Apple's code. Every
// word is compared first, so another iOS build is left as it is. Adapted from
// HakiOS coremotion_fix.h and inject_locationd_gnss.c, see NOTICE.md.
#pragma once
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

struct coral_words { uint64_t at; unsigned count; uint32_t was[10],now[10]; };
enum coral_words_result { CORAL_WORDS_PUT, CORAL_WORDS_OTHER, CORAL_WORDS_LOCKED };

__attribute__((unused)) static enum coral_words_result coral_words_put(const struct coral_words *p,uintptr_t slide)
{
    void *at=(void *)((uintptr_t)p->at+slide);
    size_t bytes=p->count*sizeof(uint32_t);
    if (!memcmp(at,p->now,bytes)) return CORAL_WORDS_PUT;
    if (memcmp(at,p->was,bytes)) return CORAL_WORDS_OTHER;
    vm_address_t first=(vm_address_t)at&~(vm_page_size-1);
    vm_size_t length=(((vm_address_t)at+bytes+vm_page_size-1)&~(vm_page_size-1))-first;
    if (vm_protect(mach_task_self(),first,length,false,VM_PROT_READ|VM_PROT_WRITE|VM_PROT_COPY)) return CORAL_WORDS_LOCKED;
    memcpy(at,p->now,bytes);
    if (vm_protect(mach_task_self(),first,length,false,VM_PROT_READ|VM_PROT_EXECUTE)) return CORAL_WORDS_LOCKED;
    sys_icache_invalidate(at,bytes);
    return CORAL_WORDS_PUT;
}

// CLOrientationNotifier::sendConfiguration in the 24B156 shared cache calls the
// sensor processor's driver interface without looking whether there is one. An
// orientation service made by a program has none. HakiOS lost backboardd,
// SpringBoard and locationd to it in every other start. Setting the 3 once
// leaves room for the test, which goes to the function's own return.
#define CORAL_CACHE_BASE 0x180000000UL
static const struct coral_words coral_orientation_words={0x1a8787f08,10,
    {0x52800068,0xf90023e8,0xf940c260,0xf9400008,0xf9405108,0x910137e2,0x910137e4,0x910103e5,0x52800401,0x52800063},
    {0x52800063,0xf90023e3,0xf940c260,0xb4000b60,0xf9400008,0xf9405108,0x910137e2,0x910137e4,0x910103e5,0x52800401}};
