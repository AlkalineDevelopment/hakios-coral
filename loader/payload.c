// SPDX-License-Identifier: MIT
// Rigid, read-only planning pass. Never touch destination RAM during parsing.
#include "bridge.h"
#include <string.h>

struct cursor {
    const uint8_t *next;
    size_t left;
};

static bool zero(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) if (p[i]) return false;
    return true;
}

static bool item(struct cursor *c, const char *name, const uint8_t **data, size_t *size)
{
    struct payload_entry e;
    if (c->left < sizeof(e)) return false;
    memcpy(&e, c->next, sizeof(e));
    size_t n = strlen(name), padded = ((uint64_t)e.size + 15) & ~15ULL;
    if (n >= sizeof(e.name) || memcmp(e.name, name, n) ||
        !zero((const uint8_t *)e.name + n, sizeof(e.name)-n) || !e.size || e.reserved ||
        padded > c->left - sizeof(e)) return false;
    *size = e.size;
    *data = c->next + sizeof(e);
    if (!zero(*data + e.size, padded - e.size)) return false;
    c->left -= sizeof(e) + padded;
    c->next += sizeof(e) + padded;
    return true;
}

static bool segment(struct plan *p, const uint8_t *data, size_t size)
{
    struct segment_command_64 s;
    if (size < sizeof(s)) return false;
    memcpy(&s, data, sizeof(s));
    if (sizeof(s) + (uint64_t)s.nsects * sizeof(struct section_64) != size ||
        s.filesize > s.vmsize || s.fileoff > p->kernel_size ||
        s.filesize > p->kernel_size - s.fileoff) return false;
    if (!s.vmsize) return true;
    if (p->count >= MAX_SEGMENTS || s.vmaddr < KERNEL_VIRT_BASE + KERNEL_LINK_OFFSET ||
        (s.vmaddr | s.vmsize) & (PAGE_SIZE_MAX-1)) return false;
    uint64_t start = s.vmaddr - KERNEL_VIRT_BASE;
    if (start >= RAM_SIZE || s.vmsize > RAM_SIZE - start) return false;
    if (!p->count && (start != KERNEL_LINK_OFFSET + PAGE_SIZE_MAX || s.fileoff ||
                     s.filesize < sizeof(struct mach_header_64) ||
                     memcmp(s.segname, "__TEXT\0", 7))) return false;
    for (unsigned i = 0; i < p->count; ++i) {
        const struct segment *q = p->seg+i;
        if (start < q->offset + q->memsz && q->offset < start + s.vmsize) return false;
        if (s.filesize && q->filesz && s.fileoff < q->file + q->filesz &&
            q->file < s.fileoff + s.filesize) return false;
    }
    p->seg[p->count++] = (struct segment){start, s.fileoff, s.filesize, s.vmsize, s.initprot & 4};
    if (start + s.vmsize > p->rd) p->rd = start + s.vmsize;
    return true;
}

static bool macho(struct plan *p)
{
    struct mach_header_64 h;
    if (p->kernel_size < sizeof(h)) return false;
    memcpy(&h, p->kernel, sizeof(h));
    if (h.magic != MH_MAGIC_64 || h.cputype != 0x0100000c || h.cpusubtype != 0 ||
        h.filetype != 2 || !h.ncmds || h.ncmds > 128 ||
        h.sizeofcmds > p->kernel_size - sizeof(h)) return false;
    const uint8_t *lc = p->kernel + sizeof(h);
    size_t left = h.sizeofcmds;
    for (unsigned i = 0; i < h.ncmds; ++i) {
        struct load_command cmd;
        if (left < sizeof(cmd)) return false;
        memcpy(&cmd, lc, sizeof(cmd));
        if ((cmd.cmdsize & 7) || cmd.cmdsize < sizeof(cmd) || cmd.cmdsize > left) return false;
        switch (cmd.cmd) {
        case LC_SEGMENT_64:
            if (!segment(p, lc, cmd.cmdsize)) return false;
            break;
        case LC_UNIXTHREAD: {
            uint32_t flavor[2];
            uint64_t pc;
            if (cmd.cmdsize != 288 || p->entry) return false;
            memcpy(flavor, lc+8, sizeof(flavor));
            memcpy(&pc, lc+272, sizeof(pc));
            if (flavor[0] != 6 || flavor[1] != 68 || pc < KERNEL_VIRT_BASE + KERNEL_LINK_OFFSET ||
                (pc & 3)) return false;
            p->entry = pc - KERNEL_VIRT_BASE;
            break;
        }
        case 0x2: case 0xb: case 0x1b: case 0x1d: case 0x26: case 0x29: case 0x2a: case 0x32:
            // Symbol tables, UUID, signature and linker metadata contain no load destinations.
            break;
        default:
            return false;
        }
        lc += cmd.cmdsize;
        left -= cmd.cmdsize;
    }
    if (left || !p->entry || !p->count || p->seg[0].filesz < sizeof(h) + h.sizeofcmds) return false;
    for (unsigned i = 0; i < p->count; ++i) {
        const struct segment *s = &p->seg[i];
        if (s->executable && p->entry >= s->offset && p->entry + 4 <= s->offset + s->filesz)
            return true;
    }
    return false;
}

