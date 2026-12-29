// SPDX-License-Identifier: MIT
#include "../loader/bridge.h"
#define PANEL_TEXT(x) #x
#define PANEL_STRING(x) PANEL_TEXT(x)
#ifdef CORAL_HZ
#define PANEL_HZ PANEL_STRING(CORAL_HZ)
#else
#define PANEL_HZ "90"
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
#include <target_profile.h>
#ifndef CORAL_NATIVE_SCREEN
#define CORAL_IPHONE_SCREEN
#endif
#endif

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

// Independent walk of the serialized tree, including its final length.
// Treat property names as fixed fields and avoid aligned loads from the ADT.
static uint32_t word(const uint8_t *p)
{
    uint32_t n;
    memcpy(&n,p,4);
    return n;
}

struct tree_counts { unsigned groups, gestures, epochs, units, chips, vnodes, wifi, bt, wlan, serial, screen, artwork; };

static const uint8_t *inspect_node(const uint8_t *p, const uint8_t *end,
                                   int cpu, unsigned depth, struct tree_counts *seen)
{
    assert(depth<=6 && end-p>=8);
    uint32_t props=word(p), children=word(p+4);
    p+=8;
    const char *name=NULL, *state=NULL;
    uint32_t id=UINT32_MAX, reg=UINT32_MAX, small=0, cluster=0;
    uint64_t timebase=0;
#ifdef CORAL_RAM_STARTUP
    unsigned properties=0;
#endif
    for (unsigned i=0; i<props; i++) {
        assert(end-p>=36 && memchr(p,0,32));
        const char *key=(const char *)p;
        uint32_t n=word(p+32);
        p+=36;
        size_t len=((size_t)n+3)&~(size_t)3;
        assert(len<=(size_t)(end-p));
        if (!strcmp(key,"kern.maxvnodes")) {
            assert(name && depth==1 && !strcmp(name,"defaults") && n==4 && word(p)==32768);
            ++seen->vnodes;
        }
        // The panel stays 1440 x 3040 in boot_args. Only iOS sees this size.
        if (!strcmp(key,"display-size")) {
            assert(name && depth==1 && !strcmp(name,"chosen") && n==8);
#ifdef CORAL_IPHONE_SCREEN
            assert(word(p)==828 && word(p+4)==1792);
#else
            assert(word(p)==WIDTH && word(p+4)==HEIGHT);
#endif
            seen->screen|=1;
        }
        if (!strcmp(key,"display-scale")) {
            assert(name && depth==1 && !strcmp(name,"chosen") && n==4);
#ifdef CORAL_IPHONE_SCREEN
            assert(word(p)==2);
#else
            assert(word(p)==3);
#endif
            seen->screen|=2;
        }
        if (!strncmp(key,"artwork-",8)) {
            assert(name && depth==1 && !strcmp(name,"product"));
            if (!strcmp(key,"artwork-scale-factor")) assert(n==4 && word(p)==2);
            if (!strcmp(key,"artwork-device-subtype")) assert(n==4 && word(p)==1792);
            if (!strcmp(key,"artwork-display-gamut")) assert(n==5 && !memcmp(p,"sRGB",5));
            seen->artwork++;
        }
        if (!strcmp(key,"home-button-type")) {
            assert(name && depth==1 && !strcmp(name,"buttons") && n==4 && word(p)==2);
            seen->gestures++;
        }
        if (!strcmp(key,"boot-epoch")) {
            assert(name && depth==1 && !strcmp(name,"chosen") && n==8);
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
            uint64_t when;
            memcpy(&when,p,sizeof(when));
            assert(when && when==CORAL_STAGE_EPOCH);
#endif
            seen->epochs++;
        }
        if (!strcmp(key,"unique-chip-id")) {
            assert(name && depth==1 && !strcmp(name,"chosen") && n==8);
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
            uint64_t unit;
            memcpy(&unit,p,sizeof(unit));
            assert(unit && unit!=UINT64_MAX && unit==CORAL_LAB_UNIT);
#endif
            ++seen->units;
        }
        if (!strcmp(key,"chip-id")) {
            assert(name && depth==1 && !strcmp(name,"chosen") && n==4 && word(p)==0x8150);
            ++seen->chips;
        }
        assert(strcmp(key,"mlb-serial-number"));
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP) && !defined(CORAL_VIRT)
        static const uint8_t wifi[]=CORAL_LAB_WIFI,bt[]=CORAL_LAB_BT;
        static const char lab[32]=CORAL_LAB_LABEL;
        if (!strcmp(key,"serial-number")) {
            assert(depth==0 && n==32 && !memcmp(p,lab,32));
            assert(!memcmp(p,"LAB",3) && strlen(lab)==12);
            seen->serial++;
        }
        if (!strcmp(key,"mac-address-wifi0") || !strcmp(key,"mac-address-bluetooth0")) {
            assert(name && !strcmp(name,"chosen") && depth==1);
            assert(n==6 && (p[0]&3)==2 && memcmp(wifi,bt,6));
            if (!strcmp(key,"mac-address-wifi0")) {
                assert(!memcmp(p,wifi,6));
                seen->wifi++;
            } else {
                assert(!memcmp(p,bt,6));
                seen->bt++;
            }
        }
        if (!strcmp(key,"local-mac-address")) {
            assert(name && !strcmp(name,"wlan") && depth==1 && !children);
            assert(n==6 && !memcmp(p,wifi,6));
            seen->wlan++;
        }
#else
        assert(strcmp(key,"serial-number") && strcmp(key,"mac-address-wifi0") &&
               strcmp(key,"mac-address-bluetooth0") && strcmp(key,"local-mac-address"));
#endif
        assert(strcmp(key,"opposed-power-vol-buttons"));
        if (!strcmp(key,"name") || (cpu>=0 && !strcmp(key,"state"))) {
            assert(n && p[n-1]==0 && strlen((const char *)p)+1==n);
            if (key[0]=='n') name=(const char *)p;
            else state=(const char *)p;
        } else if (cpu>=0) {
            if (!strcmp(key,"cpu-id")) { assert(n==4); id=word(p); }
            if (!strcmp(key,"reg")) { assert(n==4); reg=word(p); }
            if (!strcmp(key,"small-core")) { assert(n==4); small=word(p); }
            if (!strcmp(key,"cluster-type")) { assert(n==4); cluster=word(p); }
            if (!strcmp(key,"timebase-frequency")) { assert(n==8); memcpy(&timebase,p,8); }
        }
#ifdef CORAL_RAM_STARTUP
        if (!depth) {
            if (!strcmp(key,"target-type")) { assert(n==5 && !memcmp(p,"N104",5)); properties|=1; }
            if (!strcmp(key,"model")) { assert(n==11 && !memcmp(p,"iPhone12,1",11)); properties|=2; }
            if (!strcmp(key,"platform-name")) { assert(n==7 && !memcmp(p,"sm8150",7)); properties|=4; }
        } else if (name && depth==1 && !strcmp(name,"product")) {
            if (!strcmp(key,"unique-model")) { assert(n==7 && !memcmp(p,"N104AP",7)); properties|=1; }
            if (!strcmp(key,"sub-product-type")) { assert(n==11 && !memcmp(p,"iPhone12,1",11)); properties|=2; }
        }
#endif
        p+=len;
    }
    assert(name);
