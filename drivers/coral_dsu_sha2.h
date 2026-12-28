// SPDX-License-Identifier: APSL-2.0
// Bind the existing XNU ARM64 implementation to a private descriptor.
// Only the guarded group reader uses this. Do not modify ccsha256_di().
#pragma once
#if defined(KERNEL) && !CORAL_DSU_SHA2
#error Missing DSU SHA2 build profile
#endif
#include <corecrypto/ccsha2.h>

extern void AccelerateCrypto_SHA256_compress(ccdigest_state_t,size_t,const void *);

static void coral_arm_digest(const uint8_t *data,size_t bytes,uint8_t out[32])
{
    struct ccdigest_info provider=ccsha256_ltc_di;
    provider.compress=AccelerateCrypto_SHA256_compress;
    ccdigest_ctx_decl(CCSHA256_STATE_SIZE,CCSHA256_BLOCK_SIZE,ctx);
    ccdigest_init(&provider,ctx);
    ccdigest_update(&provider,ctx,bytes,data);
    ccdigest_final(&provider,ctx,out);
    ccdigest_ctx_clear(CCSHA256_STATE_SIZE,CCSHA256_BLOCK_SIZE,ctx);
}
