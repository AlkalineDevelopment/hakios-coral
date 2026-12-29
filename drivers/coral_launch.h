// SPDX-License-Identifier: MIT
// Wire format shared by the 24B156 display component and the Pixel sampler.
// Each word is a bounded index into the local shared cache's instructions.
// No live address, process memory, message payload or path is transmitted.
#pragma once
#define CORAL_LAUNCH_LOG "kern.hakios.coral_launch"
enum {
    CORAL_LAUNCH_MAIN=1, CORAL_LAUNCH_FINISHED=2, CORAL_LAUNCH_ACTIVE=4,
    CORAL_LAUNCH_CACHE=8, CORAL_LAUNCH_PC=16, CORAL_LAUNCH_DEPTH=18
};
struct coral_launch_sample {
    unsigned version,flags,turns,index,error,frames,main_tid;
    unsigned word[CORAL_LAUNCH_DEPTH];
};
_Static_assert(sizeof(struct coral_launch_sample)==100,"launch sample ABI");
