// SPDX-License-Identifier: MIT
// Use the pinned HakiOS MIT test client's Mach and IOKit calls. No Apple frameworks.
#include <iokit.c>
#include "../loader/pixels.h"
#include "keys.h"
#ifdef CORAL_LOAD
#include "load.h"
#endif
#include "../drivers/coral_report.h"

static void metric(uint32_t *pixels, unsigned y, const char *key, unsigned value)
{
    char s[16];
    append_number(s, 0, sizeof(s), value);
    label(pixels, SIDE, y, 12, MUTED, key);
    label(pixels, 960, y, 12, WHITE, s);
}

static void result(uint32_t *pixels, unsigned child, unsigned memory, const char *release, unsigned cpus, unsigned active, unsigned mask)
{
    fill(pixels, 0, 0, WIDTH, HEIGHT, DARK);
    fill(pixels, 0, 0, WIDTH, 26, MINT);
    fill(pixels, 0, HEIGHT-26, WIDTH, 26, MINT);
    label(pixels, SIDE, 160, 12, MINT, "HAKIOS / CORAL");
    label(pixels, SIDE, 360, 33, WHITE, "XNU OK");
    label(pixels, SIDE, 716, 16, MUTED, release);
    fill(pixels, SIDE, 950, WIDTH-2*SIDE, 156, MINT);
#ifdef CORAL_LOAD
    if (cpus==WORKER_COUNT) {
        uint32_t c=load_result.error ? AMBER : MINT;
        fill(pixels, SIDE, 950, WIDTH-2*SIDE, 156, c);
        label(pixels,SIDE+44,985,13,DARK,load_result.error ? "CHECK LOAD" : "2 GIB VERIFIED");
        metric(pixels,1200,"WORKERS",load_result.workers);
        metric(pixels,1350,"CPU MASK",load_result.observed);
        metric(pixels,1500,"PAGES",load_result.pages);
        metric(pixels,1650,"BAD PAGES",load_result.mismatches);
        metric(pixels,1800,"ERROR",load_result.error);
        fill(pixels,SIDE,1950,WIDTH-2*SIDE,4,MUTED);
        metric(pixels,2040,"BOOT CORE",load_result.first);
        metric(pixels,2190,"ACTIVE",active);
        metric(pixels,2340,"JOIN MASK",mask);
        metric(pixels,2490,"MEMORY MIB",memory);
        label(pixels,SIDE,2700,12,c,load_result.error ? "LOAD INCOMPLETE" : "LOAD PASS");
        label(pixels,SIDE,2860,9,MUTED,"RESET AFTER 45 S");
        return;
    }
#endif
    label(pixels, SIDE+44, 985, 13, DARK, "03  USER SPACE");
    label(pixels, SIDE, 1250, 14, WHITE, "APFS / MD0");
    label(pixels, SIDE, 1410, 10, MUTED, cpus==1 ? "RAM ROOT / ONE CORE" : "RAM ROOT / SMP");
    fill(pixels, SIDE, 1590, WIDTH-2*SIDE, 4, MUTED);
    if (cpus>1) {
        metric(pixels, 1690, "CPU COUNT", cpus);
        metric(pixels, 1840, "ACTIVE", active);
        metric(pixels, 1990, "JOIN MASK", mask);
        metric(pixels, 2140, "MEMORY MIB", memory);
        metric(pixels, 2290, "CHILD PID", child);
        metric(pixels, 2440, "CHILD EXIT", 0);
        fill(pixels, SIDE, 2610, WIDTH-2*SIDE, 4, MUTED);
        label(pixels, SIDE, 2700, 12, MINT, "SCHEDULER OK");
        label(pixels, SIDE, 2860, 9, MUTED, "RESET AFTER 45 S");
        return;
    }
    metric(pixels, 1710, "MEMORY MIB", memory);
    metric(pixels, 1870, "INIT PID", 1);
    metric(pixels, 2030, "CHILD PID", child);
    metric(pixels, 2190, "CHILD EXIT", 0);
    fill(pixels, SIDE, 2390, WIDTH-2*SIDE, 4, MUTED);
    label(pixels, SIDE, 2510, 12, MINT, "IOSURFACE / BGRA");
    label(pixels, SIDE, 2680, 11, WHITE, "1440 X 3040");
    label(pixels, SIDE, 2840, 9, MUTED, "TIMED RESTART ON");
}

