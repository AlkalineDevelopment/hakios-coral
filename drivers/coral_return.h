// SPDX-License-Identifier: MIT
// Shared by the arm64 return path and the direct-panel observer.
#pragma once

struct coral_return_info {
    uintptr_t caller; // Transient. The panel can show only a checked instruction index.
    size_t used, text;
    bool panic;
};

// XNU saves the panic text length before appending the binary stackshot.
// A large stackshot must neither erase the diagnosis nor be searched as text.
// The offsets start at the embedded header, the cursor at the debug buffer.
static inline struct coral_return_info
coral_return_range(uintptr_t base, uintptr_t cursor, size_t capacity,
                   size_t header, size_t declared, size_t stackshot)
{
    struct coral_return_info r={0};
    if (!base || !capacity || capacity>512u*1024 || cursor<=base ||
        cursor-base>capacity || !header || header>512u*1024-capacity) return r;
    r.used=cursor-base;
    size_t limit=r.used;
    if (stackshot) {
        if (stackshot<header || stackshot-header>limit) return r;
        limit=stackshot-header;
    }
    if (declared>limit) return r;
    // A nested panic may arrive before the length is finalized. Keep only
    // a short prefix then. Never extend a published range into binary data.
    r.text=declared ? declared : (limit<4096 ? limit : 4096);
    if (r.text>256u*1024) r.text=256u*1024;
    return r;
}
