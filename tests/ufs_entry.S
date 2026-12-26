// SPDX-License-Identifier: MIT
// QEMU-only substitute for firmware PCI setup. Never linked into the phone Image.
.text
.global start
start:
    // ECAM bus 0, device 1, function 0. Map BAR0 at the aliased PCI address.
    movz x9, #0x3f00, lsl #16
    add x9, x9, #8, lsl #12
    mov w10, #0x20000000
    str w10, [x9, #0x10]
    mov w10, #6
    strh w10, [x9, #4]
    dsb sy
    mov x9, #0x20000000
    mov w10, #1
    str w10, [x9, #0x34]
    mov w10, #0x16
    str w10, [x9, #0x90]
    mov w10, #0x70000000
    str w10, [x9, #0x50]
    mov w10, #1
    str w10, [x9, #0x60]
    dsb sy
    movz x0, #0x8450, lsl #16
    movz x1, #0x8008, lsl #16
    br x1
