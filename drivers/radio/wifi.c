// SPDX-License-Identifier: APSL-2.0
// In place of HakiOS's wifi.c, which starts another phone's radio on a processor
// this chip does not have. mpss.c does the work here. These are the entry points
// that the rest of the kernel names.
#include <libkern/libkern.h>
#include <sys/systm.h>
#include <sys/board/input.h>

void hakios_wifi_init(void) {}
void hakios_wifi_stop(void) {}
void hakios_wifi_quiesce(void) {}

// Asked only by lx.c, another radio's driver, which is in the kernel and never started.
bool hakios_wifi_dsp_is_up(void) { return false; }
uint32_t hakios_wifi_option(__unused const char *name) { return 0; }
int hakios_wifi_say(__unused const char *format, ...) { return 0; }
const uint8_t *hakios_wifi_driver_file(__unused const char *name, __unused uint64_t *size) { return NULL; }
bool hakios_wifi_radio_map(__unused uint64_t physical, __unused uint64_t size, __unused unsigned long long *address) { return false; }
bool hakios_wifi_radio_window(__unused uint64_t *physical, __unused uint64_t *size) { return false; }
bool hakios_wifi_radio_msi(__unused unsigned long long *address, __unused uint32_t *data, __unused uint32_t *first) { return false; }
bool hakios_wifi_network(__unused uint8_t *name, __unused unsigned *name_length, __unused uint8_t *phrase, __unused unsigned *phrase_length) { return false; }

// mpss.c waits for it when Bluetooth is on. Its driver brings its own.
int hakios_bt_bringup_done = 1;