#ifdef CORAL_RAM_STARTUP
    if (!depth) assert(properties==7);
    if (depth==1 && !strcmp(name,"product")) assert(properties==3);
#endif
    bool cpus=!strcmp(name,"cpus");
    if (cpus) {
        assert(depth==1 && children==CORAL_CORES);
        seen->groups++;
    }
    if (cpu>=0) {
        char unit[16];
        snprintf(unit,sizeof(unit),"cpu%d",cpu);
#ifdef CORAL_PRIME
        unsigned physical=7-(unsigned)cpu;
#else
        unsigned physical=(unsigned)cpu;
#endif
        bool little=CORAL_CORES==8 && physical<4;
        assert(!strcmp(name,unit) && children==0 && state);
        assert(id==(unsigned)cpu && reg==(physical<<8) && timebase==19200000);
        assert(!strcmp(state,cpu?"waiting":"running"));
        assert(small==little && cluster==(little?'E':'P'));
    }
    for (unsigned i=0; i<children; i++)
        p=inspect_node(p,end,cpus?(int)i:-1,depth+1,seen);
    return p;
}

int main(int argc, char **argv)
{
#ifdef CORAL_SYSTEM
    assert(argc == 3);
#else
    assert(argc == 2);
#endif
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
    assert(p.kernel == blob+32 && p.count >= 2);
#ifdef CORAL_SYSTEM
    assert(p.rd_span == p.ramdisk_size && p.rd_span > 0x401000);
    if (p.page_flags) {
        change(blob,len,p.page_flags-16,'X',1);
        change(blob,len,p.page_flags-8,UINT32_MAX,4);
        change(blob,len,p.page_flags-4,0,4);
        change(blob,len,p.page_flags,0,1);
        change(blob,len,p.page_flags+1,2,1);
        change(blob,len,p.page_flags+2,!p.page_flags[2],1);
    }
#else
#ifdef CORAL_GPU
    assert(p.rd_span == 0x1000000);
#else
    assert(p.rd_span == 0x400000);
#endif
#endif
    printf("PASS layout: segments=%u entry=%#llx rd=%#llx ADT=%#llx args=%#llx top=%#llx\n",
           p.count, (unsigned long long)(CORAL_XNU_BASE+p.entry), (unsigned long long)(CORAL_XNU_BASE+p.rd),
           (unsigned long long)(CORAL_XNU_BASE+p.tree), (unsigned long long)(CORAL_XNU_BASE+p.args),
           (unsigned long long)(CORAL_XNU_BASE+p.top));
    for (size_t i = 0; i < 64; i++) {
        reject(blob, i);
        reject(blob, len-1-i);
    }
    change(blob, len, blob, 0, 4);
    change(blob, len, blob+4, UINT32_MAX, 4);
    change(blob, len, blob+8, 'X', 1);
    change(blob, len, blob+24, UINT32_MAX, 4);
    change(blob, len, blob+28, 1, 4);
#ifdef CORAL_RESIDENT
    assert(p.rd==RESIDENT_RD_OFFSET && !p.page_flags && p.rd_span==p.ramdisk_size);
    change(blob,len,p.ramdisk-88,'X',1);
    change(blob,len,p.ramdisk-64,'X',1);
    change(blob,len,p.ramdisk-56,UINT64_MAX,8);
    change(blob,len,p.ramdisk-56,p.ramdisk_size-1,8);
    change(blob,len,p.ramdisk-48,CORAL_MD0+4096,8);
    change(blob,len,p.ramdisk-8,1,1);
    change(blob,len,p.ramdisk+4096,'X',1);
#else
    change(blob, len, p.page_flags ? p.page_flags-40 : p.ramdisk-24, 'X', 1);
#endif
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
#ifdef CORAL_RESIDENT
    assert(!materialize(base,&p,19200000,0));
    file=fopen(argv[2],"rb");
    assert(file && fread(base+p.rd,1,p.ramdisk_size,file)==p.ramdisk_size);
    fclose(file);
    base[p.rd+0x400000]^=1;
    assert(!materialize(base,&p,19200000,0));
    base[p.rd+0x400000]^=1;
    assert(base[p.tree]==0x5a && base[p.seg[0].offset]==0);
    puts("PASS absent or misplaced resident disk rejected before writes");
#endif
    assert(materialize(base, &p, 19200000, 0));
    assert(base[p.seg[0].offset-1] == 0xa5 && base[p.top] == 0xa5 && base[RAM_SIZE+PANIC_LOG_SIZE] == 0xa5);
    for (unsigned i = 0; i < p.count; i++) {
        const struct segment *s = &p.seg[i];
        assert(!memcmp(base+s->offset, h+s->file, s->filesz));
        for (size_t n=s->filesz; n<s->memsz; n++) assert(!base[s->offset+n]);
    }
#ifdef CORAL_SYSTEM
    assert(!memcmp(base+p.rd+0x400000, "HAKIOSSPARSE1\0\0", 16) ||
           !memcmp(base+p.rd+0x400000, "CORALSPARSE2\0\0\0", 16) ||
           !memcmp(base+p.rd+0x400000, "CORALSPARSE3\0\0\0", 16) ||
           !memcmp(base+p.rd+0x400000, "CORALSPARSE4\0\0\0", 16) ||
           !memcmp(base+p.rd+0x400000, "CORALSPARSE5\0\0\0", 16));
    assert(!memcmp(base+p.rd+0x400010, "\0\x10\0\0", 4));
    file=fopen(argv[2],"rb");
    assert(file);
    uint8_t page[4096];
    for (size_t at=0;at<p.ramdisk_size;at+=sizeof(page)) {
        assert(fread(page,1,sizeof(page),file)==sizeof(page));
        assert(!memcmp(base+p.rd+at,page,sizeof(page)));
    }
    assert(fgetc(file)==EOF && !ferror(file));
    fclose(file);
    puts("PASS reconstructed md0 matches the complete input byte for byte");
#else
    assert(!memcmp(base+p.rd, p.ramdisk, p.ramdisk_size));
#endif
    const struct boot_args *a = (const void *)(base+p.args);
    assert(a->revision == 2 && a->version == 2 && a->bootFlags == 0 && a->memSize == RAM_SIZE);
    assert(a->deviceTreeLength < TREE_ROOM && a->deviceTreeLength > NVRAM_BANK_SIZE);
    const uint8_t *end=base+p.tree+a->deviceTreeLength;
    struct tree_counts seen={0};
    assert(inspect_node(base+p.tree,end,-1,0,&seen)==end && seen.groups==1);
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP) && !defined(CORAL_VIRT)
    assert(seen.vnodes==1);
    puts("PASS physical DSU /defaults kern.maxvnodes = 32768");
    assert(seen.serial==1 && seen.wifi==1 && seen.bt==1 && seen.wlan==1);
    puts("PASS private lab label, chosen address pair and matching /wlan address");
