// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "../user/audio.c"

int main(void)
{
    assert(audio_absent("com.apple.BTAudioHALPlugin.xpc"));
    assert(!audio_absent(NULL) && !audio_absent("") && !audio_absent("com.apple.BTAudioHALPlugin") && !audio_absent("com.apple.bluetooth.xpc"));
    assert(!audio_connect("com.apple.BTAudioHALPlugin.xpc",NULL,0));
    // Every other name still gets its connection.
    xpc_connection_t other=audio_connect("org.hakios.coral.nobody",NULL,0);
    assert(other);
    xpc_connection_set_event_handler(other,^(xpc_object_t event) { (void)event; });
    xpc_connection_resume(other);
    xpc_connection_cancel(other);
    puts("audio PASS");
}
