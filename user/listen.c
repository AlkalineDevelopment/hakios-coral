// SPDX-License-Identifier: MIT
// In builds with CORAL_CAMERA_LOG: the errors iOS's media processes write to its own log,
// as notes for phone-usb log. Otherwise it does nothing.
#include "hear.h"

__attribute__((constructor)) static void coral_listen_start(void)
{
    if (CORAL_CAMERA_LOG && motion_wanted()) hear(HEAR_ERRORS);
}
