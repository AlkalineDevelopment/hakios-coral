// SPDX-License-Identifier: MIT
// Local verification only. Link the pinned kernel implementations on
// Apple Silicon. Never include a system image or any user data here.
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <CommonCrypto/CommonDigest.h>
#include "../drivers/coral_dsu_sha2.h"

static void standard(const uint8_t *data,size_t bytes,uint8_t out[32])
{
    const struct ccdigest_info *di=&ccsha256_ltc_di;
    ccdigest_ctx_decl(CCSHA256_STATE_SIZE,CCSHA256_BLOCK_SIZE,ctx);
    ccdigest_init(di,ctx);
    ccdigest_update(di,ctx,bytes,data);
    ccdigest_final(di,ctx,out);
    ccdigest_ctx_clear(CCSHA256_STATE_SIZE,CCSHA256_BLOCK_SIZE,ctx);
}

int main(void)
{
    _Alignas(64) static uint8_t data[65536+64];
    for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)((i*277+i/7)^i);
    uint8_t baseline[32],test[32],ref[32];
    static const unsigned lengths[]={0,1,15,55,56,63,64,65,127,128,129,4096,16384,65535,65536};
    for (unsigned off=0;off<64;off++) for (unsigned i=0;i<sizeof(lengths)/sizeof(lengths[0]);i++) {
        unsigned n=lengths[i];
        CC_SHA256(data+off,n,ref);
        standard(data+off,n,baseline);
        coral_arm_digest(data+off,n,test);
        assert(!memcmp(ref,baseline,32) && !memcmp(ref,test,32));
    }
    puts("PASS 960 size/alignment cases agree with both XNU providers and CommonCrypto");
    for (unsigned rep=0;rep<6;rep++) {
        unsigned fast=rep%2;
        uint64_t start=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        for (unsigned i=0;i<1024;i++)
            (fast ? coral_arm_digest : standard)(data+(i%16)*4,65536,test);
        uint64_t stop=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        printf("Mac host %s 64 KiB %.2f us\n",fast ? "arm64" : "generic",(stop-start)/1024000.0);
    }
    return 0;
}
