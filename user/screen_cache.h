// SPDX-License-Identifier: MIT
// MobileGestalt keeps its answers on Data, screen size and scale included. It
// checks them against the iOS build but not against the device tree, so a
// volume from an earlier image would keep that image's screen. HakiOS init
// drops the file on every boot too. iOS makes it again. Never stop for it.
#pragma once
#define GESTALT_CACHE "/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/" \
    "Library/Caches/com.apple.MobileGestalt.plist"

static void screen_cache(void)
{
    long err=syscall6(10 /* unlink */,(long)GESTALT_CACHE,0,0,0,0,0);
    if (!err) say("CORAL SCREEN CACHE DROPPED\n");
    else if (err==-2) say("CORAL SCREEN CACHE NONE\n");
    else { say("CORAL SCREEN CACHE KEPT "); say_error(err); say("\n"); }
}
