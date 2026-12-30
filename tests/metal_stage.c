// The first stage's Metal decision against a small file system and kernel
// state. Every system call fails once.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#define SYS_read 3
#define SYS_write 4
#define SYS_open 5
#define SYS_close 6
#define SYS_sysctlbyname 274
struct stat64_head { uint16_t mode; };

struct world {
    int named,mounted,linked,folder_mode;
    unsigned char head[16];
    bool stock;                         // the System folder below the union
    int cache;                          // 0 absent, 1 a folder, 2 a link or file
    unsigned cache_uid,cache_mode;
    int trial;                          // 0 absent, 1 present
    unsigned trial_uid;
    bool written,synced;
    bool icons,store,aside;             // looked after once, the store, the store put aside
    unsigned calls,fail;                // number of the call that fails
    char said[400];
};
static struct world w;

static void say(const char *s) { strlcat(w.said,s,sizeof(w.said)); }
static __attribute__((unused)) void say_error(long e) { char b[24]; snprintf(b,sizeof(b),"%ld",e); say(b); }

#define FOLDER "/System/Library/Extensions"
#define CACHE "/private/var/db/hakios-metal-cache"
#define ICONS "/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.lsd.iconscache/Library/Caches/com.apple.IconsCache"
static long syscall6(long number,long a,long b,long c,long d,long e,long f)
{
    const char *path=(const char *)a;
    (void)d;
    if (++w.calls==w.fail) return -5;
    switch (number) {
    case 167: assert(!strcmp(path,"ramfs") && !strcmp((char *)b,FOLDER) && c==0x20); w.mounted=1; return 0;
    case 57: assert(w.mounted && !strcmp(path,"/private/preboot/HakiosMetal.bundle") &&
                    !strcmp((char *)b,FOLDER "/HakiosMetal.bundle")); w.linked=1; return 0;
    case 15:
        if (!strcmp(path,FOLDER)) w.folder_mode=(int)b;
        else { assert(!strcmp(path,CACHE) && w.cache==1); w.cache_mode=(unsigned)b; }
        return 0;
    case 16: assert(!strcmp(path,CACHE) && w.cache==1); w.cache_uid=(unsigned)b; return 0;
    case 136: assert(!strcmp(path,CACHE)); if (w.cache) return -17; w.cache=1; w.cache_uid=9; return 0;
    case 340: {
        struct stat64_head *st=(struct stat64_head *)b;
        if (!strcmp(path,FOLDER "/AGXMetalA13.bundle")) { st->mode=0040755; return w.stock ? 0 : -2; }
        if (!strcmp(path,CACHE)) { st->mode=w.cache==1 ? 0041777 : 0120755; return w.cache ? 0 : -2; }
        if (!strcmp(path,CACHE "/icons")) return w.icons ? 0 : -2;
        assert(!strcmp(path,CACHE "/trial"));
        st->mode=0100600;
        return w.trial ? 0 : -2;
    }
    case 10: assert(!strcmp(path,CACHE "/trial")); w.trial=0; return 0;
    case 128:
        assert(!strcmp(path,ICONS) && !strcmp((char *)b,ICONS ".software") && !w.icons);
        if (!w.store) return -2;
        if (w.aside) return -66;
        w.store=false;
        w.aside=true;
        return 0;
    case SYS_open:
        if (!strcmp(path,FOLDER "/HakiosMetal.bundle/HakiosMetal")) return w.linked ? 7 : -2;
        if (!strcmp(path,CACHE "/icons")) { assert(b==0xb01 && c==0600 && !w.icons); w.icons=true; return 9; }
        assert(!strcmp(path,CACHE "/trial") && b==0xb01 && c==0600);
        if (w.trial) return -17;
        w.trial=1; w.trial_uid=0;
        return 8;
    case SYS_read: assert(a==7 && c==16); memcpy((void *)b,w.head,16); return 16;
    case SYS_write: assert(a==8); w.written=true; return c;
    case 95: assert(a==8 && w.written); w.synced=true; return 0;
    case 123: assert(a==8); w.trial_uid=(unsigned)b; return 0;
    case SYS_close: return 0;
    case SYS_sysctlbyname:
        assert(b==(long)strlen("kern.hakios.coral_metal") && !strncmp(path,"kern.hakios.coral_metal",(size_t)b));
        if (e) { assert(!*(int *)e && f==4); w.named=0; return 0; }
        *(int *)c=w.named;
        return 0;
    }
    assert(!"unexpected system call");
}

#ifndef CORAL_METAL_FALLBACK
#include <setjmp.h>
static jmp_buf stopped;
static const char *stop_name;
static __attribute__((noreturn)) void stop(const char *what,long error) { assert(error<0); stop_name=what; longjmp(stopped,1); }
#endif
#include "../user/metal_stage.h"

