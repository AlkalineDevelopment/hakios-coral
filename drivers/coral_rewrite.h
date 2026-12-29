// SPDX-License-Identifier: APSL-2.0
// Present arm64e code from the verified System disk without the instructions
// that Cortex-A76 and A55 do not have. The word rules are those of HakiOS
// common's arch/arm64/tools/pacstrip.c. tests/rewrite.c compares all 2^32.
// The flash, its digests and the Data owner record keep the original bytes.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef KERNEL
#include <sys/systm.h>
#else
#include <string.h>
#endif

#define CORAL_REWRITE_CHUNK 65536u
#define CORAL_REWRITE_NOP 0xd503201fu

// Offsets are from the start of the logical System disk. A code run is in
// 32-bit words, so the 15.5 GB disk fits. A patch replaces page hashes in a
// CodeDirectory, because XNU checks each cache page as it enters a process.
// Both lists are sorted. A run may cross groups. Neither list may overlap.
struct coral_code_run { uint32_t first,count; };
struct coral_patch_run { uint64_t at; uint32_t bytes,from; };
struct coral_rewrite_table {
    const struct coral_code_run *code;
    const struct coral_patch_run *patch;
    const uint8_t *data;
    unsigned runs,patches,bytes;
};

// One in about 27 words of the cache matches. Reject the others without a
// jump that depends on the opcode. A match may still have no rewrite.
static inline bool coral_rewrite_candidate(uint32_t x)
{
    return ((x&0xfe9ff800)==0xd61f0800)|((x&0xffff8000)==0xdac10000)|((x&0xffe0fc00)==0x9ac03000)|
           ((x&0xff200400)==0xf8200400)|((x&0x3fbffc00)==0x19000000);
}

// Every other word, including the hint-space forms that are NOPs here, stays
// as it is. The emulator in a64emu.c gives the same result for a missed one.
static inline uint32_t coral_rewrite_word(uint32_t x)
{
    const uint32_t base=x&0x3ff,rn=base&0x3e0;
    switch (x>>24) {
    case 0xd6:
        if ((x&0xfffffbff)==0xd65f0bff) return 0xd65f03c0;            // RETAA, RETAB
        if ((x&0xfffff81f)==0xd61f081f) return 0xd61f0000|rn;         // BRAAZ, BRABZ
        if ((x&0xfffff81f)==0xd63f081f) return 0xd63f0000|rn;         // BLRAAZ, BLRABZ
        break;
    case 0xd7:
        if ((x&0xfffff800)==0xd71f0800) return 0xd61f0000|rn;         // BRAA, BRAB
        if ((x&0xfffff800)==0xd73f0800) return 0xd63f0000|rn;         // BLRAA, BLRAB
        break;
    case 0xda: // PAC*, AUT* and XPAC* change Xd in place. The Z forms need Rn 31.
        if ((x&0xffffc000)==0xdac10000 && (((x>>10)&15)<8 || rn==0x3e0)) return CORAL_REWRITE_NOP;
        if ((x&0xfffffbe0)==0xdac143e0) return CORAL_REWRITE_NOP;
        break;
    case 0x9a:
        if ((x&0xffe0fc00)==0x9ac03000) return 0xca000000|(x&0x1f03ff); // PACGA to EOR
        break;
    case 0xf8: // LDRAA, LDRAB. The offset is SExt(S:imm9) times eight.
        if (x&(1u<<21) && x&(1u<<10)) {
            int32_t off=(int32_t)(((x>>12)&0x1ff)|((x>>13)&0x200));
            if (off&0x200) off-=0x400;
            off*=8;
            if (x&(1u<<11)) {
                if (off>=-256 && off<=255) return 0xf8400c00|((uint32_t)off&0x1ff)<<12|base;
            } else if (off>=0) return 0xf9400000|(uint32_t)(off/8)<<10|base;
            else if (off>=-256) return 0xf8400000|((uint32_t)off&0x1ff)<<12|base;
        }
        break;
    case 0x19: case 0x59: case 0x99: case 0xd9:
        if ((x&0x3ffffc00)==0x19000000) return (x&0xc0000000)|0x089ffc00|base; // STLUR #0
        if ((x&0x3ffffc00)==0x19400000) return (x&0xc0000000)|0x38bfc000|base; // LDAPUR #0
        break;
    }
    return x;
}

