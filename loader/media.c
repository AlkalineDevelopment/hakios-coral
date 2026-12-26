// SPDX-License-Identifier: MIT
// Temporary polled UFSHCI transfer list. No filesystem or block-device interface.
#include "media.h"
#include "request.h"
#include <string.h>

extern __attribute__((visibility("hidden"))) const uint8_t image_start[], image_end[];
struct dma_area {
    _Alignas(1024) struct trd tr[32];
    _Alignas(128) struct ucd uc;
    uint32_t after_uc;
    _Alignas(4096) uint8_t data[GPT_BLOCK];
    uint32_t after_data;
};
static struct dma_area area;
_Static_assert(offsetof(struct dma_area, uc) == 1024, "UCD follows the 32 transfer slots");
_Static_assert(offsetof(struct dma_area, data) == 4096, "single aligned read buffer");
_Static_assert(_Alignof(struct dma_area) == 4096, "controller DMA alignment");
static uint8_t entries[GPT_PAGES * GPT_BLOCK];
static const uint32_t sentinel = 0x1ac0be57;

static inline void fence(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static inline uint32_t reg(unsigned offset)
{
    uint32_t v = *(const volatile uint32_t *)(uintptr_t)(CORAL_UFS_BASE+offset);
    fence();
    return v;
}

static bool silent(void)
{
    return !reg(HC_DB) && !reg(HC_TM_DB);
}

static bool ready(void)
{
    return reg(HC_HCE) == 1 && (reg(HC_HCS) & 15) == 15 && !reg(HC_TM_RUN) && silent();
}

// Only run/stop, two transfer-list words and the slot-0 doorbell can be written.
#define STORE(offset, value) do { \
    fence(); *(volatile uint32_t *)(uintptr_t)(CORAL_UFS_BASE+(offset)) = (value); fence(); \
} while (0)

static bool pointing_to(uint32_t low, uint32_t high)
{
    return reg(HC_RUN) == 1 && reg(HC_LIST) == low && reg(HC_LIST_HI) == high;
}

static bool switch_to(uint32_t low, uint32_t high)
{
    if (!ready()) return false;
    STORE(HC_RUN, 0);
    if (reg(HC_RUN) || !silent()) return false;
    STORE(HC_LIST, low);
    STORE(HC_LIST_HI, high);
    if (reg(HC_LIST) != low || reg(HC_LIST_HI) != high || !silent()) return false;
    STORE(HC_RUN, 1);
    return pointing_to(low, high) && silent();
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static uint32_t execute(unsigned step, struct media_result *out)
{
    const uintptr_t cmd = (uintptr_t)&area.uc, data = (uintptr_t)area.data;
    out->step = step;
    if (!pointing_to((uint32_t)(uintptr_t)area.tr,0) || !silent()) return 10;
    memset(&area, 0, sizeof(area));
    area.after_uc = area.after_data = sentinel;
    if (!prepare_request(area.tr, &area.uc, step, cmd, data)) return 11;
    fence();
    if (!permitted(area.tr, &area.uc, step, cmd, data) || !ready() ||
        !pointing_to((uint32_t)(uintptr_t)area.tr,0)) return 12;
    STORE(HC_DB, 1);
    out->commands++;
    uint64_t start = ticks();
    while (reg(HC_DB) & 1) {
        if (ticks()-start >= 19200000u) return 13;
    }
    fence();
    if (!silent() || area.after_uc != sentinel || area.after_data != sentinel) return 14;
    return completion(area.tr, &area.uc, step);
}

static uint32_t query(struct media_result *out)
{
    uint32_t rc = execute(0,out);
    if (rc == UNIT_ATTENTION) rc = execute(0,out);
    if (rc) return rc;
    if ((rc = execute(1,out))) return rc;
    out->last_lba = be32(area.data);
    out->block_size = be32(area.data+4);
    if (out->block_size != GPT_BLOCK || out->last_lba < 12 || out->last_lba == UINT32_MAX)
        return 17;
    if ((rc = execute(2,out))) return rc;
    struct gpt_header h;
    if (!primary(area.data, out->last_lba, &h)) return 18;
    out->header_ok = 1;
    // The validated header puts entries at LBA 2. Stop at their rounded length.
    unsigned blocks = (h.count*GPT_ENTRY+GPT_BLOCK-1)/GPT_BLOCK;
    if (!blocks || blocks > GPT_PAGES) return 19;
    for (unsigned i=0; i<blocks; ++i) {
        if ((rc = execute(3+i,out))) return rc;
        memcpy(entries+GPT_BLOCK*i, area.data, GPT_BLOCK);
    }
    if (!partitions(entries, blocks*GPT_BLOCK, &h, &out->table)) return 20;
    out->entries_ok = 1;
    return out->table.used==15 && out->table.matched==15 && !out->table.mismatched ? 0 : 21;
}

void inspect_media(const struct ufs_regs *r, struct media_result *out)
{
    memset(out, 0, sizeof(*out));
    out->code = 1;
    uint64_t original = (uint64_t)r->high<<32 | r->base;
    uintptr_t low = (uintptr_t)image_start, high = (uintptr_t)image_end;
    uintptr_t dma = (uintptr_t)&area;
    // Restrict the first experiment to the two controller profiles tested.
    bool known = (r->ver == 0x300 && r->cap == 0x1587031f) ||
                 (r->ver == 0x400 && r->cap == 0x0107021f);
    if (!known || !idle(r) || r->run != 1 || r->task_run || r->enable != 1 ||
        (r->status & 15) != 15 || !(r->cap & (1u<<24)) || (r->cap & 31) != 31 ||
        r->high ||
        (original+1024 > low && original < high) || dma < low || dma > high ||
        (dma & 4095) || high - dma < sizeof(area) || high > UINT32_MAX ||
        !pointing_to(r->base, r->high) || !ready()) return;
    // Ownership change only while idle. Do not dereference the firmware list.
    memset(&area, 0, sizeof(area));
    out->code = 2;
    if (switch_to((uint32_t)dma,0)) out->code = query(out);
    // Never reuse pending DMA memory or ask the controller to abort a command.
    if (silent() && (out->code != 13) && switch_to(r->base,r->high)) {
        out->restored = 1;
        memset(&area, 0, sizeof(area));
        memset(entries, 0, sizeof(entries));
    }
    if (!out->restored && !out->code) out->code = 22;
}
