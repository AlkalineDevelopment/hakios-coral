// SPDX-License-Identifier: MIT
#pragma once
struct volume_result {
    unsigned mounted, matched, checked, bytes, error, stage;
    unsigned sampled, pa_address, pa_generic, first, active;
    const char *release;
};

#ifdef CORAL_SPARSE
int show_volumes(const struct volume_result *v);
#endif
