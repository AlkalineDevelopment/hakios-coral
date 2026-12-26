// SPDX-License-Identifier: MIT
#define main upstream_test
#include "input_queue_test.c"
#undef main
#include <assert.h>

int main(void)
{
    struct hakios_touch key = {0};
    struct uio u = { .base = (char *)&key, .resid = sizeof(key) };
    hakios_input_init();
    assert(touch_read(0, &u, IO_NDELAY) == EWOULDBLOCK);
    assert(u.resid == sizeof(key));
    hakios_touch_post(HAKIOS_BUTTON_DOWN, HAKIOS_BUTTON_LOCK, 0, 0);
    assert(touch_read(0, &u, IO_NDELAY) == 0);
    assert(!u.resid && key.type == HAKIOS_BUTTON_DOWN && key.finger == HAKIOS_BUTTON_LOCK);
    u.resid = sizeof(key);
    assert(touch_read(0, &u, IO_NDELAY) == EWOULDBLOCK);
    puts("PASS: nonblocking idle, read and drained input queue");
}
