// SPDX-License-Identifier: MIT
// A one-shot runner for the open APFS RAM root. This is not Apple's launchd.
#include <init.h>
#include "../loader/profile.h"
#include <stdbool.h>
#include "../drivers/coral_report.h"
#include "keys.h"
#ifdef CORAL_LOAD
#include "load.h"
#endif
#include "contact.h"

bool show_result(unsigned child, unsigned memory, const char *release, unsigned cpus, unsigned active, unsigned mask);
bool show_engine(const struct coral_report *v);

static bool read_value(const char *name, void *p, size_t room)
{
    size_t got = room;
    return syscall6(SYS_sysctlbyname, (long)name, (long)length(name), (long)p, (long)&got, 0, 0) == 0 &&
           got > 0 && got <= room;
}

#ifdef CORAL_UFS
#include "ufs.h"

// Only the two GPT blocks leave the driver. No partition is opened.
// Compare each byte in memory and display aggregate results only.
static void check_storage(void)
{
    static uint8_t first[CORAL_UFS_PAIR], next[CORAL_UFS_PAIR];
    struct storage_test test={0};
    const char *temp="kern.hakios.coral_tsens";
    read_value(temp,&test.before,sizeof(test.before));
    for (unsigned i=0;i<CORAL_UFS_ROUNDS;++i) {
        if (i) sleep_us(2000000);
        long fd=syscall6(SYS_open,(long)CORAL_UFS_NODE,0,0,0,0,0);
        if (fd<0) { test.error=1000+(unsigned)-fd; break; }
        uint8_t *bytes=i ? next : first;
        long n=syscall6(SYS_read,fd,(long)bytes,CORAL_UFS_PAIR,0,0,0);
        long closed=syscall6(SYS_close,fd,0,0,0,0,0);
        if (n<0) { test.error=2000+(unsigned)-n; break; }
        if (closed || n!=CORAL_UFS_PAIR) { test.error=3; break; }
        for (unsigned j=0;j<8;j++) if (bytes[j]!="EFI PART"[j]) test.error=4;
        if (i) for (unsigned j=0;j<CORAL_UFS_PAIR;j++)
            if (next[j]!=first[j]) test.error=5;
        if (test.error) break;
        test.pairs++;
    }
    if (!read_value("kern.hakios.coral_ufs",&test.kernel,sizeof(test.kernel))) test.error=6;
    for (unsigned tick=0;tick<16;++tick) {
        if (!read_value(temp,&test.after,sizeof(test.after))) test.after=0;
        if (!show_storage(&test)) break;
        sleep_us(2000000);
    }
}
#endif

static bool verify_string(const char *name, const char *expected)
{
    char out[64];
    if (!read_value(name, out, sizeof(out)-1)) return false;
    out[sizeof(out)-1] = 0;
    say(name); say("="); say(out); say("\n");
    return same(out, expected);
}

// Darwin statfs64. Only the root mount matters and it must come from the RAM disk.
struct mount64 {
    uint32_t block_size, io_size;
    uint64_t counts[5];
    uint32_t fsid[2], fields[4];
    char type[16], path[1024], source[1024];
    uint32_t reserved[8];
};
_Static_assert(sizeof(struct mount64) == 2168, "Darwin statfs64");

static bool ram_root(void)
{
    static struct mount64 mounts[8];
    long n = syscall6(347 /* getfsstat64 */, (long)mounts, sizeof(mounts), 1, 0, 0, 0);
    for (long i = 0; i < n && i < 8; i++) {
        struct mount64 *m = mounts+i;
        m->path[1023] = m->source[1023] = m->type[15] = 0;
        if (!same(m->path, "/")) continue;
        // vfs_subr names the root "root_device". HakiOS APFS sets fsid[0]
        // from vnode_specrdev(devvp), so verify the actual device number.
        say("CORAL ROOT "); say(m->type); say(" "); say(m->source);
        say(" major="); say_number(m->fsid[0] >> 24);
        say(" minor="); say_number(m->fsid[0] & 0x00ffffff); say("\n");
        return same(m->type, "apfs") && m->fsid[0] == 0x01000000;
    }
    return false;
}

