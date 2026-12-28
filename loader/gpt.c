// SPDX-License-Identifier: MIT
#include "gpt.h"
#include <string.h>

// Untrusted data in a DMA buffer may be unaligned. Do not cast it to a struct.
static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return le32(p) | (uint64_t)le32(p+4) << 32;
}

static uint32_t crc32(const uint8_t *p, unsigned bytes, bool header)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned i=0; i<bytes; ++i) {
        crc ^= header && i >= 16 && i < 20 ? 0 : p[i];
        for (unsigned bit=0; bit<8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

bool primary(const uint8_t *block, uint32_t last_lba, struct gpt_header *h)
{
    memset(h, 0, sizeof(*h));
    if (!block || last_lba == UINT32_MAX || last_lba < 12 ||
        memcmp(block, "EFI PART", 8) || le32(block+8) != 0x10000 ||
        le32(block+12) != 92 || le32(block+16) != crc32(block, 92, true) ||
        le32(block+20) || le64(block+24) != 1 || le64(block+32) != last_lba ||
        le64(block+72) != 2 || le32(block+84) != GPT_ENTRY) return false;
    uint64_t first = le64(block+40), last = le64(block+48);
    uint32_t count = le32(block+80);
    if (!count || count > GPT_SLOTS || first < 2 + GPT_PAGES ||
        first > last || last >= last_lba - GPT_PAGES) return false;
    *h = (struct gpt_header){(uint32_t)first, (uint32_t)last, count, le32(block+88)};
    return true;
}

// Stock Pixel 4 XL 128 GB, build TP1A.221005.002.B2. Android by-name
// symlinks supply sda indices, fastboot getvar supplies byte lengths.
// Only the lab's observed layout is a match. No GUIDs or phone data.
static const struct { char name[20]; uint32_t blocks; } reference[] = {
    {"ssd",2}, {"persist",8192}, {"misc",256}, {"keystore",128}, {"frp",128},
    {"boot_a",16384}, {"boot_b",16384}, {"modem_a",24576}, {"modem_b",24576},
    {"klog",2048}, {"metadata",4096}, {"vbmeta_system_a",16}, {"vbmeta_system_b",16},
    {"super",2381824}, {"userdata",28727291}
};
#define EXPECTED (sizeof(reference)/sizeof(reference[0]))

static bool name_equal(const uint8_t *label, const char *name)
{
    for (unsigned i=0; i<36; ++i) {
        if (label[2*i] != (uint8_t)name[i] || label[2*i+1]) return false;
        if (!name[i]) return true;
    }
    return false;
}

bool partitions(const uint8_t *entries, size_t bytes, const struct gpt_header *h,
                struct match_result *result)
{
    static const uint8_t none[16] = {0};
    memset(result, 0, sizeof(*result));
    if (!entries || !h->count || h->count > GPT_SLOTS || bytes < h->count * GPT_ENTRY ||
        h->first < 2 + GPT_PAGES || h->last < h->first || h->last == UINT32_MAX ||
        crc32(entries, h->count * GPT_ENTRY, false) != h->crc) return false;
    struct match_result m = {0};
    uint32_t previous = h->first-1;
    for (unsigned i=0; i<h->count; ++i) {
        const uint8_t *p = entries + i * GPT_ENTRY;
        if (memcmp(p, none, 16) == 0) continue;
        // Require sorted, nonoverlapping, uniquely identified partitions.
        uint64_t start = le64(p+32), end = le64(p+40);
        if (start <= previous || end < start || end > h->last || !memcmp(p+16, none, 16))
            return false;
        for (unsigned j=0; j<i; ++j) {
            const uint8_t *earlier = entries + j*GPT_ENTRY;
            if (memcmp(earlier, none, 16) && !memcmp(p+16, earlier+16, 16)) return false;
        }
        previous = (uint32_t)end;
        m.used++;
        const uint32_t blocks = (uint32_t)(end-start+1);
        if (i < EXPECTED && name_equal(p+56, reference[i].name)) {
            if (i == 5) m.boot_blocks = blocks;
            if (i == 13) m.super_blocks = blocks;
            if (i == 14) m.data_blocks = blocks;
            if (blocks == reference[i].blocks) {
                m.matched++;
                continue;
            }
        }
        m.mismatched++;
    }
    *result = m;
    return true;
}

bool backup_entries(const uint8_t *front,const uint8_t *back,uint32_t last_lba,
                    uint32_t *entries_lba)
{
    struct gpt_header h;
    if (!entries_lba) return false;
    *entries_lba=0;
    if (!back || !primary(front,last_lba,&h) || h.count>GPT_BLOCK/GPT_ENTRY ||
        memcmp(front,back,16) || le32(back+16)!=crc32(back,92,true) || le32(back+20) ||
        le64(back+24)!=last_lba || le64(back+32)!=1 ||
        memcmp(front+40,back+40,32) || memcmp(front+80,back+80,12)) return false;
    uint64_t addr=le64(back+72);
    if (addr<=h.last || addr<last_lba-GPT_PAGES || addr>=last_lba) return false;
    *entries_lba=(uint32_t)addr;
    return true;
}