_Static_assert(WIDTH == 1440 && HEIGHT == 3040 && PITCH == 5760 && FRAME_BYTES == 17510400,
               "change the IOSurface request and viewport together");

// The surface always has the panel's pixels. The display can report an
// iPhone's screen instead, which the driver scales to the same panel.
static uint32_t display, id, *surface, screen[2];
static bool swap_display(void);

static bool display_accepts(const uint64_t size[2])
{
    return (size[0] == WIDTH && size[1] == HEIGHT) || (size[0] == 828 && size[1] == 1792);
}

static bool open_surface(void)
{
    union message m;
    long error;
    uint32_t host = (uint32_t)trap8(TRAP_host_self, 0, 0, 0, 0, 0, 0, 0, 0);
    uint32_t io = call_for_port(host, MIG_host_get_io_main, &m, sizeof(struct header), &error);
    if (!io) return false;
    display = open_service(service_of_class(io, "IOMobileFramebuffer"));
    uint32_t surfaces = open_service(service_of_class(io, "IOCoreSurfaceRoot"));
    uint64_t dimensions[2] = {0, 0};
    if (!display || !surfaces ||
        connect_method(display, FB_DISPLAY_SIZE, NULL, 0, NULL, 0, dimensions, 2, NULL, 0) ||
        !display_accepts(dimensions)) return false;
    screen[0] = (uint32_t)dimensions[0];
    screen[1] = (uint32_t)dimensions[1];

    static const char desc[] =
        "<dict><key>IOSurfaceWidth</key><integer>1440</integer>"
        "<key>IOSurfaceHeight</key><integer>3040</integer>"
        "<key>IOSurfaceBytesPerElement</key><integer>4</integer>"
        "<key>IOSurfaceBytesPerRow</key><integer>5760</integer>"
        "<key>IOSurfacePixelFormat</key><integer>1111970369</integer>"
        "<key>IOSurfaceAllocSize</key><integer>17510400</integer></dict>";
    static uint8_t info[512];
    if (connect_method(surfaces, SURFACE_CREATE, NULL, 0, desc, sizeof(desc), NULL, 0, info, sizeof(info)))
        return false;
    uint64_t address;
    uint32_t pitch;
    copy_bytes(&address, info, 8);
    copy_bytes(&id, info+0x18, 4);
    copy_bytes(&pitch, info+0x28, 4);
    if (!address || (address & 3) || !id || pitch != PITCH) return false;
    surface = (uint32_t *)address;
    return true;
}

bool show_result(unsigned child, unsigned memory, const char *release, unsigned cpus, unsigned active, unsigned mask)
{
    if (!open_surface()) return false;
    result(surface, child, memory, release, cpus, active, mask);
    return swap_display();
}

static bool swap_display(void)
{
    static uint8_t request[SWAP_SIZE];
    uint64_t swap = 0;
    if (connect_method(display, FB_SWAP_BEGIN, NULL, 0, NULL, 0, &swap, 1, NULL, 0)) return false;
    const uint32_t rect[] = {0, 0, WIDTH, HEIGHT}, whole[] = {0, 0, screen[0], screen[1]};
    const uint32_t enable = 1, token = (uint32_t)swap;
    copy_bytes(request+0x50, &token, 4);
    copy_bytes(request+0x54, &id, 4);
    copy_bytes(request+0x64, rect, sizeof(rect));
    copy_bytes(request+0xa4, &enable, 4);
    copy_bytes(request+0xc4, whole, sizeof(whole));
    copy_bytes(request+0x104, &enable, 4);
    return !connect_method(display, FB_SWAP_END, NULL, 0, request, sizeof(request), NULL, 0, NULL, 0);
}