static unsigned child_test(void)
{
    char *argv[] = {"/sbin/coral-check", NULL}, *env[] = {NULL};
    int pid = 0, status = -1;
    long err = syscall6(244 /* posix_spawn */, (long)&pid, (long)argv[0], 0, (long)argv, (long)env, 0);
    if (err || pid <= 1) {
        say("CORAL SPAWN FAILED\n");
        return 0;
    }
    if (syscall6(7 /* wait4 */, pid, (long)&status, 0, 0, 0, 0) != pid || status != 0) {
        say("CORAL CHILD FAILED status="); say_number((uint32_t)status); say("\n");
        return 0;
    }
    say("CORAL WAIT pid="); say_number((unsigned)pid); say(" exit=0\n");
    return (unsigned)pid;
}

// Reuse the initial IOSurface for a bounded live diagnostic. Read whole
// records from the kernel queue. An empty queue must never stall the reset.
static void watch_contact(int64_t deadline)
{
    static struct contact_test test;
    long fd=syscall6(SYS_open,(long)HAKIOS_TOUCH_DEVICE,4,0,0,0,0);
    if (fd<0) test.error=(unsigned)-fd;
    unsigned previous=0;
    for (unsigned tick=0; tick<6000; ++tick) {
        int64_t left=deadline-now_us();
        if (left<=0) break;
        unsigned seconds=(unsigned)((left+999999)/1000000);
        bool changed=previous!=seconds;
        struct coral_report r={0};
        if (!read_value("kern.hakios.coral_fts",&r,sizeof(r))) test.error=101;
        else if (r.error || r.stage!=FTS_ACTIVE) test.error=r.error ? r.error : 102;
        else test.packets=r.packets;
        if (!test.error) {
            struct hakios_touch batch[64];
            long got=syscall6(SYS_read,fd,(long)batch,sizeof(batch),0,0,0);
            if (got!=-35 && got!=-4) {
                if (got<=0 || got>(long)sizeof(batch) || got%sizeof(batch[0]))
                    test.error=got<0 ? (unsigned)-got : 103;
                else {
                    for (unsigned i=0;i<got/sizeof(batch[0]);i++) trace_record(&test,&batch[i]);
                    changed=true;
                }
            }
        }
        if (changed || test.error) {
            if (!show_contact(&test,seconds) || test.error) break;
            previous=seconds;
        }
        sleep_us(16000);
    }
    if (fd>=0) syscall6(SYS_close,fd,0,0,0,0,0);
}

static void watch_keys(uint32_t word, int64_t deadline)
{
    long fd = syscall6(SYS_open, (long)HAKIOS_TOUCH_DEVICE, 4 /* O_NONBLOCK */, 0, 0, 0, 0);
    struct keys k = { .state = word, .queue = fd >= 0, .fault = fd < 0 ? (unsigned)-fd : 0 };
    unsigned last_second = 0, old = 0;
    for (unsigned tick = 0; tick < 1000; tick++) {
        int64_t left = deadline - now_us();
        if (left <= 0) break;
        unsigned second = (unsigned)((left + 999999) / 1000000);
        if (!read_value("kern.hakios.button_state", &k.state, sizeof(k.state))) k.state = 0;
        bool changed = last_second != second || ((k.state ^ old) & 65535);
        if (k.queue) {
            struct hakios_touch records[16];
            long got = syscall6(SYS_read, fd, (long)records, sizeof(records), 0, 0, 0);
            if (got != -35 /* EWOULDBLOCK */ && got != -4 /* EINTR */) {
                changed = true;
                if (got <= 0 || got > (long)sizeof(records) || got % sizeof(records[0])) {
                    k.queue = false;
                    k.fault = got < 0 ? (unsigned)-got : 1000 + (unsigned)got;
                } else {
                    for (unsigned i = 0; i < got / sizeof(records[0]); i++) {
                        if (!accept_key(&k, records[i].type, records[i].finger)) {
                            k.queue = false;
                            k.fault = 10000 + records[i].type * 100 + records[i].finger;
                            break;
                        }
                    }
                }
            }
        }
        if (changed && !show_keys(&k, second)) break;
        last_second = second;
        old = k.state;
        sleep_us(50000);
    }
    if (fd >= 0) syscall6(SYS_close, fd, 0, 0, 0, 0, 0);
}