// Reject the complete table before the disk is published. Applying it later
// never depends on an unchecked offset.
static inline bool coral_rewrite_valid(const struct coral_rewrite_table *t,uint64_t disk)
{
    if (!t->runs || !t->code || (t->patches && (!t->patch || !t->data)) || disk%CORAL_REWRITE_CHUNK)
        return false;
    uint64_t end=0;
    for (unsigned i=0;i<t->runs;i++) {
        uint64_t first=t->code[i].first*4ull,last=first+t->code[i].count*4ull;
        if (!t->code[i].count || first<end || last>disk) return false;
        end=last;
    }
    uint32_t used=0;
    unsigned k=0;
    end=0;
    for (unsigned i=0;i<t->patches;i++) {
        const struct coral_patch_run p=t->patch[i];
        if (!p.bytes || p.from!=used || p.bytes>t->bytes-used || p.at<end ||
            p.at>disk || p.bytes>disk-p.at) return false;
        used+=p.bytes;
        end=p.at+p.bytes;
        while (k<t->runs && (t->code[k].first+(uint64_t)t->code[k].count)*4<=p.at) k++;
        if (k<t->runs && t->code[k].first*4ull<end) return false;
    }
    return used==t->bytes;
}

// The boot argument selects original (0) or rewritten (1) code. A missing or
// other value, a table made for another disk and a bad table are errors.
// The caller keeps the disk closed instead of falling back.
static inline unsigned coral_rewrite_admit(bool found,uint32_t wanted,const uint8_t index[32],
    const uint8_t expected[32],const struct coral_rewrite_table *t,uint64_t disk,bool *on)
{
    *on=false;
    if (!found || wanted>1) return 95;
    if (memcmp(index,expected,32) || !coral_rewrite_valid(t,disk)) return 96;
    *on=wanted==1;
    return 0;
}

// One complete group, after its digest and before anything can read it.
// Aligned words never cross a group. A split hash is two separate pieces.
// Return the number of instructions changed.
static inline unsigned coral_rewrite_group(const struct coral_rewrite_table *t,unsigned group,uint8_t *data)
{
    const uint64_t start=(uint64_t)group*CORAL_REWRITE_CHUNK,stop=start+CORAL_REWRITE_CHUNK;
    unsigned lo=0,hi=t->runs,changed=0;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if ((t->code[mid].first+(uint64_t)t->code[mid].count)*4<=start) lo=mid+1;
        else hi=mid;
    }
    for (;lo<t->runs && t->code[lo].first*4ull<stop;lo++) {
        uint64_t a=t->code[lo].first*4ull,b=a+t->code[lo].count*4ull;
        if (a<start) a=start;
        if (b>stop) b=stop;
        for (uint8_t *p=data+(a-start),*end=data+(b-start);p<end;p+=4) {
            uint32_t was,now;
            __builtin_memcpy(&was,p,4);
            if (__builtin_expect(!coral_rewrite_candidate(was),1)) continue;
            now=coral_rewrite_word(was);
            if (now==was) continue;
            __builtin_memcpy(p,&now,4);
            changed++;
        }
    }
    lo=0;
    hi=t->patches;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (t->patch[mid].at+t->patch[mid].bytes<=start) lo=mid+1;
        else hi=mid;
    }
    for (;lo<t->patches && t->patch[lo].at<stop;lo++) {
        uint64_t a=t->patch[lo].at,b=a+t->patch[lo].bytes;
        const uint8_t *from=t->data+t->patch[lo].from;
        if (a<start) { from+=start-a; a=start; }
        if (b>stop) b=stop;
        memcpy(data+(a-start),from,(size_t)(b-a));
    }
    return changed;
}
