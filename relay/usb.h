// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>

// Receive one file with known size and SHA-256. No block access or shell.
void *receive_disk(size_t size, const unsigned char digest[32]);
void step(const char *message);
_Noreturn void fail(const char *message);
