// SPDX-License-Identifier: MIT
// QEMU virt only. Check FDT and print a marker to PL011 after kexec.
.text
.global _start
_start:
    b start
    .word 0
    .quad 0x80000, end-_start, 10, 0, 0, 0
    .ascii "ARM\x64"
    .word 0
start:
    mov x1,#0x84500000
    cmp x0,x1
    b.ne fail
    ldr w2,[x0]
    mov w1,#0x0dd0
    movk w1,#0xedfe,lsl #16
    cmp w1,w2
    b.ne fail
    mov x1,#0xc8000000
    ldrb w2,[x1]
    cmp w2,#0xb7
    b.ne fail
    add x1,x1,#0x4000
    ldurb w2,[x1,#-1]
    cmp w2,#0x47
    b.ne fail
    mov x1,#0x09000000
    adr x2,message
1:  ldrb w3,[x2],#1
    cbz w3,2f
    str w3,[x1]
    b 1b
2:  dsb sy
    movz x0,#0x8400,lsl #16
    movk x0,#8
    smc #0
fail:
    wfi
    b fail
message: .asciz "CORAL KEXEC FDT PASS\n"
.balign 4096
end:
