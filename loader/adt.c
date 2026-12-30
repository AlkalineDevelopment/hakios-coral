// SPDX-License-Identifier: MIT
// Convert the verified Coral FDT facts into XNU's little-endian boot interface.
#include "bridge.h"
#include "ufs_regs.h"
#include <string.h>

#define str_len strlen
#include <nvram.c> // pinned HakiOS helper, in-memory CHRP image only
#undef str_len

// XNU reads a count-prefixed tree. Emit each node's properties before any children.
struct writer {
    uint8_t *p, *end;
    uint8_t *parent[6];
    unsigned depth;
    bool bad;
};

static void increment(uint8_t *p)
{
    uint32_t count;
    memcpy(&count, p, 4);
    ++count;
    memcpy(p, &count, 4);
}

static void prop(struct writer *w, const char *name, const void *v, uint32_t len)
{
    size_t padded = ((size_t)len + 3) & ~(size_t)3;
    size_t n = strlen(name);
    if (w->bad || !w->depth || n >= 32 || (size_t)(w->end - w->p) < 36 + padded) {
        w->bad = true;
        return;
    }
    increment(w->parent[w->depth - 1]);
    // The entire tree reservation was zeroed before the first node.
    memcpy(w->p, name, n);
    memcpy(w->p + 32, &len, 4);
    memcpy(w->p + 36, v, len);
    w->p += 36 + padded;
}

static void string(struct writer *w, const char *name, const char *s)
{
    prop(w, name, s, (uint32_t)strlen(s)+1);
}
static void u32(struct writer *w, const char *name, uint32_t v) { prop(w, name, &v, 4); }
static void u64(struct writer *w, const char *name, uint64_t v) { prop(w, name, &v, 8); }

static void begin(struct writer *w, const char *name)
{
    if (w->bad || w->depth >= 6 || (size_t)(w->end - w->p) < 8) {
        w->bad = true;
        return;
    }
    if (w->depth) increment(w->parent[w->depth-1] + 4);
    w->parent[w->depth++] = w->p;
    w->p += 8;
    string(w, "name", name);
}

static void end(struct writer *w)
{
    if (!w->depth) w->bad = true;
    else --w->depth;
}

#define UART_HANDLE 0x75617274
#define STRING_INNER(x) #x
#define STRING(x) STRING_INNER(x)
#ifdef CORAL_VIRT
#define CONDUIT "hvc"
#define EARLY_ARGS "-v debug=0x8 serial=3 "
#else
#define CONDUIT "smc"
#define EARLY_ARGS "-v debug=0x8 "
#endif