// The smaller system tests still use an ordinary XNUP ramdisk entry.
// rdpages describes the *already assembled* md0, not the APFS block map.
// A zero here always means a full page of known zero bytes.
static bool ramdisk(struct cursor *c, struct plan *p)
{
#ifdef CORAL_RESIDENT
    // kexec places md0 directly in the HakiOS resident slot. The metadata
    // carries the first APFS block and the sparse header for a placement check.
    const uint8_t *meta;
    size_t length;
    uint64_t bytes, address;
    if (!item(c,"rdresident",&meta,&length) || length!=64+4096+64 ||
        memcmp(meta,"CORALRD1",8) || zero(meta+24,32) || !zero(meta+56,8)) return false;
    memcpy(&bytes,meta+8,8);
    memcpy(&address,meta+16,8);
    if (address!=CORAL_MD0 || bytes<=0x401000 || bytes>CORAL_MD0_MAX ||
        bytes%PAGE_SIZE_MAX || (memcmp(meta+64+4096,"HAKIOSSPARSE1\0\0",16) &&
        memcmp(meta+64+4096,"CORALSPARSE2\0\0\0",16) &&
        memcmp(meta+64+4096,"CORALSPARSE3\0\0\0",16) &&
        memcmp(meta+64+4096,"CORALSPARSE4\0\0\0",16) &&
        memcmp(meta+64+4096,"CORALSPARSE5\0\0\0",16)) ||
        memcmp(meta+64+4096+16,"\0\x10\0\0",4)) return false;
    p->ramdisk=meta+64;
    p->ramdisk_size=bytes;
    return true;
#else
    if (item(c, "ramdisk", &p->ramdisk, &p->ramdisk_size)) return true;
#ifdef CORAL_SYSTEM
    const uint8_t *data;
    size_t size;
    if (!item(c, "rdpages", &data, &size) || size < 16 || memcmp(data,"CORALZP1",8)) return false;
    uint32_t pages, present;
    memcpy(&pages,data+8,4);
    memcpy(&present,data+12,4);
    if (!pages || pages > IMAGE_MAX/4096 || pages%4 || !present || present>pages) return false;
    size_t map = (pages+15u) & ~15u;
    if (size != 16 + map + present*4096u) return false;
    const uint8_t *flags = data+16;
    if (flags[0]!=1 || !zero(flags+pages,map-pages)) return false;
    unsigned count=0;
    for (unsigned i=0; i<pages; i++) {
        if (flags[i]>1) return false;
        count+=flags[i];
    }
    if (count!=present) return false;
    p->page_flags=flags;
    p->ramdisk=flags+map;
    p->ramdisk_size=pages*4096u;
    return true;
#else
    return false;
#endif
#endif
}

bool plan_payload(const uint8_t *bytes, size_t len, struct plan *out)
{
    struct plan p = {0};
    struct payload_header h;
    size_t seed_size;
    *out = (struct plan){0};
    if (!bytes || len < sizeof(h) || len > IMAGE_MAX) return false;
    memcpy(&h, bytes, sizeof(h));
    if (h.magic != PAYLOAD_MAGIC || h.size != len - sizeof(h)) return false;
    struct cursor c = {bytes + sizeof(h), h.size};
    if (!item(&c, "kernel", &p.kernel, &p.kernel_size) ||
        !ramdisk(&c, &p) ||
        !item(&c, "seed", &p.seed, &seed_size) || seed_size != SEED_SIZE ||
        zero(p.seed, seed_size) || c.left != sizeof(struct payload_entry) || !zero(c.next, c.left) ||
        p.ramdisk_size < 4096 || p.ramdisk_size % 4096 || memcmp(p.ramdisk+32, "NXSB", 4) ||
        !macho(&p)) return false;
#ifdef CORAL_RESIDENT
    _Static_assert(CORAL_XNU_BASE+RESIDENT_RD_OFFSET==CORAL_MD0,"resident address");
    if (p.rd>RESIDENT_RD_OFFSET) return false;
    p.rd=RESIDENT_RD_OFFSET;
#endif
    p.rd_span = (p.ramdisk_size + PAGE_SIZE_MAX - 1) & ~(PAGE_SIZE_MAX - 1);
    p.tree = p.rd + p.rd_span;
    p.args = p.tree + TREE_ROOM;
    p.top = p.args + PAGE_SIZE_MAX;
    if (p.top + USABLE_FLOOR > RAM_SIZE) return false;
#ifdef CORAL_RESIDENT
    if (p.top + RESIDENT_RD_RESERVE > RAM_SIZE) return false;
#endif
    *out = p;
    return true;
}