#else
    assert(!seen.vnodes);
#endif
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
    assert(seen.gestures==1 && seen.epochs==1 && seen.units==1 && seen.chips==1);
#else
    assert(!seen.gestures && !seen.epochs && !seen.units && !seen.chips);
#endif
    assert(seen.screen==3);
#ifdef CORAL_IPHONE_SCREEN
#define ONE(name,...) +1
    assert(seen.artwork>=2 && seen.artwork==0 OS_ARTWORK(ONE));
#undef ONE
    puts("PASS iPhone 11 screen 828 x 1792 at 2 with its artwork class");
#else
    assert(!seen.artwork);
#endif
    puts("PASS bounded ADT walk, Aff1 CPU addresses, states, clusters and timebase");
    assert(a->deviceTreeP == KERNEL_VIRT_BASE+p.tree && a->physBase == CORAL_XNU_BASE && a->memSizeActual == RAM_SIZE);
    assert(a->topOfKernelData == CORAL_XNU_BASE+p.top && a->video.v_baseAddr == CORAL_FB &&
           a->video.v_rowBytes == PITCH && a->video.v_width == WIDTH && a->video.v_height == HEIGHT);
#if CORAL_CORES > 1
    char command[BOOT_LINE_LENGTH];
    snprintf(command,sizeof(command),"-v debug=0x8 cpus=%u console_screen=1 rd=md0%s",
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
             CORAL_CORES," coral_first=7 coral_dsu=1 coral_reset_after=0 coral_guard=1"
#ifdef CORAL_QUEUE_TEST
             " coral_qtest=1"
#else
             " coral_qtest=0"
#endif
#ifdef CORAL_BAR_LOG
             " coral_bar_log=1 exec_log=PerfPowerServices"
#endif
#if defined(CORAL_REWRITE) && CORAL_REWRITE
             " coral_rewrite=1"
#elif defined(CORAL_REWRITE)
             " coral_rewrite=0"
#endif
             " exec_deny=PerfPowerServices,driverkitd fb_hz=" PANEL_HZ
#ifdef CORAL_USB
             " tl_console=1"
#endif
             " exec_env=backboardd:CA_DISABLE_ASYNCHRONOUS=1"
#ifdef CORAL_GPU
             " metal_gmem=1 metal_procs=" CORAL_METAL_CLIENTS
#endif
             );
