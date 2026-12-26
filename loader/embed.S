// SPDX-License-Identifier: MIT
.section .payload,"a"
.global payload_start
payload_start:
.incbin "payload.bin"