#ifdef CORAL_RAM_STARTUP
// Use the existing phone's software composition setting for backboardd.
// The kernel leaves it out while a Metal plug-in is named. backboardd always
// gets that plug-in and these programs get it too. Others see no device.
#ifdef CORAL_GPU
// metal_gmem: the GPU draws in tiles, in its own memory. At first that lost the
// picture under blended layers for single frames, black boxes around labels and
// widgets (run 112): the driver looked for it at another chip's address, see
// patches/metal/0009. Run 255, GPU time of a frame without and with tiles: App
// Library 9.4 and 7.9 ms, Settings 6.6 and 4.8, apps 6.1 and 5.2. The GPU's own
// sorting of draws by tile won nothing on top (7.9, 4.5, 5.3) and stays off, as
// on other phones it lost a window in every other frame.
#ifndef CORAL_TILES
#define CORAL_TILE_ARGS ""
#elif CORAL_TILES==1
#define CORAL_TILE_ARGS " metal_gmem=1"
#else
// In turns: tiles with the GPU's own sorting of the draws by tile, tiles without it, no tiles
#define CORAL_TILE_ARGS " metal_gmem=1 metal_gmem_binning=1 metal_gmem_cycle=0,16,2147483648@8"
#endif
// A build with the camera's messages has every step of a slow picture timed on the GPU.
#ifdef CORAL_CAMERA_LOG
#define CORAL_FPS_ARGS " metal_fps=passes"
#else
#define CORAL_FPS_ARGS ""
#endif
#define CORAL_CA_ARGS " exec_env=backboardd:CA_DISABLE_ASYNCHRONOUS=1 metal_procs=" CORAL_METAL_CLIENTS CORAL_FPS_ARGS CORAL_TILE_ARGS
#else
#define CORAL_CA_ARGS " exec_env=backboardd:CA_DISABLE_ASYNCHRONOUS=1"
#endif
#endif
#ifdef CORAL_SYSTEM
#if !defined(CORAL_PRIME) || CORAL_CORES != 8
#error "The sparse system test requires the eight-core prime profile"
#endif
#include <system_profile.h>
#ifdef CORAL_RAM_STARTUP
#ifndef CORAL_RESIDENT
#error "The timed iOS startup trial requires resident md0"
#endif
#ifdef CORAL_VM_TRACE
#ifndef CORAL_VIRT
#error "A read-through disk is supported only by the QEMU HVC fixture"
#endif
#define ARGS EARLY_ARGS CORAL_SYSTEM_ARGS " exec_deny=PerfPowerServices,driverkitd coral_reset_after=5400 virtio_blk=1" CORAL_CA_ARGS
#elif defined(CORAL_QEMU_WINDOW)
// QEMU observation has no phone-style auto-reset. The host stops a hung guest.
#define ARGS EARLY_ARGS CORAL_SYSTEM_ARGS " exec_deny=PerfPowerServices,driverkitd coral_reset_after=0" CORAL_CA_ARGS
#else
#define ARGS EARLY_ARGS CORAL_SYSTEM_ARGS " exec_deny=PerfPowerServices,driverkitd coral_reset_after=420" CORAL_CA_ARGS
#endif
#else
#define ARGS EARLY_ARGS CORAL_SYSTEM_ARGS
#endif
#else
#ifdef CORAL_PRIME
#define POLICY " coral_first=7"
#elif CORAL_CORES == 8
#define POLICY " coral_spill=1"
#else
#define POLICY ""
#endif
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
// iOS has a layout and artwork only for a screen that matches its identity.
// The framebuffer driver scales each swap to the real panel. Build with
// CORAL_NATIVE_SCREEN to report the panel itself again.
#ifndef CORAL_NATIVE_SCREEN
#define CORAL_IPHONE_SCREEN
#endif
#if !defined(CORAL_UFS) || !defined(CORAL_PRIME) || CORAL_CORES != 8 || defined(CORAL_VIRT) || defined(CORAL_RESIDENT)
#error "DSU startup requires a direct eight-core Coral UFS boot"
#endif
#ifdef CORAL_QUEUE_TEST
#define CORAL_Q_ARGS " coral_qtest=1"
#else
#define CORAL_Q_ARGS " coral_qtest=0"
#endif
#ifdef CORAL_BAR_LOG
#if !defined(CORAL_QUEUE_TEST) || !defined(CORAL_ACTIVE_CLOCKS)
#error "The progress log requires the performance profile"
#endif
#define CORAL_BAR_ARGS " coral_bar_log=1 exec_log=PerfPowerServices"
#else
#define CORAL_BAR_ARGS ""
#endif
// The kernel holds the same table for both values. Only this word differs
// between a boot with the rewritten cache and one with the emulator alone.
#ifdef CORAL_REWRITE
#if CORAL_REWRITE != 0 && CORAL_REWRITE != 1
#error "CORAL_REWRITE must be 0 or 1"
#endif
#define CORAL_REWRITE_ARGS " coral_rewrite=" STRING(CORAL_REWRITE)
#else
#define CORAL_REWRITE_ARGS ""
#endif
// The kernel sends the panel its 90 Hz command and tells iOS the same rate.
#ifndef CORAL_HZ
#define CORAL_HZ 90
#endif
// Two processors copy a finished frame to the panel's memory and not four: that took
// all the big cores at once from the app that draws the next one.
#define CORAL_HZ_ARGS " fb_threads=2 fb_hz=" STRING(CORAL_HZ)
// With the cable's log the display driver's own lines go to the console too.
#ifdef CORAL_USB
#define CORAL_USB_ARGS " tl_console=1 msgbuf=1048576"
#else
#define CORAL_USB_ARGS ""
#endif
// The slider and the screen's off and dim states reach the panel (backlight=2).
#define CORAL_LIGHT_ARGS " backlight=2 bl_level=500"
// The sensor processor, by the audio DSP's driver (patches/0068).
#ifdef CORAL_SENSORS
#ifdef CORAL_SENSOR_LOG
#define CORAL_SENSOR_ARGS " adsp=1 sensors=1 sensors_log=1" // user/trace.h
#else
#define CORAL_SENSOR_ARGS " adsp=1 sensors=1"
#endif
#else
#define CORAL_SENSOR_ARGS ""
#endif
#define ARGS EARLY_ARGS "cpus=8 console_screen=1 rd=md0" POLICY " coral_dsu=1 coral_reset_after=0 coral_guard=1" CORAL_Q_ARGS CORAL_BAR_ARGS CORAL_REWRITE_ARGS \
    " exec_deny=PerfPowerServices,driverkitd" CORAL_LIGHT_ARGS CORAL_SENSOR_ARGS CORAL_HZ_ARGS CORAL_USB_ARGS CORAL_CA_ARGS
#elif defined(CORAL_BENCH)
#if !defined(CORAL_DSU) || !defined(CORAL_ACTIVE_CLOCKS) || defined(CORAL_RAM_STARTUP) || defined(CORAL_VIRT)
#error "The cache benchmark requires the mount-only physical DSU image"
#endif
#define ARGS EARLY_ARGS "cpus=8 console_screen=1 rd=md0" POLICY " coral_dsu=1 coral_reset_after=180 coral_guard=1 coral_qtest=1 coral_bench=1"
#elif defined(CORAL_DSU)
#define ARGS EARLY_ARGS "cpus=8 console_screen=1 rd=md0" POLICY " coral_dsu=1 coral_reset_after=180"
#elif defined(CORAL_UFS)
#define ARGS EARLY_ARGS "cpus=8 console_screen=1 rd=md0" POLICY " coral_reset_after=90"
#elif CORAL_FTS == 3
#define ARGS EARLY_ARGS "cpus=1 console_screen=1 rd=md0 coral_fts=3 buttons=1 buttons_steps=5"
#elif CORAL_FTS == 2
#define ARGS EARLY_ARGS "cpus=1 console_screen=1 rd=md0 coral_fts=2"
#elif CORAL_FTS == 1
#define ARGS EARLY_ARGS "cpus=1 console_screen=1 rd=md0 coral_fts=1"
#elif defined(CORAL_BUTTONS)
#define ARGS EARLY_ARGS "cpus=1 console_screen=1 rd=md0 buttons=1 buttons_steps=5"
#else
#define ARGS EARLY_ARGS "cpus=" STRING(CORAL_CORES) " console_screen=1 rd=md0" POLICY
#endif
#endif

