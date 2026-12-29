// SPDX-License-Identifier: MIT
#pragma once
struct volume_result {
    unsigned mounted, matched, checked, bytes, error, stage;
    unsigned sampled, pa_address, pa_generic, first, active, profile, hold;
#ifdef CORAL_VMSTAT
    unsigned pid, child_status, page_bytes, fields;
#endif
    const char *release;
};

#ifdef CORAL_VMSTAT
int run_vmstat(struct volume_result *v);
#endif
void volume_error(long error) __attribute__((noreturn));
#ifdef CORAL_WD_TRIAL
int trial_ramfs(const char *path,long fd);
#endif
#ifdef CORAL_FULL_DISK
void check_volumes(void);
#else
void check_volumes(void) __attribute__((noreturn));
#endif

#if defined(CORAL_SPARSE) || defined(CORAL_DSU)
int show_volumes(const struct volume_result *v);
#endif
