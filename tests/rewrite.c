// SPDX-License-Identifier: MIT
// The kernel's rewrite against pacstrip's own decoder, and the table bounds.
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../drivers/coral_rewrite.h"
#include "pacstrip_words.inc"

// Every 32-bit word. A class that pacstrip leaves alone must stay as it is.
struct part { uint32_t top; uint64_t seen[NREW],left; };
static void *words(void *arg)
{
    struct part *p=arg;
    for (uint32_t i=0;;i++) {
        uint32_t x=p->top<<28|i,want=x,out=x;
        int c=classify(x,&out);
        if (c>=0 && c<NREW) {
            want=out;
            p->seen[c]++;
        } else if (c>=LEFT0 && c<LEFT0+NLEFT) p->left++;
        uint32_t got=coral_rewrite_word(x);
        // The filter may pass a word without a rewrite, never drop one.
        if (got!=want || (got!=x && !coral_rewrite_candidate(x)) || coral_rewrite_word(got)!=got) {
            fprintf(stderr,"%08x gives %08x, pacstrip %08x\n",x,got,want);
            abort();
        }
        if (i==0x0fffffff) return NULL;
    }
}

static void test_words(void)
{
    static struct part parts[16];
    pthread_t thread[16];
    for (unsigned i=0;i<16;i++) {
        parts[i].top=i;
        assert(!pthread_create(&thread[i],NULL,words,&parts[i]));
    }
    for (unsigned i=0;i<16;i++) assert(!pthread_join(thread[i],NULL));
    // Encoding counts follow from the free fields of each class.
    static const uint64_t expected[NREW]={2,2*32*32,2*32*32,2*32,2*32,8*1024+8*32,2*32,32768,
        2*512*1024,2*32*1024,2*64*1024,4*1024,4*1024};
    uint64_t left=0;
    for (unsigned k=0;k<NREW;k++) {
        uint64_t n=0;
        for (unsigned i=0;i<16;i++) n+=parts[i].seen[k];
        printf("%8llu %s\n",(unsigned long long)n,rew_name[k]);
        assert(n==expected[k]);
    }
    for (unsigned i=0;i<16;i++) left+=parts[i].left;
    assert(left);
    puts("PASS all 4294967296 instruction words match pacstrip");
}

enum { SIZE=CORAL_REWRITE_CHUNK };
static uint8_t disk[4*SIZE],before[4*SIZE];

static void put(uint64_t at,uint32_t word) { memcpy(disk+at,&word,4); }
static uint32_t get(uint64_t at) { uint32_t v; memcpy(&v,disk+at,4); return v; }

static void test_groups(void)
{
    static const uint32_t retab=0xd65f0fff,ret=0xd65f03c0,ldraa=0xf8200420,ldr=0xf9400020;
    // Two runs touch at a group edge. The second spans a complete group.
    static const struct coral_code_run code[]={{0,2},{SIZE/4-1,1},{SIZE/4,SIZE/4+1}};
    uint8_t data[40];
    for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(200+i);
    // One hash is split between groups 2 and 3. The last ends the disk.
    const struct coral_patch_run patch[]={{3ull*SIZE-5,32,0},{4ull*SIZE-8,8,32}};
    const struct coral_rewrite_table t={code,patch,data,3,2,sizeof(data)};
    assert(coral_rewrite_valid(&t,sizeof(disk)));
    for (size_t i=0;i<sizeof(disk);i+=4) put(i,i%8 ? retab : ldraa);
    memcpy(before,disk,sizeof(disk));
    unsigned changed=0;
    for (unsigned g=0;g<4;g++) changed+=coral_rewrite_group(&t,g,disk+g*SIZE);
    assert(changed==2+1+SIZE/4+1);
    for (uint64_t i=0;i<sizeof(disk);i+=4) {
        bool inside=i<8 || (i>=SIZE-4 && i<2*SIZE+4);
        if (i>=3*SIZE-8 && i<3*SIZE+28) continue;
        if (i>=4*SIZE-8) continue;
        assert(get(i)==(inside ? (i%8 ? ret : ldr) : (i%8 ? retab : ldraa)));
    }
    assert(!memcmp(disk+3*SIZE-8,before+3*SIZE-8,3));
    assert(!memcmp(disk+3*SIZE-5,data,32));
    assert(!memcmp(disk+3*SIZE+27,before+3*SIZE+27,1));
    assert(!memcmp(disk+4*SIZE-8,data+32,8));
    // A second pass is a no-op. A group on its own gives the same bytes.
    static uint8_t again[4*SIZE];
    memcpy(again,disk,sizeof(disk));
    for (unsigned g=0;g<4;g++) assert(!coral_rewrite_group(&t,g,again+g*SIZE));
    assert(!memcmp(again,disk,sizeof(disk)));
    for (unsigned g=4;g--;) {
        memcpy(again+1,before+g*SIZE,SIZE); // unaligned buffer
        coral_rewrite_group(&t,g,again+1);
        assert(!memcmp(again+1,disk+g*SIZE,SIZE));
    }
    // A group past the table stays untouched, also at the end of 32 bits.
    memcpy(again,before,SIZE);
    assert(!coral_rewrite_group(&t,4,again) && !coral_rewrite_group(&t,UINT32_MAX,again));
    assert(!memcmp(again,before,SIZE));
}