static void io_nodes(struct writer *w)
{
    // The only emulated substitutes for physical devices are the GIC and debug UART.
#ifdef CORAL_VIRT
    const uint64_t ranges[] = {0, 0x08000000, 0x08000000};
    const uint64_t gic[] = {0, 0x10000, 0xa0000, 0x100000};
#else
    const uint64_t ranges[] = {0, 0x00400000, 0x3fc00000};
    const uint64_t gic[] = {0x17a00000-0x00400000, 0x10000, 0x17a60000-0x00400000, 0x100000};
#endif
    begin(w, "arm-io");
    string(w, "device_type", "coral");
    prop(w, "ranges", ranges, sizeof(ranges));
    u32(w, "#address-cells", 2);
    u32(w, "#size-cells", 2);
#ifdef CORAL_CAMERA
    // Where MobileGestalt looks for "still-camera" and which way the cameras face. No
    // driver matches it, it says nothing else.
    begin(w, "isp");
    u32(w, "camera-rear", 1);
    u32(w, "camera-front", 1);
    end(w);
#endif
    begin(w, "gic");
    string(w, "device_type", "interrupt-controller");
    string(w, "compatible", "arm,gic-v3");
    prop(w, "reg", gic, sizeof(gic));
    u64(w, "redistributor-stride", 0x20000);
#ifndef CORAL_VIRT
    u32(w, "virtual-timer-intid", 16 + CORAL_VTIMER_PPI);
#endif
    end(w);
#ifdef CORAL_VIRT
    const uint64_t uart[] = {0x01000000, 0x1000};
    begin(w, "uart0");
    string(w, "device_type", "uart");
    string(w, "compatible", "arm,pl011");
    u32(w, "AAPL,phandle", UART_HANDLE);
    prop(w, "reg", uart, sizeof(uart));
    u32(w, "boot-console", 1);
    end(w);
#endif
    end(w);
}

static uint32_t tree(uint8_t *buffer, const struct plan *p, uint64_t clock, uint32_t mpidr)
{
    struct writer state = {.p=buffer, .end=buffer+TREE_ROOM};
    struct writer *w = &state;
    const uint64_t rd[] = {CORAL_XNU_BASE+p->rd, p->rd_span};
    const uint64_t pram[] = {CORAL_XNU_BASE+RAM_SIZE, PANIC_LOG_SIZE};
    uint8_t nvram[NVRAM_BANK_SIZE];
    build_nvram_image(nvram);
    begin(w, "device-tree");
#ifdef CORAL_RAM_STARTUP
    // Only the OS target comes from the restore. Board, processor, interrupt
    // topology and boot framebuffer remain the hardware verified by the shim.
#include <target_profile.h>
    prop(w,"target-type",os_target_type,sizeof(os_target_type));
    prop(w,"model",os_model,sizeof(os_model));
    prop(w,"compatible",os_compatible,sizeof(os_compatible));
#if defined(CORAL_DSU) && !defined(CORAL_VIRT)
    // A private lab label and two local addresses for the stock first-boot
    // lookups. No radio, network interface or factory serial is required.
    static const char lab_label[32]=CORAL_LAB_LABEL;
    static const uint8_t lab_wifi[]=CORAL_LAB_WIFI,lab_bt[]=CORAL_LAB_BT;
    _Static_assert(sizeof(lab_wifi)==6 && sizeof(lab_bt)==6, "invalid address size");
    prop(w,"serial-number",lab_label,sizeof(lab_label));
#endif
#endif
    string(w, "platform-name", "sm8150");
    u32(w, "#address-cells", 2);
    u32(w, "#size-cells", 2);

    begin(w, "chosen");
    prop(w, "random-seed", p->seed, SEED_SIZE);
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
    u64(w, "boot-epoch", CORAL_STAGE_EPOCH);
    // XNU derives IOPlatformUUID from this pair. Use a stable lab value
    // and an SM8150 tag, without copying a serial or consuming seed bytes.
    u64(w, "unique-chip-id", CORAL_LAB_UNIT);
    u32(w, "chip-id", 0x8150);
    // How iBoot's images are signed, as HakiOS's loader has it. libimage4 stops every program
    // linked with it that finds no digest here: cryptexd and mobileassetd ended and were started
    // again every ten seconds, for as long as the phone was on.
    string(w, "crypto-hash-method", "sha2-384");
    u32(w, "security-domain", 1);
    u32(w, "certificate-production-status", 1);
    u32(w, "certificate-security-mode", 1);
    u32(w, "effective-production-status-ap", 1);
    u32(w, "effective-security-mode-ap", 1);
    u32(w, "secure-boot", 1);
    u32(w, "production-cert", 1);
    u32(w, "development-cert", 0);
#ifndef CORAL_VIRT
    prop(w,"mac-address-wifi0",lab_wifi,sizeof(lab_wifi));
    prop(w,"mac-address-bluetooth0",lab_bt,sizeof(lab_bt));
#endif
#endif
    u64(w, "dram-base", CORAL_XNU_BASE);
    u64(w, "dram-size", CORAL_XNU_BYTES);
    u32(w, "debug-enabled", 1);
#ifdef CORAL_IPHONE_SCREEN
    const uint32_t pixels[] = OS_SCREEN;
    u32(w, "display-scale", OS_SCREEN_SCALE);
#else
    const uint32_t pixels[] = {WIDTH, HEIGHT};
    u32(w, "display-scale", 3);
#endif
    prop(w, "display-size", pixels, sizeof(pixels));
    u32(w, "display-rotation", 0);
    string(w, "psci-method", CONDUIT);
    string(w, "darwin-board", "coral");
    u32(w, "embedded-panic-log-size", PANIC_LOG_SIZE);
    u32(w, "nvram-bank-size", NVRAM_BANK_SIZE);
    u32(w, "nvram-bank-count", 1);
    u32(w, "nvram-current-bank", 0);
    prop(w, "nvram-proxy-data", nvram, sizeof(nvram));
    begin(w, "manifest-properties");
    end(w);
    begin(w, "memory-map");
    prop(w, "RAMDisk", rd, sizeof(rd));
    end(w);
#ifdef CORAL_VIRT
    begin(w, "machine-timeouts");
    u32(w, "global-scale", 20);
    end(w);
#endif
    end(w);

    begin(w, "defaults");
    u32(w, "kern.vm_compressor", 2);
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP) && !defined(CORAL_VIRT)
    // Our PID 1 replaces the Mi 9 initializer. Apply its capped vnode
    // target before XNU sizes both the name cache and vnode watermarks.
    _Static_assert(RAM_SIZE/65536 + 1024 >= 32768, "revisit vnode target for smaller RAM");
    u32(w, "kern.maxvnodes", 32768);
