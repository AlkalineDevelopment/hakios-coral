// SPDX-License-Identifier: MIT
#include "../loader/bridge.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static void reject(const uint8_t *blob, size_t len)
{
    struct plan bad = {.count = 1};
    assert(!plan_payload(blob, len, &bad));
    assert(bad.count == 0 && bad.top == 0 && bad.entry == 0);
}

static void change(uint8_t *blob, size_t len, const void *where, uint64_t v, size_t n)
{
    uint8_t saved[8];
    uint8_t *dst = blob + ((const uint8_t *)where - blob);
    assert(n <= 8 && dst >= blob && dst+n <= blob+len);
    memcpy(saved, dst, n);
    memcpy(dst, &v, n);
    reject(blob, len);
    memcpy(dst, saved, n);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long length = ftell(file);
    assert(length > 0 && length <= IMAGE_MAX);
    size_t len = (size_t)length;
    uint8_t *blob = malloc(len);
    rewind(file);
    assert(blob && fread(blob, 1, len, file) == len);
    fclose(file);
    struct plan p;
    assert(plan_payload(blob, len, &p));
    assert(p.kernel == blob+32 && p.count >= 2 && p.rd_span == 0x400000);
    printf("PASS layout: segments=%u entry=%#llx rd=%#llx ADT=%#llx args=%#llx top=%#llx\n",
           p.count, (unsigned long long)(ARENA+p.entry), (unsigned long long)(ARENA+p.rd),
           (unsigned long long)(ARENA+p.tree), (unsigned long long)(ARENA+p.args),
           (unsigned long long)(ARENA+p.top));
    for (size_t i = 0; i < 64; i++) {
        reject(blob, i);
        reject(blob, len-1-i);
    }
    change(blob, len, blob, 0, 4);
    change(blob, len, blob+4, UINT32_MAX, 4);
    change(blob, len, blob+8, 'X', 1);
    change(blob, len, blob+24, UINT32_MAX, 4);
    change(blob, len, blob+28, 1, 4);
    change(blob, len, p.ramdisk-24, 'X', 1);
    change(blob, len, p.ramdisk+32, 'Y', 1);
    change(blob, len, p.seed-8, SEED_SIZE-1, 4);
    change(blob, len, blob+len-1, 1, 1);
    const uint8_t *h = p.kernel;
    for (size_t i = 0; i <= 20; i+=4) change(blob, len, h+i, UINT32_MAX, 4);
    const uint8_t *cmd = h + sizeof(struct mach_header_64);
    change(blob, len, cmd, LC_DYLD_CHAINED_FIXUPS, 4);
    change(blob, len, cmd+4, 0, 4);
    change(blob, len, cmd+24, KERNEL_VIRT_BASE-1, 8);
    change(blob, len, cmd+32, UINT64_MAX, 8);
    change(blob, len, cmd+40, UINT64_MAX, 8);
    change(blob, len, cmd+48, UINT64_MAX, 8);
    change(blob, len, cmd+64, UINT32_MAX, 4);
    unsigned threads = 0, segs = 0;
    for (unsigned i = 0; i < ((const struct mach_header_64 *)h)->ncmds; i++) {
        const struct load_command *lc = (const void *)cmd;
        if (lc->cmd == LC_UNIXTHREAD) {
            threads++;
            change(blob, len, cmd+272, KERNEL_VIRT_BASE + p.seg[0].offset, 8);
            change(blob, len, cmd+272, KERNEL_VIRT_BASE + p.entry + 1, 8);
            change(blob, len, cmd+272, UINT64_MAX-3, 8);
            change(blob, len, cmd+8, 1, 4);
        }
        if (lc->cmd == LC_SEGMENT_64 && ++segs == 2) {
            change(blob, len, cmd+24, KERNEL_VIRT_BASE + p.seg[0].offset, 8);
            change(blob, len, cmd+40, 0, 8);
            change(blob, len, cmd+24, KERNEL_VIRT_BASE + RAM_SIZE, 8);
        }
        cmd += lc->cmdsize;
    }
    assert(threads == 1 && segs >= 2);
    puts("PASS malformed XNUP, Mach-O, entry, extent, alias and truncation cases");

    uint8_t *base = mmap(NULL, CORAL_XNU_BYTES, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON, -1, 0);
    assert(base != MAP_FAILED);
    base[p.seg[0].offset-1] = base[p.top] = base[RAM_SIZE+PANIC_LOG_SIZE] = 0xa5;
    memset(base+p.tree, 0x5a, p.top-p.tree);
    assert(materialize(base, &p, 19200000, 0));
    assert(base[p.seg[0].offset-1] == 0xa5 && base[p.top] == 0xa5 && base[RAM_SIZE+PANIC_LOG_SIZE] == 0xa5);
    for (unsigned i = 0; i < p.count; i++) {
        const struct segment *s = &p.seg[i];
        assert(!memcmp(base+s->offset, h+s->file, s->filesz));
        for (size_t n=s->filesz; n<s->memsz; n++) assert(!base[s->offset+n]);
    }
    assert(!memcmp(base+p.rd, p.ramdisk, p.ramdisk_size));
    const struct boot_args *a = (const void *)(base+p.args);
    assert(a->revision == 2 && a->version == 2 && a->bootFlags == 0 && a->memSize == RAM_SIZE);
    assert(a->deviceTreeLength < TREE_ROOM && a->deviceTreeLength > NVRAM_BANK_SIZE);
    assert(a->deviceTreeP == KERNEL_VIRT_BASE+p.tree && a->physBase == ARENA && a->memSizeActual == RAM_SIZE);
    assert(a->topOfKernelData == ARENA+p.top && a->video.v_baseAddr == CORAL_FB &&
           a->video.v_rowBytes == PITCH && a->video.v_width == WIDTH && a->video.v_height == HEIGHT);
#if CORAL_FTS == 3
    assert(!strcmp(a->commandLine, "-v debug=0x8 cpus=1 console_screen=1 rd=md0 coral_fts=3 buttons=1 buttons_steps=5"));
#elif CORAL_FTS == 2
    assert(!strcmp(a->commandLine, "-v debug=0x8 cpus=1 console_screen=1 rd=md0 coral_fts=2"));
#elif CORAL_FTS == 1
    assert(!strcmp(a->commandLine, "-v debug=0x8 cpus=1 console_screen=1 rd=md0 coral_fts=1"));
#elif defined(CORAL_BUTTONS)
    assert(!strcmp(a->commandLine, "-v debug=0x8 cpus=1 console_screen=1 rd=md0 buttons=1 buttons_steps=5"));
#else
    assert(!strcmp(a->commandLine, "-v debug=0x8 cpus=1 console_screen=1 rd=md0"));
#endif
    puts("PASS hardware boot arguments, loaded bytes, BSS, RAM disk and guards");
    munmap(base, CORAL_XNU_BYTES);
    free(blob);
    return 0;
}