#elif defined(CORAL_RAM_STARTUP)
             CORAL_CORES," coral_first=7 apfs_sparse=4194304 launchd_unsecure_cache=1"
             " exec_deny=PerfPowerServices,driverkitd coral_reset_after="
#ifdef CORAL_QEMU_WINDOW
             "0"
#else
             "420"
#endif
             " exec_env=backboardd:CA_DISABLE_ASYNCHRONOUS=1");
#elif defined(CORAL_SYSTEM)
             CORAL_CORES," coral_first=7 apfs_sparse=4194304 launchd_unsecure_cache=1");
#elif defined(CORAL_BENCH)
             CORAL_CORES," coral_first=7 coral_dsu=1 coral_reset_after=180 coral_guard=1 coral_qtest=1 coral_bench=1");
#elif defined(CORAL_DSU)
             CORAL_CORES," coral_first=7 coral_dsu=1 coral_reset_after=180");
#elif defined(CORAL_UFS)
             CORAL_CORES," coral_first=7 coral_reset_after=90");
#elif defined(CORAL_PRIME)
             CORAL_CORES," coral_first=7");
#else
             CORAL_CORES,CORAL_CORES==8 ? " coral_spill=1" : "");
#endif
    assert(!strcmp(a->commandLine,command));
#if (defined(CORAL_RAM_STARTUP) || defined(CORAL_BENCH)) && !defined(CORAL_VIRT)
    assert(!p.tsens && !p.gauge && !p.digitizer && !p.osm);
    p.digitizer=true;
    assert(materialize(base,&p,19200000,0));
    assert(!strcmp(a->commandLine,command));
    p.digitizer=false;