#endif
#ifdef CORAL_VIRT
    u32(w, "serial-device", UART_HANDLE);
#endif
    end(w);
    begin(w, "product");
#ifdef CORAL_RAM_STARTUP
    prop(w,"unique-model",os_unique_model,sizeof(os_unique_model));
    prop(w,"sub-product-type",os_sub_product_type,sizeof(os_sub_product_type));
    prop(w,"product-id",os_product_id,sizeof(os_product_id));
#ifdef CORAL_IPHONE_SCREEN
#define ARTWORK(name,...) { const uint8_t v[]={__VA_ARGS__}; prop(w,name,v,sizeof(v)); }
    OS_ARTWORK(ARTWORK)
#undef ARTWORK
#endif
#ifdef CORAL_CAMERA
    // What MobileGestalt says of the cameras. Without this node iOS hides the Camera app.
    // Only what this phone has: no ultra-wide lens, no depth camera, no 60 frames a second.
    begin(w,"camera");
    u32(w,"flash",1);
    u32(w,"auto-focus",1);
    u32(w,"front-flash-capability",1);
    u32(w,"photo-capture-on-touch-down",1);
    u32(w,"panorama",1);
    u32(w,"video-stills",1);
    u32(w,"camera-ui-version",2);
    u32(w,"video-cap",2);
    u32(w,"rear-max-video-zoom",3);
    u32(w,"front-max-video-zoom",1);
    u32(w,"rear-max-video-frame_rate",30);
    u32(w,"rear-max-video-fps-720p",30);
    u32(w,"rear-max-video-fps-1080p",30);
    u32(w,"front-max-video-fps-720p",30);
    u32(w,"front-max-video-fps-1080p",30);
    end(w);
#endif
#endif
    end(w);
    begin(w, "buttons");
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
    // N104AP's gesture interface. Coral has no physical Home key.
    // The verified PMIC and FTM5 drivers report the actual inputs.
    u32(w,"home-button-type",2);
