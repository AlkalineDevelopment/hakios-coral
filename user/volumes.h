// SPDX-License-Identifier: MIT
#pragma once
struct volume_result {
    unsigned mounted, matched, checked, bytes, error, stage;
    unsigned sampled, pa_address, pa_generic, first, active, profile, hold;
    const char *release;
};

void volume_error(long error) __attribute__((noreturn));
#ifdef CORAL_FULL_DISK
void check_volumes(void);
#else
void check_volumes(void) __attribute__((noreturn));
#endif

#ifdef CORAL_SPARSE
int show_volumes(const struct volume_result *v);
#endif
