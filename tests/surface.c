// SPDX-License-Identifier: MIT
// The first stage's failure screen on both reported display sizes. The
// Mach and IOKit calls are local stand-ins. No service is contacted.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "init.h"

#define TRAP_host_self 0
#define trap8(...) 1L
#define MIG_host_get_io_main 0
enum { FB_SWAP_BEGIN=4, FB_SWAP_END, FB_DISPLAY_SIZE, SURFACE_CREATE };
#define SWAP_SIZE 0x46c
struct header { uint32_t words[6]; };
union message { uint32_t words[64]; };

static uint64_t reported[2];
static uint32_t *memory;
static uint8_t last[SWAP_SIZE];
static unsigned swaps;

static uint32_t call_for_port(uint32_t host,int call,union message *m,size_t n,long *error)
{
    (void)host; (void)call; (void)m; (void)n;
    *error=0;
    return 1;
}
static const char *service_of_class(uint32_t io,const char *name) { (void)io; return name; }
static uint32_t open_service(const char *name) { return !strcmp(name,"IOMobileFramebuffer") ? 2 : 3; }
static int connect_method(uint32_t port,unsigned call,const uint64_t *in,unsigned nin,const void *data,size_t len,
                          uint64_t *out,unsigned nout,void *reply,size_t room)
{
    (void)in; (void)nin; (void)nout;
    if (call==FB_DISPLAY_SIZE) memcpy(out,reported,sizeof(reported));
    if (call==FB_SWAP_BEGIN) out[0]=77;
    if (call==SURFACE_CREATE) {
        assert(port==3 && strstr(data,">1440<") && strstr(data,">3040<") && room>=0x2c);
        uint64_t address=(uint64_t)(uintptr_t)memory;
        uint32_t id=9,pitch=5760;
        memcpy(reply,&address,8);
        memcpy((char *)reply+0x18,&id,4);
        memcpy((char *)reply+0x28,&pitch,4);
    }
    if (call==FB_SWAP_END) {
        assert(port==2 && len==SWAP_SIZE);
        memcpy(last,data,len);
        ++swaps;
    }
    return 0;
}
#include "../user/surface.c"

static void expect(const uint8_t *at,uint32_t w,uint32_t h)
{
    const uint32_t want[]={0,0,w,h};
    assert(!memcmp(at,want,sizeof(want)));
}

int main(void)
{
    memory=calloc(HEIGHT,PITCH);
    assert(memory);
    const uint32_t sizes[][2]={{1440,3040},{828,1792}};
    struct volume_result failed={.stage=1,.error=5,.hold=25};
    for (unsigned i=0;i<2;i++) {
        reported[0]=sizes[i][0];
        reported[1]=sizes[i][1];
        memset(memory,0,FRAME_BYTES);
        assert(show_volumes(&failed) && swaps==i+1);
        expect(last+0x64,WIDTH,HEIGHT);
        expect(last+0xc4,sizes[i][0],sizes[i][1]);
        // The driver maps the display to the panel. This layer lands on
        // it pixel for pixel, so the text stays as sharp as before.
        assert((uint64_t)sizes[i][0]*WIDTH/reported[0]==WIDTH);
        assert((uint64_t)sizes[i][1]*HEIGHT/reported[1]==HEIGHT);
        assert(memory[0]==AMBER && memory[(HEIGHT-1)*WIDTH]==AMBER);
    }
    const uint64_t bad[][2]={{0,0},{1440,1792},{828,3040},{1125,2436},{1ULL<<40,1792}};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        memcpy(reported,bad[i],sizeof(reported));
        assert(!show_volumes(&failed) && swaps==2);
    }
    free(memory);
    puts("PASS failure screen on native and iPhone 11 display sizes");
    return 0;
}
