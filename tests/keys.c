// SPDX-License-Identifier: MIT
#define main upstream_test
#include "buttons_driver_test.c"
#undef main
#include <assert.h>

int main(void)
{
    assert(get("button_state") == 0);
    pon_generation_2();
    assert(!failures);
    unsigned state = get("button_state");
    assert((state >> 16) > 6);
    assert((state & 0xffff) == (5 << 12 | 5 << 9 | 7 << 3 | 7));
    puts("PASS: generation 2 PON status, released keys and prior power + volume down");
}
