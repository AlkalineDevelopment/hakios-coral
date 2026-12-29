// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../drivers/radio/coral_buses.h"

int main(void)
{
    // 4 bytes unit, 2 bytes width, as in the live database of this chip
    uint8_t aux[8]={0,0,0,0,16,0,0,0};
    const uint32_t unit=2050000;
    for (unsigned i=0;i<4;i++) aux[i]=(uint8_t)(unit>>(8*i));
    const uint32_t w=coral_bus_word(aux,8,CORAL_BUS_DATA);
    const uint32_t peak=w&16383;
    assert(w>>29==3 && (w>>14&16383)==peak);
    assert((uint64_t)peak*unit>=2048ull<<20 && (uint64_t)(peak-1)*unit<2048ull<<20);
    // Only on, and never a request for nothing, which would let it stop.
    assert(coral_bus_word(aux,8,0)==(3u<<29|1u<<14|1));
    assert((coral_bus_word(aux,8,65535)&16383)==16383);
    assert(!coral_bus_word(NULL,8,1) && !coral_bus_word(aux,4,1));
    memset(aux,0,4);
    assert(!coral_bus_word(aux,8,1));
    aux[2]=1; aux[4]=0;
    assert(!coral_bus_word(aux,8,1));
    for (unsigned i=0;i<CORAL_BUSES;i++) assert(strlen(coral_bus[i].name)<8);
    puts("PASS bus requests");
}
