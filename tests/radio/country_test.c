// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../drivers/radio/include/sta.h"
#include "../../drivers/radio/coral_country.h"

static struct hakios_sta_bss bss(const char *cc)
{
    struct hakios_sta_bss b={.elements={0,4,'h','o','m','e'},.elements_length=6};
    if (cc) {
        const uint8_t ie[]={7,6,(uint8_t)cc[0],(uint8_t)cc[1],' ',1,11,30};
        memcpy(b.elements+6,ie,sizeof(ie));
        b.elements_length=14;
    }
    return b;
}

int main(void)
{
    char cc[3];
    struct hakios_sta_bss own=bss("AT"),none=bss(NULL),all[24];
    unsigned n=0;
    assert(coral_area_country(&own,all,0,cc)==1 && !strcmp(cc,"AT"));
    assert(!coral_area_country(&none,all,0,cc));
    all[n++]=bss("AT");
    assert(!coral_area_country(&none,all,n,cc));                // One other is not enough
    all[n++]=bss("DE");
    all[n++]=bss(NULL);
    assert(!coral_area_country(&none,all,n,cc));
    all[n++]=bss("DE");
    assert(coral_area_country(&none,all,n,cc)==2 && !strcmp(cc,"DE"));
    all[n++]=bss("AT");
    assert(!coral_area_country(&none,all,n,cc));                // A tie decides nothing
    all[n++]=bss("XX"); all[n++]=bss("ZZ"); all[n++]=bss("a1"); all[n++]=bss("XX"); all[n++]=bss("XX");
    assert(!coral_area_country(&none,all,n,cc));
    all[n++]=bss("AT");
    assert(coral_area_country(&none,all,n,cc)==3 && !strcmp(cc,"AT"));
    // Damaged elements: lengths past the end, and more than there is room for.
    struct hakios_sta_bss bad=bss("AT");
    for (unsigned cut=0;cut<14;cut++) { bad.elements_length=(uint16_t)cut; assert(!coral_area_country(&bad,all,0,cc)); }
    bad.elements_length=0xffff;
    assert(!coral_area_country(&bad,all,0,cc));
    for (unsigned i=0;i<n;i++) all[i].elements_length=0xffff;
    assert(!coral_area_country(&none,all,n,cc));
    puts("PASS the country of the networks around");
}
