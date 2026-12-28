// SPDX-License-Identifier: APSL-2.0
// 24B156 detached job cache verification. Based on the verification
// contract in Cepheus LaunchdCacheSignature.h, see NOTICE.md.
#pragma once

namespace CoralJobs {
#include "coral_job_pin.h"
constexpr size_t jobSize=2534100, sigSize=20109, pageBytes=4096;
constexpr size_t cdOffset=44, cdSize=20017, firstHash=209, querySize=20;
static_assert(cdOffset+cdSize<=sigSize,"CodeDirectory bounds");
static_assert(firstHash+32*((jobSize+pageBytes-1)/pageBytes)==cdSize,"hash coverage");

static inline bool matches(const void *query,size_t bytes)
{
    return bytes==querySize && query && !memcmp(query,directory,querySize);
}

// The envelope and CodeDirectory must match the fixed restore before
// interpreting the table of page digests, including the partial last page.
template<typename Read,typename Hash>
bool validate(const uint8_t *sig,size_t length,size_t jobs,uint8_t *page,Read read,Hash hash)
{
    if (!sig || !page || length!=sigSize || jobs!=jobSize) return false;
    uint8_t sum[32];
    hash(sig,length,sum);
    if (memcmp(sum,envelope,sizeof(sum))) return false;
    const uint8_t *cd=sig+cdOffset;
    hash(cd,cdSize,sum);
    if (memcmp(sum,directory,sizeof(sum))) return false;
    for (size_t start=0; start<jobs; start+=pageBytes) {
        size_t bytes=jobs-start;
        if (bytes>pageBytes) bytes=pageBytes;
        if (!read(start,page,bytes)) return false;
        hash(page,bytes,sum);
        if (memcmp(sum,cd+firstHash+(start/pageBytes)*sizeof(sum),sizeof(sum))) return false;
    }
    return true;
}
} // namespace CoralJobs
