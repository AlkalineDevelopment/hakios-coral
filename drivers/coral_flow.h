// SPDX-License-Identifier: MIT
// Small observations shared by the Mach sampler and the board worker.
#pragma once
#include "coral_service_probe.h"
#include "coral_charge.h"
enum coral_flow { FLOW_MI_LS, FLOW_IX_LS, FLOW_PL_MI, FLOW_PL_IX,
    FLOW_PL_XB, FLOW_PL_PK, FLOW_PL_SB, FLOW_SB_BB, FLOW_COUNT };
struct coral_flow_total {
    unsigned calls,timeouts,other,max_ms;
};
struct coral_focus {
    unsigned lock_thread,owner,operation,lock_age,remaining;
    unsigned main_seen,main_hint,main_code,main_peer,main_age;
};
void coral_flow_attach(unsigned pid,unsigned role);
void coral_flow_detach(unsigned pid);
void coral_flow_read(struct coral_flow_total totals[FLOW_COUNT]);
unsigned coral_flow_savers(unsigned pid);
void coral_wait_detail(task_t t,uint64_t out[3],struct coral_focus *focus,unsigned main_tid,
                       struct coral_charge_view *charge);
