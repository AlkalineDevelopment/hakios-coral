// SPDX-License-Identifier: MIT
// Linux arm64 Image protocol. The loader is linked at zero and addressed PC-relatively.
.section .head,"ax"
.global image_start
image_start:
    b start
    .word 0
    .quad 0x80000
    .quad image_end
    .quad 0x0a
    .quad 0, 0, 0
    .ascii "ARM\x64"
    .word 0
start:
    msr daifset, #15
    mrs x1, CurrentEL
    cmp x1, #4
    b.ne stop
    mrs x1, sctlr_el1
    tst x1, #1
    b.ne stop
    tbnz x1, #2, stop
    msr spsel, #1
    adr x1, vectors
    msr vbar_el1, x1
    isb
    adr x1, stack_top
    mov sp, x1
    adr x1, bss_start
    adr x2, bss_end
zero:
    cmp x1, x2
    b.hs ready
    stp xzr, xzr, [x1], #16
    b zero
ready:
    bl coral_main
stop:
    wfe
    b stop
.balign 2048
vectors:
.rept 16
    b stop
    .balign 128
.endr