static void reset(void)
{
    static const unsigned char head[16]={0xcf,0xfa,0xed,0xfe,0x0c,0,0,1,2,0,0,0x80,8};
    w=(struct world){.named=1,.stock=true,.icons=true};
    memcpy(w.head,head,16);
}
// The icons drawn without Metal go aside once, whatever the outcome of the rest.
static void icons(void)
{
    reset(); w.icons=false; w.store=true;
    metal_icons();
    assert(w.aside && !w.store && w.icons && !strcmp(w.said,"CORAL ICONS TO BE DRAWN AGAIN\n"));
    w.store=true; w.said[0]=0;                  // iOS has drawn new ones. They stay
    metal_icons();
    assert(w.store && !*w.said);
    reset(); w.icons=false;                     // A new phone has none yet
    metal_icons();
    assert(w.icons && !w.aside && !strcmp(w.said,"CORAL ICONS NOT DRAWN YET\n"));
    reset(); w.icons=false; w.store=w.aside=true;
    metal_icons();
    assert(w.store && !w.icons && !strcmp(w.said,"CORAL ICONS LEFT AS THEY ARE\n"));
}

#ifndef CORAL_METAL_FALLBACK
// The name of what stopped the boot, or NULL when it goes on with Metal
static const char *settle(void)
{
    stop_name=NULL;
    if (!setjmp(stopped)) metal_settle();
    assert(w.named==1 || stop_name);
    return stop_name;
}
int main(void)
{
    reset();
    assert(!settle() && !strcmp(w.said,"CORAL METAL ON\nCORAL METAL REQUIRED\n") && w.linked && w.cache_mode==01777);
    unsigned calls=w.calls;
    w.trial=1; w.said[0]=0;                     // Left by a build with the fallback
    assert(!settle() && !w.trial && w.named==1);
    reset(); w.named=0;
    assert(!strcmp(settle(),"Metal GPU driver") && !*w.said && !w.mounted);
    reset(); w.head[0]^=1;
    assert(!strcmp(settle(),"Metal bundle"));
    reset(); w.stock=false;
    assert(!strcmp(settle(),"Metal bundle"));
    reset(); w.cache=2;
    assert(!strcmp(settle(),"Metal shader cache"));
    // No failed call but the removal of an old trial file and the icons may go unnoticed.
    unsigned quiet=0;
    for (unsigned i=1;i<=calls;i++) {
        reset(); w.fail=i;
        if (!settle()) { quiet++; assert(w.linked && w.cache_mode==01777 && w.named==1); }
    }
    assert(quiet==2);                           // and the look at the icons
    icons();
    puts("PASS a boot without Metal stops and names the part");
}
#else
static void run(const char *said,int named)
{
    metal_settle();
    if (strcmp(w.said,said) || w.named!=named) printf("expected %s, said %s, named %d\n",said,w.said,w.named);
    assert(!strcmp(w.said,said) && w.named==named);
}

int main(void)
{
    icons();
    // The GPU driver failed or is not in this kernel: touch nothing
    reset(); w.named=0;
    run("CORAL METAL NOT NAMED\n",0);
    assert(w.calls==1 && !w.mounted && !w.cache && !w.trial);
    // First Metal boot
    reset();
    run("CORAL METAL ON\n",1);
    assert(w.linked && w.folder_mode==0555 && w.cache_uid==0 && w.cache_mode==01777);
    assert(w.trial && w.trial_uid==501 && w.written && w.synced);
    unsigned calls=w.calls;
    // It never finished its frames: once in software, then again with Metal
    struct world last=w;
    w.said[0]=0;
    run("CORAL METAL HELD BACK\n",0);
    assert(!w.trial && w.cache==1);
    w=last; w.trial=0; w.said[0]=0;             // backboardd removed it
    run("CORAL METAL ON\n",1);
    // A changed or missing bundle, a covered System folder, a planted link
    reset(); w.head[0]^=1;
    run("CORAL METAL BUNDLE UNREADABLE\n",0);
    reset(); w.head[11]=0;                      // plain arm64
    run("CORAL METAL BUNDLE UNREADABLE\n",0);
    reset(); w.stock=false;
    run("CORAL METAL BUNDLE UNREADABLE\n",0);
    reset(); w.cache=2;
    run("CORAL METAL CACHE UNAVAILABLE\n",0);
    assert(!w.cache_mode && !w.trial);
    // Whatever call fails, the boot goes on, and Metal stays only with its
    // whole preparation and a trial file on Data.
    for (unsigned i=1;i<=calls;i++) {
        reset(); w.fail=i;
        metal_settle();
        bool on=!strcmp(w.said,"CORAL METAL ON\n");
        assert(on==(w.named==1 && i!=1));
        assert(!on || (w.linked && w.trial_uid==501 && w.synced && w.cache_mode==01777));
    }
    // The names cannot be withdrawn: say so and go on
    reset(); w.trial=1; w.cache=1; w.fail=15;
    metal_settle();
    printf("%s",w.said);
    assert(strstr(w.said,"HELD BACK") && strstr(w.said,"STILL NAMED"));
    puts("PASS first Metal boot, held back boot, damage, and one failure in each call");
}
#endif
