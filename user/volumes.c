// SPDX-License-Identifier: MIT
// Read all bytes of selected files from the mounted volumes. CRC32 compares
// transfers with the Mac. It is not a code signature or a trust decision.
#include <init.h>
#include "volumes.h"

struct file_check { const char *path; unsigned bytes, crc; };
#include "ios_files.h"

static struct volume_result result;
static uint32_t table[256];
static unsigned char buffer[32768];

struct mount64 {
    uint32_t block_size, io_size;
    uint64_t counts[5];
    uint32_t fsid[2], fields[4]; // owner, type, flags, subtype
    char type[16], path[1024], source[1024];
    uint32_t reserved[8];
};
_Static_assert(sizeof(struct mount64)==2168, "Darwin statfs64");

static void finish_volumes(unsigned step, unsigned error) __attribute__((noreturn));
static void finish_volumes(unsigned step, unsigned error)
{
    result.error=error;
    result.stage=step;
    say("CORAL VOLUMES stage="); say_number(step);
    say(" error="); say_number(error);
    say(" readonly="); say_number(result.mounted);
    say(" matched="); say_number(result.matched);
    say(" total="); say_number(result.checked);
    say(" bytes="); say_number(result.bytes); say("\n");
#ifdef CORAL_SPARSE
    sleep_us(1500000);
    if (show_volumes(&result)) say("CORAL IOSURFACE SWAP PASS\n");
    else say("CORAL IOSURFACE FAILED\n");
#endif
    say(error ? "CORAL VOLUMES FAILED\n" : "CORAL VOLUMES PASS\n");
#ifdef CORAL_SPARSE
    sleep_us(45000000);
    say("CORAL RESET REQUEST\n");
    const char *name="kern.hakios.restart_phone";
    int request=1;
    long err=syscall6(SYS_sysctlbyname,(long)name,(long)length(name),0,0,
                      (long)&request,sizeof(request));
    say("CORAL RESET FAILED "); say_error(err); say("\n");
#endif
    for (;;) sleep_us(1000000);
}

void volume_error(long error)
{
    finish_volumes(1,error<0 ? (unsigned)-error : 1);
}

static void check_mounts(void)
{
    static struct mount64 mounts[16];
    const char *paths[]={"/","/private/preboot/Cryptexes/OS","/private/preboot/Cryptexes/App"};
    long n=syscall6(347 /* getfsstat64 */,(long)mounts,sizeof(mounts),1,0,0,0);
    if (n<3 || n>16) finish_volumes(2,1);
    for (unsigned i=0;i<3;i++) {
        unsigned found=0;
        for (long j=0;j<n;j++) {
            struct mount64 *m=&mounts[j];
            m->path[1023]=m->type[15]=0;
            if (!same(m->path,paths[i])) continue;
            say("CORAL APFS "); say(m->path); say(" "); say(m->type);
            say(" flags="); say_number(m->fields[2]); say("\n");
            if (!same(m->type,"apfs") || !(m->fields[2]&1)) finish_volumes(2,2+i);
            ++found;
        }
        if (found!=1) finish_volumes(2,5+i);
        ++result.mounted;
    }
}

#ifdef CORAL_SPARSE
static uint32_t feature(const char *name)
{
    uint32_t value=0;
    size_t room=sizeof(value);
    long err=syscall6(SYS_sysctlbyname,(long)name,(long)length(name),(long)&value,(long)&room,0,0);
    if (err || room!=sizeof(value)) finish_volumes(3,err<0 ? (unsigned)-err : 1);
    return value;
}

static void check_cpu(void)
{
    uint32_t id=feature("kern.hakios.coral_isa");
    uint32_t cpu=feature("kern.hakios.coral_cpu");
    result.sampled=id&255;
    result.pa_address=(id>>8)&255;
    result.pa_generic=(id>>16)&255;
    result.first=(cpu>>24)&7;
    result.active=feature("hw.activecpu");
    say("CORAL ISAR1 sampled="); say_number(result.sampled);
    say(" address="); say_number(result.pa_address);
    say(" generic="); say_number(result.pa_generic);
    say(" first="); say_number(result.first);
    say(" active="); say_number(result.active); say("\n");
    unsigned aff1=(cpu>>8)&255;
    if ((cpu>>31) || result.first!=7 || result.active!=8 ||
        result.sampled!=255 || (cpu&255)!=255 || ((cpu>>16)&255)!=8 ||
        (aff1!=255 && aff1!=1)) finish_volumes(3,2);
}
#endif

static void compare_file(const struct file_check *f)
{
    say("CORAL CHECK "); say(f->path); say("\n");
    long fd=syscall6(SYS_open,(long)f->path,0,0,0,0,0);
    if (fd<0) finish_volumes(4,(unsigned)-fd);
    unsigned total=0;
    uint32_t crc=0xffffffff;
    for (;;) {
        long n=syscall6(SYS_read,fd,(long)buffer,sizeof(buffer),0,0,0);
        if (n<0) finish_volumes(5,(unsigned)-n);
        if (!n) break;
        if ((unsigned long)n>sizeof(buffer) || (unsigned)n>f->bytes-total) finish_volumes(6,1);
        total+=(unsigned)n;
        for (long i=0;i<n;i++) crc=(crc>>8)^table[(crc^buffer[i])&255];
    }
    if (syscall6(SYS_close,fd,0,0,0,0,0)) finish_volumes(6,2);
    if (total!=f->bytes || ~crc!=f->crc) finish_volumes(6,3);
    result.bytes+=total;
    ++result.matched;
}

void check_volumes(void)
{
    result.checked=sizeof(files)/sizeof(files[0]);
    check_mounts();
#ifdef CORAL_SPARSE
    check_cpu();
#endif
    for (unsigned i=0;i<256;i++) {
        uint32_t r=i;
        for (unsigned k=0;k<8;k++) r=(r>>1)^((r&1) ? 0xedb88320u : 0);
        table[i]=r;
    }
    for (unsigned i=0;i<result.checked;i++) {
        compare_file(&files[i]);
        if (!i) {
            result.release=IOS_RELEASE;
            say("CORAL RELEASE "); say(result.release); say("\n");
        }
    }
    finish_volumes(7,0);
}
