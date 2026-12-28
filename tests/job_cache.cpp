// SPDX-License-Identifier: MIT
// Exercise the kernel verifier on private restore inputs. Never modify them.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <CommonCrypto/CommonDigest.h>
#include "../drivers/coral_job_cache.h"

static std::vector<uint8_t> contents(const char *path,size_t length)
{
    FILE *f=fopen(path,"rb");
    std::vector<uint8_t> bytes(length);
    assert(f && fread(bytes.data(),1,length,f)==length && fgetc(f)==EOF && !ferror(f));
    assert(!fclose(f));
    return bytes;
}

int main(int argc,char **argv)
{
    using namespace CoralJobs;
    assert(argc==3);
    auto cache=contents(argv[1],jobSize), sig=contents(argv[2],sigSize);
    uint8_t page[pageBytes],query[querySize];
    memcpy(query,directory,querySize);
    assert(matches(query,sizeof(query)) && !matches(nullptr,querySize));
    assert(!matches(query,querySize-1) && !matches(query,querySize+1));
    for (auto &byte:query) {
        byte^=1;
        assert(!matches(query,querySize));
        byte^=1;
    }
    bool fail=false;
    auto read=[&](size_t pos,uint8_t *out,size_t size) {
        assert(size && size<=pageBytes && pos<=jobSize-size);
        if (fail && pos+size==jobSize) return false;
        memcpy(out,cache.data()+pos,size);
        return true;
    };
    auto hash=[](const uint8_t *p,size_t n,uint8_t out[32]) {
        assert(CC_SHA256(p,static_cast<CC_LONG>(n),out)==out);
    };
    auto valid=[&]() { return validate(sig.data(),sig.size(),cache.size(),page,read,hash); };
    assert(valid());
    assert(!validate(sig.data(),sig.size()-1,cache.size(),page,read,hash));
    assert(!validate(sig.data(),sig.size(),cache.size()+1,page,read,hash));
    fail=true;
    assert(!valid());
    fail=false;
    for (size_t at:{size_t(0),cdOffset,cdOffset+firstHash,sigSize-1}) {
        sig[at]^=1;
        assert(!valid());
        sig[at]^=1;
    }
    for (size_t at=0;at<jobSize;at+=pageBytes) {
        cache[at]^=1;
        assert(!valid());
        cache[at]^=1;
    }
    cache.back()^=1;
    assert(!valid());
    cache.back()^=1;
    assert(valid());
    puts("PASS 24B156 job cache, all 619 altered pages rejected, envelope, CDHash and short reads");
}
