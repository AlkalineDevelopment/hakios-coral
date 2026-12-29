// SPDX-License-Identifier: APSL-2.0
// Linked into SpringBoard's library, whose CoreMotion also follows the
// orientation. See words.h.
#include <stdlib.h>
#include "motion_note.h"
#include "words.h"

extern const void *_dyld_get_shared_cache_range(size_t *);

__attribute__((constructor)) static void coral_motion_fix(void)
{
    size_t length;
    if (strcmp(getprogname(),"SpringBoard") || !motion_wanted()) return;
    const void *cache=_dyld_get_shared_cache_range(&length);
    if (cache) motion_note("orientation words: %d",coral_words_put(&coral_orientation_words,(uintptr_t)cache-CORAL_CACHE_BASE));
}