bool show_keys(const struct keys *k, unsigned seconds)
{
    const uint32_t v = k->state;
    const unsigned step = (v >> 12) & 7, good = v >> 16;
    const bool error = (v & 32768) || !k->queue;
    const bool ready = !error && (v & 63) == 63 && step == 5 && good > 6;
    const bool done = ready && k->seen == 7 && !k->held && ((v >> 6) & 63) == 56;
    uint32_t tone = ready ? MINT : AMBER;
    fill(surface, 0, 0, WIDTH, HEIGHT, DARK);
    fill(surface, 0, 0, WIDTH, 26, tone);
    fill(surface, 0, HEIGHT-26, WIDTH, 26, tone);
    label(surface, SIDE, 160, 12, tone, "HAKIOS / CORAL");
    label(surface, SIDE, 360, 33, WHITE, "KEYS");
    label(surface, SIDE, 716, 15, MUTED, "PM8150 / SPMI");
    fill(surface, SIDE, 950, WIDTH-2*SIDE, 156, tone);
    label(surface, SIDE+44, 985, 13, DARK, !k->queue ? "INPUT ERROR" :
          error ? "BUS ERROR" : done ? "3 KEYS TESTED" : ready ? "3 KEYS READY" : "CHECK INPUTS");
    for (unsigned i = 0; i < 3; ++i) {
        unsigned bit = 1u << i, y = 1270 + i * 192;
        bool live = (v & bit) && (v & (bit << 3)), held = k->held & bit, seen = k->seen & bit;
        uint32_t color = !live || error ? AMBER : seen && !held ? MINT : held ? WHITE : MUTED;
        fill(surface, SIDE, y, 24, 86, color);
        label(surface, SIDE+60, y, 12, WHITE, !i ? "POWER" : i == 1 ? "VOLUME +" : "VOLUME -");
        label(surface, 940, y, 11, color, !live ? "OFF" : held ? "HELD" : seen ? "SEEN" : "IDLE");
    }
    fill(surface, SIDE, 1860, WIDTH-2*SIDE, 4, MUTED);
    metric(surface, 1970, "STAGE", step);
    metric(surface, 2130, "READS", good);
    metric(surface, 2290, "EVENTS", k->count);
    fill(surface, SIDE, 2480, WIDTH-2*SIDE, 4, MUTED);
    if (k->queue) label(surface, SIDE, 2580, 11, tone, "INPUT QUEUE OPEN");
    else metric(surface, 2580, "INPUT ERR", k->fault);
    metric(surface, 2780, "RESET SEC", seconds);
    return swap_display();
}

static void hex_result(unsigned y, const char *key, uint32_t v)
{
    char s[9];
    for (unsigned i=0; i<8; ++i) {
        s[7-i]="0123456789ABCDEF"[v & 15];
        v >>= 4;
    }
    s[8]=0;
    label(surface,SIDE,y,11,MUTED,key);
    label(surface,760,y,12,WHITE,s);
}

bool show_engine(const struct coral_report *r)
{
    bool chip = r->mode >= 2;
    bool ok = !r->error && (chip ? r->stage == FTS_IDENTIFY && r->ready && r->id == 0x3639 :
                             r->stage == FTS_ENGINE);
    uint32_t c = ok ? MINT : AMBER;
    fill(surface,0,0,WIDTH,HEIGHT,DARK);
    fill(surface,0,0,WIDTH,26,c);
    fill(surface,0,HEIGHT-26,WIDTH,26,c);
    label(surface,SIDE,140,12,c,"HAKIOS / CORAL");
    label(surface,SIDE,337,25,WHITE,chip ? "ST FTM5" : "GENI SPI");
    fill(surface,SIDE,685,WIDTH-2*SIDE,160,c);
    label(surface,SIDE+44,720,13,DARK,chip ? (ok ? "FTM5 FOUND" : "CHECK CHIP") :
          ok ? "SE4 READY" : "CHECK SE4");
    metric(surface,980,"STAGE",r->stage);
    metric(surface,1140,"ERROR",r->error);
    fill(surface,SIDE,1310,WIDTH-2*SIDE,4,MUTED);
    if (chip) {
        metric(surface,1420,"RAILS",r->rails);
        metric(surface,1580,"READY",r->ready);
        hex_result(1740,"CHIP ID",r->id);
        hex_result(1900,"ID DATA",r->version);
        metric(surface,2060,"PACKETS",r->packets);
        hex_result(2220,"EVENT",r->last);
        hex_result(2380,"SPI IRQ",r->spi_irq);
        hex_result(2540,"SE STATE",r->status);
    } else {
        hex_result(1420,"VOTE",r->vote);
        hex_result(1580,"BRANCHES",r->branches);
        hex_result(1740,"SOURCE",r->source);
        hex_result(1900,"FIRMWARE",r->protocol);
        hex_result(2060,"STATUS",r->status);
        hex_result(2220,"FIFO TX",r->tx);
        hex_result(2380,"FIFO RX",r->rx);
        hex_result(2540,"PIN MASK",r->pins);
    }
    label(surface,SIDE,2810,10,c,"RESET PENDING");
    return swap_display();
}

