// SPDX-License-Identifier: APSL-2.0
// For a kernel thread that looks after something many times a second. Kernel threads
// come before every app, and on the big cores each look took one of them from the app
// that was drawing: over a hundred times in a frame of 11 ms, and the app went on
// elsewhere with cold caches (run 261, Settings). They have a name in the recordings
// and run on the small cores.
#pragma once
#include <kern/sched_prim.h>
#include <kern/thread.h>

static inline void coral_quiet(const char *name)
{
    thread_set_thread_name(current_thread(),name);
    if (thread_soft_bind_pset_type(current_thread(),'E')!=KERN_SUCCESS)
        printf("CORAL %s stays on any core\n",name);
}
