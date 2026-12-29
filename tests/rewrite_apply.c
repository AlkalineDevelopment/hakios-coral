// SPDX-License-Identifier: MIT
// Apply a generated table to a whole synthetic disk with the kernel function.
// stdin is the original disk, stdout the view that XNU would get.
#include <stdio.h>
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wunterminated-string-initialization"
#include "../drivers/coral_rewrite.h"
#include "table.h"
int main(void)
{
    static uint8_t group[CORAL_REWRITE_CHUNK];
    const struct coral_rewrite_table t={coral_code_runs,coral_patch_runs,(const uint8_t *)coral_patch_data,
        sizeof(coral_code_runs)/sizeof(coral_code_runs[0]),
        sizeof(coral_patch_runs)/sizeof(coral_patch_runs[0]),sizeof(coral_patch_data)};
    (void)coral_rewrite_index;
    for (unsigned g=0;fread(group,1,sizeof(group),stdin)==sizeof(group);g++) {
        coral_rewrite_group(&t,g,group);
        if (fwrite(group,1,sizeof(group),stdout)!=sizeof(group)) return 1;
    }
    return 0;
}
