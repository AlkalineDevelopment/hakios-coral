#pragma once
// SPDX-License-Identifier: MIT
#include "layout.h"

// Five columns per glyph, top row in the least significant bit.
// The diagnostic runs without firmware drawing services or heap allocation.
static const uint8_t font[][5] = {
    ['%']={35,19,8,100,98},
    ['A']={126,9,9,9,126}, ['B']={127,73,73,73,54}, ['C']={62,65,65,65,34},
    ['D']={127,65,65,34,28}, ['E']={127,73,73,73,65}, ['F']={127,9,9,9,1},
    ['G']={62,65,73,73,122}, ['H']={127,8,8,8,127}, ['I']={65,65,127,65,65},
    ['J']={32,64,65,63,1}, ['K']={127,8,20,34,65}, ['L']={127,64,64,64,64},
    ['M']={127,2,12,2,127}, ['N']={127,4,8,16,127}, ['O']={62,65,65,65,62},
    ['P']={127,9,9,9,6}, ['Q']={62,65,81,33,94}, ['R']={127,9,25,41,70},
    ['S']={38,73,73,73,50}, ['T']={1,1,127,1,1}, ['U']={63,64,64,64,63},
    ['V']={31,32,64,32,31}, ['W']={127,32,24,32,127}, ['X']={99,20,8,20,99},
    ['_']={64,64,64,64,64},
    ['Y']={3,4,120,4,3}, ['Z']={97,81,73,69,67},
    ['0']={62,81,73,69,62}, ['1']={0,66,127,64,0}, ['2']={98,81,73,73,70},
    ['3']={34,65,73,73,54}, ['4']={24,20,18,127,16}, ['5']={39,69,69,69,57},
    ['6']={62,73,73,73,50}, ['7']={1,113,9,5,3}, ['8']={54,73,73,73,54},
    ['9']={38,73,73,73,62}, ['-']={8,8,8,8,8}, ['/']={96,16,8,4,3},
    ['.']={0,96,96,0,0}, ['+']={8,8,62,8,8}, ['=']={20,20,20,20,20}
};

#define DARK 0xff101a26u
#define WHITE 0xfff3f6f8u
#define MUTED 0xff9fb9cbu
#define MINT 0xff57e6b8u
#define AMBER 0xffffad61u
#define SIDE 110u

static void fill(volatile uint32_t *fb, unsigned x, unsigned y, unsigned w, unsigned h, uint32_t ink)
{
    if (x > WIDTH || w > WIDTH-x || y > HEIGHT || h > HEIGHT-y) return;
    for (unsigned row = y; row < y+h; row++)
        for (unsigned col = x; col < x+w; col++) fb[row*WIDTH + col] = ink;
}

static void label(volatile uint32_t *fb, unsigned x, unsigned y, unsigned s, uint32_t ink, const char *p)
{
    for (; *p; p++, x += s * 6) {
        const unsigned c = (unsigned char)*p;
        if (c >= sizeof(font)/sizeof(*font)) continue;
        for (unsigned j = 0; j < 5; ++j)
            for (unsigned i = 0; i < 7; ++i)
                if (font[c][j] & (1u << i)) fill(fb, x+j*s, y+i*s, s, s, ink);
    }
}
