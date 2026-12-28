// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "../drivers/coral_vrm.h"

static uint32_t db[64] = {
    [0]=1,[1]=0xc0330db,[2]=4,[3]=2<<16,
    [36]=0x616f646c,[37]=0x3431,[40]=0x40300,
    [42]=0x616f646c,[43]=0x3731,[46]=0x40330
};
static uint32_t limit;
static uint32_t read32(uintptr_t m, unsigned off)
{
    assert(m==(uintptr_t)db && off%4==0 && off+4<=limit);
    return db[off/4];
}
static int parse(unsigned bytes)
{
    struct coral_rails rails;
    limit=bytes;
    int err=coral_lookup((uintptr_t)db,bytes,read32,&rails);
    if (err) assert(!rails.analog && !rails.digital);
    else assert(rails.digital==0x40300 && rails.analog==0x40330);
    return err;
}
static void reject(int index, uint32_t word, int error)
{
    uint32_t saved=db[index];
    db[index]=word;
    assert(parse(256)==error);
    db[index]=saved;
}
int main(void)
{
    assert(coral_db_range(0x85f20000,0x20000));
    assert(!coral_db_range(0x85f20004,0x20000));
    assert(!coral_db_range(0x85dffffc,144));
    assert(!coral_db_range(0x85e00001,144));
    assert(!coral_db_range(0x85e00000,0xffffffff));
    for (unsigned n=0; n<192; ++n) assert(parse(n)!=0);
    for (unsigned n=192; n<=256; n+=4) assert(!parse(n));
    reject(0,2,CORAL_DB_HEADER);
    reject(1,0,CORAL_DB_HEADER);
    reject(35,1,CORAL_DB_HEADER);
    reject(2,0x00010004,CORAL_DB_TABLE);
    reject(3,0xffff0000,CORAL_DB_TABLE);
    reject(3,0x0002ffff,CORAL_DB_TABLE);
    reject(2,3,CORAL_DB_NOT_FOUND);
    reject(40,0x40301,CORAL_DB_ENTRY);
    reject(40,0x30300,CORAL_DB_ENTRY);
    reject(40,0x40330,CORAL_DB_ENTRY);
    reject(43,0x3431,CORAL_DB_ENTRY);
    reject(43,0x00373100,CORAL_DB_NOT_FOUND);
    reject(47,0x700001,CORAL_DB_ENTRY);
    reject(47,0xffffffff,CORAL_DB_ENTRY);
    struct coral_rails refs={0};
    assert(coral_lookup_pair((uintptr_t)db,256,read32,&refs,true)==CORAL_DB_NOT_FOUND);
    db[37]=0x3231; // ldoa12
    db[43]=0x35;   // ldoa5
    assert(!coral_lookup_pair((uintptr_t)db,256,read32,&refs,true));
    assert(refs.digital==0x40300 && refs.analog==0x40330);
    assert(parse(256)==CORAL_DB_NOT_FOUND);
    db[3]=3u<<16;
    db[52]=0x40334;
    assert(coral_lookup_pair((uintptr_t)db,256,read32,&refs,true)==CORAL_DB_ENTRY);
    assert(!refs.digital && !refs.analog);
    db[52]=0;
    db[40]=0x42100;
    assert(coral_lookup_pair((uintptr_t)db,256,read32,&refs,true)==CORAL_DB_ENTRY);
    db[40]=0x41300;
    assert(coral_lookup_pair((uintptr_t)db,256,read32,&refs,true)==CORAL_DB_ENTRY);
    puts("PASS: bounded command database, unique VRM names and separate addresses");
}
