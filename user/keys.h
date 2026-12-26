// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <board/input.h>

struct keys {
    uint32_t state;
    unsigned held, seen, count, fault;
    bool queue;
};

static inline bool accept_key(struct keys *k, uint32_t type, uint32_t key)
{
    if (key < HAKIOS_BUTTON_LOCK || key > HAKIOS_BUTTON_VOLUME_DOWN) return false;
    unsigned bit = 1u << (key - 1);
    if (type == HAKIOS_BUTTON_DOWN && !(k->held & bit)) k->held |= bit;
    else if (type == HAKIOS_BUTTON_UP && (k->held & bit)) {
        k->held &= ~bit;
        k->seen |= bit;
    } else return false;
    ++k->count;
    return true;
}

bool show_keys(const struct keys *k, unsigned seconds);
