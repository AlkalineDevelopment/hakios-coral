// SPDX-License-Identifier: MIT
// A one-shot runner for the open APFS RAM root. This is not Apple's launchd.
#include <init.h>
#include "../loader/profile.h"
#include <stdbool.h>

bool show_result(unsigned child, unsigned memory, const char *release);

static bool read_value(const char *name, void *p, size_t room)
{
    size_t got = room;
    return syscall6(SYS_sysctlbyname, (long)name, (long)length(name), (long)p, (long)&got, 0, 0) == 0 &&
           got > 0 && got <= room;
}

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
    ok &= read_value("hw.ncpu", &cpus, sizeof(cpus)) && cpus == 1;
    ok &= read_value("hw.memsize", &memory, sizeof(memory)) && memory == ((CORAL_XNU_MIB - 1ULL) << 20);
    say("CORAL CPU="); say_number(cpus); say(" MiB="); say_number(memory >> 20); say("\n");
    ok &= ram_root();
    unsigned child = child_test();
    if (ok && child) {
        say("CORAL RAM TEST PASS\n");
        sleep_us(1500000);
        if (show_result(child, (unsigned)(memory >> 20), release)) {
            say("CORAL IOSURFACE SWAP PASS\n");
        } else {
            say("CORAL IOSURFACE FAILED\n");
        }
    } else {
        say("CORAL RAM TEST FAILED\n");
    }

    // XNU's existing PSCI restart interface. It has no connection to a boot slot.
    sleep_us(45000000);
    say("CORAL RESET REQUEST\n");
    const char *name = "kern.hakios.restart_phone";
    int request = 1;
    long err = syscall6(SYS_sysctlbyname, (long)name, (long)length(name), 0, 0,
                        (long)&request, sizeof(request));
    say("CORAL RESET FAILED "); say_error(err); say("\n");
    for (;;) sleep_us(1000000);
}
