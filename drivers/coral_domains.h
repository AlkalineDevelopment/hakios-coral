// SPDX-License-Identifier: MIT
// Each row is a Pixel product group. Low 16 bits are TM0, high 12 TM1.
// The key is the consumer's average / filtered average / maximum group.
#pragma once
#define CORAL_DOMAINS(X) \
    X("Th0", "Coral AOSS",    0x00010001u) \
    X("Th1", "Coral CPUSS",   0x00000060u) \
    X("Th2", "Coral Die",     0x0fffffffu) \
    X("Ts0", "Coral TM0",     0x0000ffffu) \
    X("Ts3", "Coral TM1",     0x0fff0000u) \
    X("Tp1", "Coral CPU4",    0x00000880u) \
    X("Tp4", "Coral CPU7",    0x00004400u)
