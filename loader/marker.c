// SPDX-License-Identifier: MIT
#include "pixels.h"

static void number(volatile uint32_t *fb, unsigned x, unsigned y, unsigned value)
{
    char text[11];
    unsigned i = sizeof(text) - 1;
    text[i] = 0;
    do { text[--i] = '0' + value % 10; value /= 10; } while (value);
    label(fb, x, y, 12, WHITE, text+i);
}

static void row(volatile uint32_t *fb, unsigned y, const char *name, unsigned value)
{
    label(fb, SIDE, y, 12, MUTED, name);
    number(fb, 1090, y, value);
}

void marker(volatile uint32_t *fb, const struct report *r, unsigned stage,
            unsigned el, unsigned granule, unsigned mhz10)
{
    const uint32_t accent = r->arena_free ? MINT : AMBER;
    fill(fb, 0, 0, WIDTH, HEIGHT, DARK);
    // Deliberate full-height rails and end bars make pitch errors visible.
    fill(fb, 0, 0, 12, HEIGHT, WHITE);
    fill(fb, WIDTH-12, 0, 12, HEIGHT, WHITE);
    fill(fb, 0, 0, WIDTH, 24, accent);
    fill(fb, 0, HEIGHT-24, WIDTH, 24, accent);
    label(fb, SIDE, 150, 12, accent, "HAKIOS / CORAL");
    label(fb, SIDE, 325, 20, WHITE, "PIXEL 4 XL");
    fill(fb, SIDE, 560, WIDTH-2*SIDE, 124, accent);
    label(fb, SIDE+40, 585, 11, DARK, stage == 1 ? "01  FDT CHECKED" : "02  XNU HANDOFF");
    label(fb, SIDE, 795, 9, accent, "SPLASH RESERVATION");
    label(fb, SIDE, 915, 13, WHITE, "9C400000 + 36 MB");
    label(fb, SIDE, 1065, 12, WHITE, "1440 X 3040");
    label(fb, SIDE, 1190, 10, MUTED, "TEST PITCH 5760 B");
    fill(fb, SIDE, 1350, WIDTH-2*SIDE, 4, MUTED);
    row(fb, 1460, "CPU EL", el);
    row(fb, 1600, "16K FIELD", granule);
    row(fb, 1740, "KHZ / 100", mhz10);
    row(fb, 1880, "RAM BANKS", r->banks);
    row(fb, 2020, "FIXED", r->fixed);
    row(fb, 2160, "POOLS", r->dynamic);
    row(fb, 2300, "MEMRESERVE", r->reserved);
    fill(fb, SIDE, 2470, WIDTH-2*SIDE, 4, MUTED);
    label(fb, SIDE, 2580, 12, accent, r->arena_free ? "RAM MAP CLEAR" : "RAM MAP BLOCKED");
    label(fb, SIDE, 2750, 10, WHITE, stage == 1 ? "RESET AFTER 45 S" : "RAM ROOT / 1 CORE");
    label(fb, SIDE, 2880, 8, MUTED, "NO STORAGE COMMANDS");
}
