// SPDX-License-Identifier: MIT
// Read the same ISAR1 fields as the Pixel test. PL011 on the QEMU virt
// board only. No firmware, filesystem or Apple programs in this probe.
.text
.global _start
_start:
    mrs x0, ID_AA64ISAR1_EL1
    mov x1, #0x09000000
    mov w2, #'P'
    str w2, [x1]
    // APA/API and GPA/GPI. Report presence only, in that order.
    tst x0, #0xff0
    cset w2, ne
    add w2, w2, #'0'
    str w2, [x1]
    tst x0, #0xff000000
    cset w2, ne
    add w2, w2, #'0'
    str w2, [x1]
    mov w2, #10
    str w2, [x1]
    dsb sy
    movz w0, #0x8400, lsl #16
    movk w0, #8                // PSCI SYSTEM_OFF
    hvc #0
1:  wfi
    b 1b
