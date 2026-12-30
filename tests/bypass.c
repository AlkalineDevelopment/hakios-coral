// SPDX-License-Identifier: MIT
// Which way a processor is allowed to load before older stores, against four kinds of firmware.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "../drivers/coral_bypass.h"

static int32_t features,version,needed;
static unsigned asked,released;
static int32_t firmware(uint32_t function,uint32_t argument)
{
    asked++;
    switch (function) {
    case PSCI_FEATURES_CALL: assert(argument==SMCCC_VERSION_CALL); return features;
    case SMCCC_VERSION_CALL: assert(!features && !argument); return version;
    case SMCCC_FEATURES_CALL: assert(version>=0x10001 && argument==SMCCC_WORKAROUND_2); return needed;
    case SMCCC_WORKAROUND_2: assert(!needed && !argument); released++; return 0;    // 0 is the fast way
    }
    assert(!"a call that was not asked about first");
    return -1;
}

int main(void)
{
    // A core with the bit never calls the firmware. Neither value of the field does.
    assert(coral_bypass_allow(0x10,firmware)==BYPASS_BIT && coral_bypass_allow(0x21,firmware)==BYPASS_BIT && !asked);
    features=-1; assert(coral_bypass_allow(0,firmware)==BYPASS_UNKNOWN && asked==1);
    features=0; version=0x10000; assert(coral_bypass_allow(1,firmware)==BYPASS_UNKNOWN && asked==3);
    version=-1; assert(coral_bypass_allow(0,firmware)==BYPASS_UNKNOWN);
    version=0x10001; needed=-1; assert(coral_bypass_allow(0,firmware)==BYPASS_NOT_SAID && !released);
    needed=-2; assert(coral_bypass_allow(0,firmware)==BYPASS_NOT_SAID && !released);
    needed=1; assert(coral_bypass_allow(0,firmware)==BYPASS_SAFE && !released);
    needed=0; assert(coral_bypass_allow(0,firmware)==BYPASS_RELEASED && released==1);
    puts("PASS Coral loads before stores: the bit, the firmware and neither");
}