#endif
    end(w);
    begin(w, "options");
    end(w);
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP) && !defined(CORAL_VIRT)
    // GenericARMPE publishes top-level devices as IOService nubs. The
    // LaunchServices fallback needs the same address under "wlan" early.
    begin(w,"wlan");
    prop(w,"local-mac-address",lab_wifi,sizeof(lab_wifi));
    end(w);
#endif
    begin(w, "pram");
    prop(w, "reg", pram, sizeof(pram));
    end(w);

    begin(w, "cpus");
    for (unsigned i=0; i<CORAL_CORES; ++i) {
        char name[]={'c','p','u',(char)('0'+i),0};
#ifdef CORAL_PRIME
        unsigned physical=7-i;
#else
        unsigned physical=i;
#endif
        begin(w,name);
        string(w,"device_type","cpu");
        string(w,"state",i ? "waiting" : "running");
#ifdef CORAL_VIRT
        u32(w,"reg",mpidr+physical);
#else
        u32(w,"reg",mpidr+(physical<<8));
#endif
        u32(w,"cpu-id",i);
        u64(w,"timebase-frequency",clock);
        u64(w,"fixed-frequency",clock);
        // Hints only. The timer and processor affinities are checked separately.
        u64(w,"clock-frequency",1800000000);
        u64(w,"bus-frequency",100000000);
        u64(w,"memory-frequency",100000000);
        u64(w,"peripheral-frequency",24000000);
        if (CORAL_CORES==8 && physical<4) {
            u32(w,"small-core",1);
            u32(w,"cluster-type",'E');
        } else u32(w,"cluster-type",'P');
        end(w);
    }
    end(w);
    io_nodes(w);
    end(w);
    if (w->bad || w->depth) return 0;
    return (uint32_t)(w->p - buffer);
}

