// SPDX-License-Identifier: MIT
// XNU's platform expert returns an RFC 4122 version 5 UUID on Arm.
// Accept only the expected format. Do not print the identifier.
#pragma once
#include <stdint.h>

static inline int coral_host_string(const uint8_t id[16],char text[37])
{
    static const char hex[]="0123456789ABCDEF";
    text[0]=0;
    if ((id[6]>>4)!=5 || (id[8]&0xc0)!=0x80) return 0;
    unsigned at=0;
    for (unsigned i=0;i<16;i++) {
        if (i==4 || i==6 || i==8 || i==10) text[at++]='-';
        text[at++]=hex[id[i]>>4];
        text[at++]=hex[id[i]&15];
    }
    text[at]=0;
    return 1;
}