static void test_tables(void)
{
    static const uint64_t room=8ull*SIZE;
    static const uint8_t data[64];
    struct { struct coral_code_run code[2]; struct coral_patch_run patch[2]; uint64_t disk; unsigned bytes; bool good; } cases[]={
        {{{0,4},{4,4}},{{100,32,0},{132,32,32}},room,64,true},
        {{{0,4},{SIZE*2-1,1}},{{100,32,0},{room-32-4,32,32}},room,64,true},
        {{{0,0},{4,4}},{{100,32,0},{132,32,32}},room,64,false},        // empty run
        {{{0,5},{4,4}},{{100,32,0},{132,32,32}},room,64,false},        // overlap
        {{{4,4},{0,4}},{{100,32,0},{132,32,32}},room,64,false},        // order
        {{{0,4},{SIZE*2-1,2}},{{100,32,0},{132,32,32}},room,64,false}, // past the disk
        {{{0,4},{UINT32_MAX,UINT32_MAX}},{{100,32,0},{132,32,32}},room,64,false},
        {{{0,4},{4,4}},{{100,32,0},{131,32,32}},room,64,false},        // patch overlap
        {{{0,4},{4,4}},{{132,32,0},{100,32,32}},room,64,false},        // patch order
        {{{0,4},{4,4}},{{100,32,0},{132,32,31}},room,64,false},        // gap in the data
        {{{0,4},{4,4}},{{100,32,0},{132,33,32}},room,64,false},        // past the data
        {{{0,4},{4,4}},{{100,32,0},{132,32,32}},room,65,false},        // unused data
        {{{0,4},{4,4}},{{100,32,0},{132,0,32}},room,32,false},         // empty patch
        {{{0,4},{4,4}},{{100,32,0},{room-31,32,32}},room,64,false},    // past the disk
        {{{0,4},{4,4}},{{100,32,0},{UINT64_MAX-3,32,32}},room,64,false},
        {{{0,4},{4,4}},{{31,32,0},{132,32,32}},room,64,false},         // patch in code
        {{{0,4},{40,4}},{{16,144,0},{162,32,32}},room,64,false},       // code in a patch
        {{{0,4},{4,4}},{{100,32,0},{132,32,32}},room-4,64,false},      // partial group
        {{{0,4},{4,4}},{{100,32,0},{132,32,32}},0,64,false},
    };
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        struct coral_rewrite_table t={cases[i].code,cases[i].patch,data,2,2,cases[i].bytes};
        if (coral_rewrite_valid(&t,cases[i].disk)!=cases[i].good) {
            fprintf(stderr,"table %u\n",i);
            abort();
        }
    }
    struct coral_rewrite_table none={0},code_only={cases[0].code,NULL,NULL,2,0,0};
    assert(!coral_rewrite_valid(&none,room) && coral_rewrite_valid(&code_only,room));
}

static void test_admission(void)
{
    static const struct coral_code_run code={3,9},far={SIZE,1};
    static const struct coral_rewrite_table good={&code,NULL,NULL,1,0,0},bad={&far,NULL,NULL,1,0,0};
    uint8_t index[32],other[32];
    for (unsigned i=0;i<32;i++) other[i]=index[i]=(uint8_t)i;
    other[31]^=1;
    bool on=true;
    assert(!coral_rewrite_admit(true,1,index,index,&good,SIZE,&on) && on);
    assert(!coral_rewrite_admit(true,0,index,index,&good,SIZE,&on) && !on);
    on=true;
    assert(coral_rewrite_admit(false,1,index,index,&good,SIZE,&on)==95 && !on);
    assert(coral_rewrite_admit(true,2,index,index,&good,SIZE,&on)==95 && !on);
    // Both settings need the right table, so an A/B pair differs in one bit.
    for (unsigned wanted=0;wanted<2;wanted++) {
        assert(coral_rewrite_admit(true,wanted,index,other,&good,SIZE,&on)==96 && !on);
        assert(coral_rewrite_admit(true,wanted,index,index,&bad,SIZE,&on)==96 && !on);
    }
}

int main(int argc,char **argv)
{
    if (argc==2 && !strcmp(argv[1],"words")) {
        test_words();
        return 0;
    }
    test_groups();
    test_tables();
    test_admission();
    puts("PASS group edges, split hashes, repeated and unaligned rewrites, 19 tables, boot argument");
    return 0;
}