bool materialize(uint8_t *base, const struct plan *p, uint64_t clock, uint32_t mpidr)
{
    if (!p->count || p->top + USABLE_FLOOR > RAM_SIZE || !clock || !base) return false;
#ifdef CORAL_RESIDENT
    // Validate the kexec placement before the first write to the upper bank.
    // The Linux relay has already verified the digest of the entire disk.
    if (p->rd!=RESIDENT_RD_OFFSET || !p->ramdisk ||
        memcmp(base+p->rd,p->ramdisk,4096) ||
        memcmp(base+p->rd+0x400000,p->ramdisk+4096,64)) return false;
#endif
    memset(base + RAM_SIZE, 0, PANIC_LOG_SIZE);
    for (unsigned i = 0; i < p->count; i++) {
        const struct segment *s = p->seg+i;
        memcpy(base+s->offset, p->kernel+s->file, s->filesz);
        memset(base+s->offset+s->filesz, 0, s->memsz-s->filesz);
    }
#ifndef CORAL_RESIDENT
    if (p->page_flags) {
        const uint8_t *src=p->ramdisk;
        for (size_t i=0; i<p->ramdisk_size/4096; i++) {
            uint8_t *dst=base+p->rd+i*4096;
            if (p->page_flags[i]) {
                memcpy(dst,src,4096);
                src+=4096;
            } else memset(dst,0,4096);
        }
    } else memcpy(base+p->rd, p->ramdisk, p->ramdisk_size);
#endif
    memset(base+p->rd+p->ramdisk_size, 0, p->top - p->rd - p->ramdisk_size);
    struct boot_args *ba = (struct boot_args *)(base+p->args);
    ba->revision = ba->version = 2;
    ba->virtBase = KERNEL_VIRT_BASE;
    ba->physBase = CORAL_XNU_BASE;
    ba->memSize = ba->memSizeActual = RAM_SIZE;
    ba->topOfKernelData = CORAL_XNU_BASE+p->top;
    ba->video = (struct boot_video){CORAL_FB, 0, PITCH, WIDTH, HEIGHT, 32};
    ba->deviceTreeP = KERNEL_VIRT_BASE + p->tree;
    ba->deviceTreeLength = tree(base+p->tree, p, clock, mpidr);
    _Static_assert(sizeof(ARGS) <= BOOT_LINE_LENGTH, "command line too long");
    memcpy(ba->commandLine, ARGS, sizeof(ARGS));
#if defined(CORAL_UFS) || (defined(CORAL_RAM_STARTUP) && !defined(CORAL_VIRT))
    char *next=ba->commandLine+sizeof(ARGS)-1;
#ifdef CORAL_DSU
    _Static_assert(CORAL_DSU_POOL==0x210000u,"DMA pool ABI");
    static const char dma[]=" coral_qpool=0x210000 coral_ufs_dma=0x00000000";
#else
    static const char dma[]=" coral_ufs_dma=0x00000000";
#endif
    static const char tsens[]=" coral_tsens=1";
    static const char gauge[]=" coral_gauge=1";
#if defined(CORAL_DSU) && defined(CORAL_RAM_STARTUP)
    // p->digitizer requires both the FTS wiring and the PMIC keys.
    // The upstream key reader does not recognize our private FTS flag.
    static const char digitizer[]=" coral_fts=4 buttons=1 buttons_steps=5";
#else
    static const char digitizer[]=" coral_fts=4";
#endif
#ifdef CORAL_ACTIVE_CLOCKS
    static const char osm[]=" coral_osm=2";
#else
    static const char osm[]=" coral_osm=3"; // Thermal ceilings on inherited rows
#endif
    _Static_assert(sizeof(ARGS)+sizeof(tsens)+sizeof(gauge)+sizeof(digitizer)+sizeof(dma)+sizeof(osm)+sizeof(" coral_skin=1 coral_fcc=1 coral_lmh=1 coral_gpu=0x0000")-6<=BOOT_LINE_LENGTH,
                   "command line too long");
#ifdef CORAL_UFS
    if (p->ufs_dma) {
        if ((p->ufs_dma&16383) || p->ufs_dma<0x80000000u || p->ufs_dma>0x84500000u-
#ifdef CORAL_DSU
            CORAL_DSU_POOL
#else
            16384u
#endif
            ) return false;
        memcpy(next,dma,sizeof(dma));
        next+=sizeof(dma)-1;
        for (unsigned i=0;i<8;++i)
            *(next-1-i)="0123456789abcdef"[(p->ufs_dma>>(i*4))&15];
    }
#endif
    if (p->tsens) {
        memcpy(next,tsens,sizeof(tsens));
#if defined(CORAL_RAM_STARTUP) || defined(CORAL_BENCH)
        if (p->gauge) {
            next+=sizeof(tsens)-1;
            memcpy(next,gauge,sizeof(gauge));
            next+=sizeof(gauge)-1;
            if (p->digitizer) {
                memcpy(next,digitizer,sizeof(digitizer));
                next+=sizeof(digitizer)-1;
            }
#ifdef CORAL_DSU
            if (p->osm && p->ufs_dma) {
                memcpy(next,osm,sizeof(osm));
                if (p->skin) {
                    next+=sizeof(osm)-1;
                    memcpy(next," coral_skin=1",sizeof(" coral_skin=1"));
                    if (p->fcc) {
                        next+=sizeof(" coral_skin=1")-1;
                        memcpy(next," coral_fcc=1",sizeof(" coral_fcc=1"));
                        if (p->lmh) {
                            next+=sizeof(" coral_fcc=1")-1;
                            memcpy(next," coral_lmh=1",sizeof(" coral_lmh=1"));
#ifdef CORAL_GPU
                            if (p->gpu) {
                                next+=sizeof(" coral_lmh=1")-1;
                                memcpy(next," coral_gpu=0x0000",sizeof(" coral_gpu=0x0000"));
                                for (unsigned i=0;i<4;++i)
                                    next[sizeof(" coral_gpu=0x0000")-2-i]="0123456789abcdef"[(p->gpu>>(i*4))&15];
                            }
#endif
                        }
                    }
                }
            }
#endif
        }
#endif
    }
#endif
    return ba->deviceTreeLength != 0;
}