#include "contact.h"

static void disc(int x, int y, int radius, uint32_t color)
{
    int extent=0;
    for (int row=-radius;row<=0;row++) {
        while ((extent+1)*(extent+1)+row*row<=radius*radius) ++extent;
        int left=x-extent, right=x+extent;
        if (left<0) left=0;
        if (right>=(int)WIDTH) right=(int)WIDTH-1;
        if (left>right) continue;
        fill(surface,(unsigned)left,(unsigned)(y+row),right-left+1,1,color);
        if (row) fill(surface,(unsigned)left,(unsigned)(y-row),right-left+1,1,color);
    }
}

static void stroke_line(int x, int y, int x1, int y1, uint32_t color)
{
    int dx=x1-x, dy=y1-y;
    int sx=dx<0 ? -dx : dx, sy=dy<0 ? -dy : dy;
    int n=(sx>sy ? sx : sy)/8+1;
    for (int i=1;i<=n;++i) disc(x+dx*i/n,y+dy*i/n,12,color);
}

static void draw_ink(const struct contact_test *t)
{
    static const uint32_t ink[]={0xff54d6ff,0xffffaf68,0xffed83ab,0xffc4a3ff,0xffa9e97c};
    const struct trace_node *last[10]={0};
    for (unsigned i=t->count>TRAIL_COUNT ? t->count-TRAIL_COUNT : 0; i<t->count; ++i) {
        const struct trace_node *p=&t->trail[i%TRAIL_COUNT];
        uint32_t color=ink[p->finger%5];
        const struct trace_node *prior=last[p->finger];
        if (prior && p->action==HAKIOS_TOUCH_MOVE)
            stroke_line(prior->x,prior->y,p->x,p->y,color);
        if (p->action!=HAKIOS_TOUCH_MOVE) {
            disc(p->x,p->y,34,color);
            disc(p->x,p->y,15,p->action==HAKIOS_TOUCH_UP ? WHITE : DARK);
        }
        last[p->finger]=p;
    }
}

bool show_contact(const struct contact_test *t, unsigned seconds)
{
    bool failed=t->error || t->invalid;
    bool both=t->taps && t->drags && !t->held;
    uint32_t accent=failed ? AMBER : both ? MINT : 0xff54d6ff;
    fill(surface,0,0,WIDTH,HEIGHT,DARK);
    fill(surface,0,0,WIDTH,26,accent);
    fill(surface,0,HEIGHT-26,WIDTH,26,accent);
    label(surface,SIDE,126,11,accent,"HAKIOS / CORAL");
    label(surface,SIDE,300,28,WHITE,"TOUCH");
    fill(surface,SIDE,590,WIDTH-2*SIDE,148,accent);
    label(surface,SIDE+46,619,12,DARK,
          failed ? "INPUT ERROR" : both ? "TOUCH PASS" :
          t->held ? "TRACKING" : !t->count ? "TAP AND DRAG" :
          !t->drags ? "DRAG AND LIFT" : "TAP ONCE");
    fill(surface,SIDE,815,WIDTH-2*SIDE,1080,0xff162637);
    for (unsigned i=0; i<15; ++i) {
        for (unsigned j=0; j<13; ++j)
            fill(surface,156+80*i,870+80*j,8,8,0xff416078);
    }
    draw_ink(t);
    // Keep the readings visible even when the gesture crosses the labels.
    fill(surface,0,1960,WIDTH,HEIGHT-1986,DARK);
    metric(surface,2000,"TAPS",t->taps);
    metric(surface,2130,"DRAGS",t->drags);
    metric(surface,2260,"MOVES",t->moves);
    metric(surface,2390,"RELEASES",t->lifts);
    metric(surface,2520,failed ? "ERROR" : "EVENTS",failed ? (t->error ? t->error : t->invalid) : t->count);
    fill(surface,SIDE,2670,WIDTH-2*SIDE,4,MUTED);
    metric(surface,2760,"RESET SEC",seconds);
    for (unsigned i=0; i<10; ++i) {
        if (!t->slots[i].active) continue;
        disc(t->slots[i].x,t->slots[i].y,60,accent);
        disc(t->slots[i].x,t->slots[i].y,39,WHITE);
    }
    return swap_display();
}

