// SPDX-License-Identifier: MIT
// Use the pinned HakiOS MIT test client's Mach and IOKit calls. No Apple frameworks.
#include <iokit.c>
#include "../loader/pixels.h"
#include "keys.h"
#include "../drivers/coral_report.h"

static void metric(uint32_t *pixels, unsigned y, const char *key, unsigned value)
{
    char s[16];
    append_number(s, 0, sizeof(s), value);
    label(pixels, SIDE, y, 12, MUTED, key);
    label(pixels, 960, y, 12, WHITE, s);
}

static void result(uint32_t *pixels, unsigned child, unsigned memory, const char *release)
{
    fill(pixels, 0, 0, WIDTH, HEIGHT, DARK);
    fill(pixels, 0, 0, WIDTH, 26, MINT);
    fill(pixels, 0, HEIGHT-26, WIDTH, 26, MINT);
    label(pixels, SIDE, 160, 12, MINT, "HAKIOS / CORAL");
    label(pixels, SIDE, 360, 33, WHITE, "XNU OK");
    label(pixels, SIDE, 716, 16, MUTED, release);
    fill(pixels, SIDE, 950, WIDTH-2*SIDE, 156, MINT);
    label(pixels, SIDE+44, 985, 13, DARK, "03  USER SPACE");
    label(pixels, SIDE, 1250, 14, WHITE, "APFS / MD0");
    label(pixels, SIDE, 1410, 10, MUTED, "RAM ROOT / ONE CORE");
    fill(pixels, SIDE, 1590, WIDTH-2*SIDE, 4, MUTED);
    metric(pixels, 1710, "MEMORY MIB", memory);
    metric(pixels, 1870, "INIT PID", 1);
    metric(pixels, 2030, "CHILD PID", child);
    metric(pixels, 2190, "CHILD EXIT", 0);
    fill(pixels, SIDE, 2390, WIDTH-2*SIDE, 4, MUTED);
    label(pixels, SIDE, 2510, 12, MINT, "IOSURFACE / BGRA");
    label(pixels, SIDE, 2680, 11, WHITE, "1440 X 3040");
    label(pixels, SIDE, 2840, 9, MUTED, "RESET AFTER 45 S");
}

_Static_assert(WIDTH == 1440 && HEIGHT == 3040 && PITCH == 5760 && FRAME_BYTES == 17510400,
               "change the IOSurface request and viewport together");

static uint32_t display, id, *surface;
static bool swap_display(void);

bool show_result(unsigned child, unsigned memory, const char *release)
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
        dimensions[0] != WIDTH || dimensions[1] != HEIGHT) return false;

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
    result(surface, child, memory, release);
    return swap_display();
}

static bool swap_display(void)
{
    static uint8_t request[SWAP_SIZE];
    uint64_t swap = 0;
    if (connect_method(display, FB_SWAP_BEGIN, NULL, 0, NULL, 0, &swap, 1, NULL, 0)) return false;
    const uint32_t rect[] = {0, 0, WIDTH, HEIGHT};
    const uint32_t enable = 1, token = (uint32_t)swap;
    copy_bytes(request+0x50, &token, 4);
    copy_bytes(request+0x54, &id, 4);
    copy_bytes(request+0x64, rect, sizeof(rect));
    copy_bytes(request+0xa4, &enable, 4);
    copy_bytes(request+0xc4, rect, sizeof(rect));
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
    bool chip = r->mode == 2;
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
