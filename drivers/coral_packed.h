// SPDX-License-Identifier: MIT
// Read a record only after the caller has checked the complete payload extent.
// A zero index denotes an omitted block. On disk each present entry is a
// one-based byte offset to a little-endian length and a 4 KiB page, raw or LZ4.
#pragma once
#define CORAL_PACKED_MAGIC "CORALSPARSE2\0\0\0"
#define CORAL_PAGE 4096u

static inline bool coral_unpack(const uint8_t *data, uint64_t size, uint32_t entry, uint8_t *page)
{
    if (!entry || entry>size || size-entry<1) return false;
    const uint8_t *record=data+(entry-1u);
    uint32_t n=(uint32_t)record[0] | ((uint32_t)record[1]<<8);
    if (n==0 || n>CORAL_PAGE || n>size-entry-1) return false;
    if (n==CORAL_PAGE) {
        memcpy(page,record+2,CORAL_PAGE);
        return true;
    }
    return lz4raw_decode_buffer(page,CORAL_PAGE,record+2,n,NULL)==CORAL_PAGE;
}