#if defined(CORAL_MOUNT_ONLY) || defined(CORAL_RAM_STARTUP)
#include "volumes.h"
#ifdef CORAL_DSU
#include "../drivers/coral_ufs_report.h"
#include "../drivers/coral_lmh_report.h"
#endif
#ifdef CORAL_BENCH
#include "bench_view.h"
#endif

int show_volumes(const struct volume_result *v)
{
#ifdef CORAL_BENCH
    if (bench_report.phase || bench_error) return show_benchmark();
#endif
    if (!open_surface()) return false;
    uint32_t accent=v->error ? AMBER : MINT;
    fill(surface,0,0,WIDTH,HEIGHT,DARK);
    fill(surface,0,0,WIDTH,26,accent);
    fill(surface,0,HEIGHT-26,WIDTH,26,accent);
#ifdef CORAL_DSU
    label(surface,SIDE,160,11,MINT,"CORAL / UFS / DSU");
#else
    label(surface,SIDE,160,12,MINT,"HAKIOS / CORAL");
#endif
#ifdef CORAL_VMSTAT
    label(surface,SIDE,360,22,WHITE,"VM STAT");
#else
    label(surface,SIDE,360,22,WHITE,"IOS FILES");
#endif
    if (v->release) label(surface,SIDE,665,14,MUTED,v->release);
#ifdef CORAL_DSU
    struct coral_ufs_report d={0};
    const char *name="kern.hakios.coral_ufs";
    size_t size=sizeof(d);
    if (syscall6(SYS_sysctlbyname,(long)name,(long)length(name),(long)&d,(long)&size,0,0) ||
        size!=sizeof(d)) d.result=99;
    if (v->stage==3 && v->error) {
        struct coral_lmh_report lmh={0};
        size=sizeof(lmh);
        name="kern.hakios.coral_lmh";
        if (syscall6(SYS_sysctlbyname,(long)name,(long)length(name),(long)&lmh,(long)&size,0,0)
            || size!=sizeof(lmh)) lmh.status=99;
        metric(surface,815,"LMH STATUS",lmh.status);
    } else metric(surface,815,"UFS CODE",d.result);
#else
    metric(surface,815,"KERNEL MASK",v->profile);
#endif
    fill(surface,SIDE,950,WIDTH-2*SIDE,156,accent);
#ifdef CORAL_VMSTAT
    label(surface,SIDE+44,985,12,DARK,v->error ? "INCOMPLETE" : "ARM64E PASS");
#else
    label(surface,SIDE+44,985,12,DARK,v->error ? "INCOMPLETE" : "APFS READ PASS");
#endif
    metric(surface,1200,"READ ONLY",v->mounted);
    metric(surface,1350,"MATCHED",v->matched);
    metric(surface,1500,"TOTAL",v->checked);
    metric(surface,1650,"STAGE",v->stage);
    metric(surface,1800,"ERROR",v->error);
    fill(surface,SIDE,1950,WIDTH-2*SIDE,4,MUTED);
#ifdef CORAL_DSU
    if (d.result && d.issued) {
        fill(surface,SIDE,1160,WIDTH-2*SIDE,1640,DARK);
        hex_result(1200,"ISSUED",d.issued);
        hex_result(1340,"PENDING",d.pending);
        hex_result(1480,"HCS",d.hc_status);
        hex_result(1620,"EVENTS",d.hc_events);
        metric(surface,1770,"COMMANDS",d.commands);
        for (unsigned i=0;i<3;++i) {
            metric(surface,1990+135*i,i==0?"CPU0 REQ":i==1?"CPU4 REQ":"CPU7 REQ",d.mhz[i]&65535);
            metric(surface,2400+135*i,i==0?"CPU0 PEAK":i==1?"CPU4 PEAK":"CPU7 PEAK",d.mhz[i]>>16);
        }
    } else {
    metric(surface,2040,"GEOMETRY",d.geometry);
    metric(surface,2190,"LP CHECK",d.detail);
    metric(surface,2340,"EXTENTS",d.extents);
    metric(surface,2490,"VERIFIED",d.verified);
    metric(surface,2640,"COMMANDS",d.commands);
    }
#elif defined(CORAL_VMSTAT)
    metric(surface,2040,"CHILD PID",v->pid);
    metric(surface,2190,"WAIT STATUS",v->child_status);
    metric(surface,2340,"PAGE BYTES",v->page_bytes);
    metric(surface,2490,"VM FIELDS",v->fields);
    label(surface,SIDE,2700,10,accent,"/USR/BIN/VM_STAT");
#else
    metric(surface,2040,"BOOT CORE",v->first);
    metric(surface,2190,"CPU MASK",v->sampled);
    metric(surface,2340,"PAC ADDR",v->pa_address);
    metric(surface,2490,"PAC GENERIC",v->pa_generic);
    label(surface,SIDE,2700,10,accent,"NO APPLE EXECUTION");
#endif
    label(surface,SIDE,2860,9,MUTED,v->hold==75 ? "STARTING MONITOR" :
          v->hold==45 ? "RESET AFTER 45 S" :
          v->hold==25 ? "RESET AFTER 25 S" : "RESET AFTER 6 S");
    return swap_display();
}
#endif

