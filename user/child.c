// SPDX-License-Identifier: MIT
// A different executable from PID 1. No libc, dynamic linker or shell.
#include <init.h>

void start(void)
{
    const long pid = syscall6(SYS_getpid, 0, 0, 0, 0, 0, 0);
    const long parent = syscall6(39 /* getppid */, 0, 0, 0, 0, 0, 0);
    long fd = syscall6(SYS_open, (long)"/dev/console", 0x20002, 0, 0, 0, 0);
    if (fd >= 0) console = (int)fd;
    int pass = pid > 1 && parent == 1 && fd >= 0;
    if (pass) {
        say("CORAL CHILD EXEC pid=");
        say_number((uint64_t)pid);
        say(" parent=1\n");
    }
    syscall6(SYS_exit, pass ? 0 : 42, 0, 0, 0, 0, 0);
    __builtin_trap();
}
