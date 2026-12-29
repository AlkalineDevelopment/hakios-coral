// SPDX-License-Identifier: MIT
// The vector scaler of patch 0062 against the scalar code it replaces.
#include <arm_neon.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline uint32_t blend(uint32_t a,uint32_t b,uint32_t w)
{
    uint32_t rb=((a&0xff00ff)*(256-w)+(b&0xff00ff)*w)>>8&0xff00ff;
    uint32_t ga=((a>>8&0xff00ff)*(256-w)+(b>>8&0xff00ff)*w)&0xff00ff00;
    return rb|ga;
}
#include "vector.h"         // Cut out of the patch by test_ram.py

enum { WIDE=828, PANEL=1440 };
int main(void)
{
    // Every pair of values at every weight.
    for (unsigned w=1;w<256;w++) for (unsigned a=0;a<256;a+=4) {
        uint32_t up[256],low[256],out[256];
        for (unsigned b=0;b<256;b++) {
            up[b]=a*0x01010101u+(b&3)*0x00010001u;
            low[b]=b*0x01010101u;
        }
        assert(blendRows4(out,up,low,256,w)==256);
        for (unsigned b=0;b<256;b++) assert(out[b]==blend(up[b],low[b],w));
    }
    // A panel row. The source ends where its memory does, so reading on is an error.
    static _Alignas(16) uint32_t out[PANEL+4];
    static uint32_t column[PANEL];
    static uint16_t weight[PANEL];
    for (unsigned x=0;x<PANEL;x++) {
        int64_t at=(int64_t)(2*x+1)*WIDE*128/PANEL-128;
        if (at<0) at=0;
        if (at>(WIDE-1)*256) at=(WIDE-1)*256;
        column[x]=(uint32_t)(at>>8);
        weight[x]=(uint16_t)(column[x]+1<WIDE ? at&255 : 0);
    }
    for (unsigned round=0;round<200;round++) {
        uint32_t *from=malloc(WIDE*4);
        for (unsigned i=0;i<WIDE;i++) from[i]=round ? (uint32_t)rand()*2654435761u : UINT32_MAX;
        memset(out,0x5a,sizeof(out));
        uint32_t n=stretchRow4(out,from,column,weight,PANEL,WIDE);
        assert(n>PANEL-12 && n<=PANEL && n%4==0);
        for (unsigned x=0;x<n;x++) {
            uint32_t c=column[x],w=weight[x];
            assert(out[x]==(w ? blend(from[c],from[c+1],w) : from[c]));
        }
        for (unsigned x=n;x<PANEL+4;x++) assert(out[x]==0x5a5a5a5a);
        assert(!stretchRow4(out+1,from,column,weight,PANEL,WIDE));      // Not aligned: left to the scalar code
        free(from);
    }
    puts("scaler PASS");
}
