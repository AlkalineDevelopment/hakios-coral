// SPDX-License-Identifier: MIT
// Use the pinned HakiOS MIT test client's Mach and IOKit calls. No Apple frameworks.
#include <iokit.c>
#include "../loader/pixels.h"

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

bool show_result(unsigned child, unsigned memory, const char *release)
{
    union message m;
    long error;
    uint32_t host = (uint32_t)trap8(TRAP_host_self, 0, 0, 0, 0, 0, 0, 0, 0);
    uint32_t io = call_for_port(host, MIG_host_get_io_main, &m, sizeof(struct header), &error);
    if (!io) return false;
    uint32_t display = open_service(service_of_class(io, "IOMobileFramebuffer"));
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
    static uint8_t info[512], request[SWAP_SIZE];
    if (connect_method(surfaces, SURFACE_CREATE, NULL, 0, desc, sizeof(desc), NULL, 0, info, sizeof(info)))
        return false;
    uint64_t address, swap = 0;
    uint32_t id, pitch;
    copy_bytes(&address, info, 8);
    copy_bytes(&id, info+0x18, 4);
    copy_bytes(&pitch, info+0x28, 4);
    if (!address || (address & 3) || !id || pitch != PITCH) return false;
    result((uint32_t *)address, child, memory, release);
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
