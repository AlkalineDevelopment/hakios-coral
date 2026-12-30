// SPDX-License-Identifier: MIT
// Unpacks the pictures of drivers/coral_hands.h, which are QOI (qoiformat.org).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Pixels as 0xffRRGGBB. False when the bytes do not make up exactly this picture.
static inline bool picture_unpack(const uint8_t *in,uint32_t bytes,uint32_t *out,uint32_t wide,uint32_t high)
{
    uint32_t all=wide*high,seen[64]={0},at=14,n=0,last=0xff000000u;
    static const uint8_t end[8]={0,0,0,0,0,0,0,1};
    if (bytes<22 || memcmp(in,"qoif",4)) return false;
    if (((uint32_t)in[4]<<24|in[5]<<16|in[6]<<8|in[7])!=wide || ((uint32_t)in[8]<<24|in[9]<<16|in[10]<<8|in[11])!=high) return false;
    if (memcmp(in+bytes-8,end,8)) return false;
    bytes-=8;
    while (n<all) {
        if (at>=bytes) return false;
        uint8_t c=in[at++];
        uint8_t r=(uint8_t)(last>>16),g=(uint8_t)(last>>8),b=(uint8_t)last;
        if (c==0xff) return false;                          // The phone sends no transparency
        if (c==0xfe) {
            if (at+3>bytes) return false;
            r=in[at]; g=in[at+1]; b=in[at+2];
            at+=3;
        } else if (c>>6==0) {
            r=(uint8_t)(seen[c]>>16); g=(uint8_t)(seen[c]>>8); b=(uint8_t)seen[c];
        } else if (c>>6==1) {
            r=(uint8_t)(r+(c>>4&3)-2); g=(uint8_t)(g+(c>>2&3)-2); b=(uint8_t)(b+(c&3)-2);
        } else if (c>>6==2) {
            if (at>=bytes) return false;
            int dg=(c&63)-32,d=in[at++];
            r=(uint8_t)(r+dg+(d>>4)-8); g=(uint8_t)(g+dg); b=(uint8_t)(b+dg+(d&15)-8);
        } else {
            for (unsigned run=(c&63)+1u;run;run--) {
                if (n>=all) return false;
                out[n++]=last;
            }
            continue;
        }
        last=0xff000000u|(uint32_t)r<<16|(uint32_t)g<<8|b;
        seen[(r*3u+g*5u+b*7u+255u*11u)%64]=last;
        out[n++]=last;
    }
    return at==bytes;
}