void start(void)
{
    long fd = syscall6(SYS_open, (long)"/dev/console", 0x20002, 0, 0, 0, 0);
    if (fd >= 0) console = (int)fd;
    if (syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0) != 1) {
        syscall6(SYS_exit, 43, 0, 0, 0, 0, 0);
        __builtin_trap();
    }
    say("\nCORAL PID 1\n");
    const char *release = "12377.121.6";
    uint32_t cpus = 0;
    uint64_t memory = 0;
    bool ok = fd >= 0;
    ok &= verify_string("kern.osrelease", release);
    ok &= verify_string("hw.board.name", "coral");
    ok &= verify_string("hw.board.soc", "sm8150");
    uint32_t state_cpu=0,active=0;
    ok &= read_value("kern.hakios.coral_cpu",&state_cpu,sizeof(state_cpu));
    unsigned target=(state_cpu>>16)&255;
    unsigned joined=state_cpu&255, physical=(state_cpu>>8)&255;
    ok &= read_value("hw.ncpu",&cpus,sizeof(cpus));
    ok &= read_value("hw.activecpu",&active,sizeof(active));
    say("CORAL SMP target="); say_number(target); say(" joined="); say_number(joined);
    say(" aff1="); say_number(physical); say(" active="); say_number(active);
    say(" mismatch="); say_number(state_cpu>>31); say("\n");
    unsigned first=(state_cpu>>24)&7;
    say("CORAL BOOT CORE="); say_number(first); say("\n");
    unsigned expected=target<=8 ? (1u<<target)-1 : 0;
    bool online=target && target<=8 && cpus==target && active==target &&
        joined==expected && (physical==expected || physical==1) && !(state_cpu>>31);
    ok &= read_value("hw.memsize", &memory, sizeof(memory)) && memory == ((CORAL_XNU_MIB - 1ULL) << 20);
    say("CORAL CPU="); say_number(cpus); say(" MiB="); say_number(memory >> 20); say("\n");
    ok &= ram_root();
    unsigned child = child_test();
    bool display = false;
    if (ok && child && online) {
        say("CORAL RAM TEST PASS\n");
#ifdef CORAL_LOAD
        load_result.first=first;
        bool checked=cpus==WORKER_COUNT && run_load();
        say("CORAL LOAD workers="); say_number(load_result.workers);
        say(" observed="); say_number(load_result.observed);
        say(" pages="); say_number(load_result.pages);
        say(" bad="); say_number(load_result.mismatches);
        say(" error="); say_number(load_result.error);
        say(checked ? " PASS\n" : " FAILED\n");
#endif
        sleep_us(1500000);
        if (show_result(child, (unsigned)(memory >> 20), release, cpus, active, joined)) {
            display = true;
            say("CORAL IOSURFACE SWAP PASS\n");
        } else {
            say("CORAL IOSURFACE FAILED\n");
        }
    } else {
        say("CORAL RAM TEST FAILED\n");
    }

#ifdef CORAL_UFS
    if (display && target==8 && first==7 && physical==255) check_storage();
    goto restart;
#endif
    // XNU's existing PSCI restart interface. It has no connection to a boot slot.
    int64_t deadline = now_us() + 45000000;
    sleep_us(5000000);
    uint32_t state = 0;
    struct coral_report v = {0};
    if (display && read_value("kern.hakios.coral_fts", &v, sizeof(v)) && v.mode) {
        if (v.mode==3 && v.stage==FTS_ACTIVE && !v.error) {
            deadline=now_us()+75000000;
            watch_contact(deadline);
        } else show_engine(&v);
    } else if (display && read_value("kern.hakios.button_state", &state, sizeof(state)) && state)
        watch_keys(state, deadline);
    int64_t left = deadline - now_us();
    if (left > 0 && left <= 75000000) sleep_us(left);
#ifdef CORAL_UFS
restart:
#endif
    say("CORAL RESET REQUEST\n");
    const char *name = "kern.hakios.restart_phone";
    int request = 1;
    long err = syscall6(SYS_sysctlbyname, (long)name, (long)length(name), 0, 0,
                        (long)&request, sizeof(request));
    say("CORAL RESET FAILED "); say_error(err); say("\n");
    for (;;) sleep_us(1000000);
}