#ifdef CORAL_DSU
    assert(!p.ufs_dma);
    p.ufs_dma=0x844f0000;
    assert(!materialize(base,&p,19200000,0));
    p.ufs_dma=0x842f4000;
    assert(!materialize(base,&p,19200000,0));
    p.ufs_dma=0x842f0000;
    assert(materialize(base,&p,19200000,0));
    p.ufs_dma=0x800b4000;
    assert(materialize(base,&p,19200000,0));
    strcat(command," coral_qpool=0x210000 coral_ufs_dma=0x800b4000");
    assert(!strcmp(a->commandLine,command));
#endif
    p.tsens=true;
    assert(materialize(base,&p,19200000,0));
    assert(strlen(command)+sizeof(" coral_tsens=1")<=sizeof(command));
    strcat(command," coral_tsens=1");
    assert(!strcmp(a->commandLine,command));
    p.gauge=true;
    assert(materialize(base,&p,19200000,0));
    assert(strlen(command)+sizeof(" coral_gauge=1")<=sizeof(command));
    strcat(command," coral_gauge=1");
    assert(!strcmp(a->commandLine,command));
    p.digitizer=true;
    assert(materialize(base,&p,19200000,0));
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
    assert(strlen(command)+sizeof(" coral_fts=4 buttons=1 buttons_steps=5")<=sizeof(command));
    strcat(command," coral_fts=4 buttons=1 buttons_steps=5");
#else
    assert(strlen(command)+sizeof(" coral_fts=4")<=sizeof(command));
    strcat(command," coral_fts=4");
#endif
    assert(!strcmp(a->commandLine,command));
#ifdef CORAL_DSU
    p.osm=true;
    assert(materialize(base,&p,19200000,0));
#ifdef CORAL_ACTIVE_CLOCKS
    strcat(command," coral_osm=2");
#else
    strcat(command," coral_osm=3");
#endif
    assert(!strcmp(a->commandLine,command));
    p.skin=true;
    assert(materialize(base,&p,19200000,0));
    strcat(command," coral_skin=1");
    assert(!strcmp(a->commandLine,command));
    p.fcc=true;
    assert(materialize(base,&p,19200000,0));
    strcat(command," coral_fcc=1");
    assert(!strcmp(a->commandLine,command));
    p.lmh=true;
    assert(materialize(base,&p,19200000,0));
    strcat(command," coral_lmh=1");
    assert(!strcmp(a->commandLine,command));
#ifdef CORAL_GPU
    p.gpu=0x1000;
    assert(materialize(base,&p,19200000,0));
    assert(!strcmp(a->commandLine+strlen(command)," coral_gpu=0x1000"));
    p.gpu=0x1000|0x3a5;
    assert(materialize(base,&p,19200000,0));
    assert(!strcmp(a->commandLine+strlen(command)," coral_gpu=0x13a5"));
    p.gpu=0;
#else
    p.gpu=0x1000;
    assert(materialize(base,&p,19200000,0));
    assert(!strcmp(a->commandLine,command));
#endif
    p.fcc=false;
    assert(materialize(base,&p,19200000,0));
    assert(!strstr(a->commandLine,"coral_lmh="));
    p.ufs_dma=0;
    assert(materialize(base,&p,19200000,0));
    assert(!strstr(a->commandLine,"coral_osm="));
    assert(!strstr(a->commandLine,"coral_lmh="));
#endif
#elif defined(CORAL_UFS)
    assert(!p.ufs_dma && !p.tsens);
    p.tsens=true;
    assert(materialize(base,&p,19200000,0));
    assert(!strstr(a->commandLine,"coral_ufs_dma="));
    assert(strstr(a->commandLine," coral_tsens=1"));
    const uint32_t invalid[]={0x7fffc000,0x80000001,0x84500000,0xc0000000};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i) {
        p.ufs_dma=invalid[i];
        assert(!materialize(base,&p,19200000,0));
    }
    p.ufs_dma=0x800b4000;
    assert(materialize(base,&p,19200000,0));
    strcat(command," coral_ufs_dma=0x800b4000 coral_tsens=1");
    assert(!strcmp(a->commandLine,command));
#endif
#elif CORAL_FTS == 3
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
