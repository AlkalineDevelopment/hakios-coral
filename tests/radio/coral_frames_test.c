/* Host test for the words about frames. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/radio/coral_frames.h"

static const uint8_t own[6] = { 2, 1, 2, 3, 4, 5 };

static const char *
words(const uint8_t *f, size_t length)
{
	static char out[200];

	coral_frame_words(out, sizeof(out), f, length, own);
	return out;
}

static void
put_sum(uint8_t *at, uint32_t sum)
{
	while (sum >> 16) {
		sum = (sum & 0xffff) + (sum >> 16);
	}
	sum = ~sum & 0xffff;
	at[0] = (uint8_t)(sum >> 8);
	at[1] = (uint8_t)sum;
}

int
main(void)
{
	uint8_t f[14 + 20 + 8 + 300] = { 0 }, *ip = f + 14, *udp = ip + 20, *dhcp = udp + 8;
	char small[24];

	memset(f, 0xff, 6);
	memcpy(f + 6, own, 6);
	f[12] = 8;
	ip[0] = 0x45;
	ip[2] = (sizeof(f) - 14) >> 8;
	ip[3] = (sizeof(f) - 14) & 0xff;
	ip[9] = 17;
	memset(ip + 16, 0xff, 4);
	put_sum(ip + 10, coral_sum(0, ip, 20));
	udp[1] = 68;
	udp[3] = 67;
	udp[4] = 308 >> 8;
	udp[5] = 308 & 0xff;
	memcpy(dhcp + 28, own, 6);
	dhcp[240] = 53;
	dhcp[241] = 1;
	dhcp[242] = 1;
	dhcp[243] = 255;
	put_sum(udp + 6, coral_sum(0, ip + 12, 8) + 17 + 308 + coral_sum(0, udp, 308));
	assert(strcmp(words(f, sizeof(f)), "342 bytes to all from us: UDP 68 to 67, sums right and right, DHCP discover, client us") == 0);
	dhcp[250] ^= 1;
	assert(strstr(words(f, sizeof(f)), "sums right and WRONG"));
	f[6] ^= 4;
	assert(strstr(words(f, sizeof(f)), "to all from another"));
	assert(strstr(words(f, 100), "IPv4 that says 328 bytes"));
	/* Every length, and a buffer that is too small: nothing past either end (run with the address sanitizer). */
	for (size_t i = 0; i <= sizeof(f); i++) {
		uint8_t copy[sizeof(f)];
		memcpy(copy + sizeof(f) - i, f, i);
		words(copy + sizeof(f) - i, i);
	}
	assert(coral_frame_words(small, sizeof(small), f, sizeof(f), own) > 0 && strlen(small) < sizeof(small));
	memcpy(f, own, 6);
	f[13] = 6;
	ip[7] = 2;
	assert(strcmp(words(f, 60), "60 bytes to us from another: ARP answer") == 0);
	puts("frame words tests passed");
	return 0;
}