#ifdef CORAL_UFS
#include "ufs.h"

static void storage_metric(unsigned y,const char *key,unsigned n,const char *unit)
{
    char text[24];
    size_t used=append_number(text,0,sizeof(text),n);
    append(text,used,sizeof(text),unit);
    label(surface,SIDE,y,10,MUTED,key);
    label(surface,830,y,10,WHITE,text);
}

bool show_storage(const struct storage_test *test)
{
    const struct coral_ufs_report *r=&test->kernel;
    bool ok=!r->result && !test->error && r->size==4096 && r->matched==15 &&
        r->last==CORAL_UFS_LAST && r->rounds==CORAL_UFS_ROUNDS &&
        r->restored==r->rounds && test->pairs==r->rounds &&
        r->mirrors==r->rounds && r->commands>=6*r->rounds && r->commands<=7*r->rounds;
    uint32_t ink=ok ? MINT : AMBER;
    fill(surface,0,0,WIDTH,HEIGHT,DARK);
    fill(surface,0,0,WIDTH,24,ink);
    fill(surface,0,HEIGHT-24,WIDTH,24,ink);
    label(surface,SIDE,235,9,MUTED,"PIXEL 4 XL   /   CORAL");
    label(surface,SIDE,390,15,WHITE,"XNU STORAGE");
    fill(surface,SIDE,585,WIDTH-2*SIDE,6,ink);
    label(surface,SIDE,705,13,ink,ok ? "GPT COPIES PASS" : "GPT COPIES STOP");
    label(surface,SIDE,866,8,WHITE,"LUN 0   /   READ ONLY");
    if (ok) {
        storage_metric(1090,"GPT SLOTS",r->slots,"");
        storage_metric(1250,"EMPTY 16",r->blank16,"");
        storage_metric(1410,"MATCHES",r->mirrors,"/3");
    } else {
        storage_metric(1090,"DRIVER",r->result,"");
        storage_metric(1250,"STEP",r->step,"");
        storage_metric(1410,"CLIENT",test->error,"");
    }
    storage_metric(1570,"TAIL GAP",r->backup_gap,"");
    storage_metric(1730,"RESTORED",r->restored,"/3");
    fill(surface,SIDE,1920,WIDTH-2*SIDE,5,MUTED);
    storage_metric(2050,"DATA START",r->data_first,"");
    storage_metric(2200,"DATA END",r->data_last,"");
    storage_metric(2350,"LAST USABLE",r->usable_last,"");
    label(surface,SIDE,2570,9,MINT,"UNITS  4096 BYTES");
    label(surface,SIDE,2730,8,MUTED,"XNU 12377.121.6");
    return swap_display();
}
#endif
