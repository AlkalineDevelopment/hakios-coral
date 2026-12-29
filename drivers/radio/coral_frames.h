/*
 * What kind of frames pass just after a network is joined: for finding out why no address comes.
 * Kinds, sizes and whether checksums add up. Never an address, a name or contents.
 */

static inline uint32_t
coral_sum(uint32_t sum, const uint8_t *p, size_t length)
{
	for (size_t i = 0; i < length; i++) {
		sum += i & 1 ? p[i] : (uint32_t)p[i] << 8;
	}
	return sum;
}

static inline bool
coral_sum_right(uint32_t sum)
{
	while (sum >> 16) {
		sum = (sum & 0xffff) + (sum >> 16);
	}
	return sum == 0xffff;
}

/* `own` is this phone's address on the network. Returns the length of what is in `out`. */
static inline int
coral_frame_words(char *out, size_t size, const uint8_t *f, size_t length, const uint8_t own[6])
{
	static const uint8_t all[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, none[6] = { 0 };
	const uint8_t *ip = f + 14;
	const uint16_t type = length >= 14 ? (uint16_t)(f[12] << 8 | f[13]) : 0;
	int n;

	if (length < 14) {
		return snprintf(out, size, "%zu bytes", length);
	}
	n = snprintf(out, size, "%zu bytes to %s from %s: ", length, memcmp(f, all, 6) == 0 ? "all" : f[0] & 1 ? "a group" :
	    memcmp(f, own, 6) == 0 ? "us" : "one other", memcmp(f + 6, own, 6) == 0 ? "us" : memcmp(f + 6, none, 6) == 0 ? "NOBODY" : "another");
	if (n < 0 || (size_t)n >= size) {
		return n;
	}
	out += n;
	size -= (size_t)n;
	if (type == 0x0806 && length >= 42) {
		return n + snprintf(out, size, "ARP %s", ip[7] == 1 ? "question" : ip[7] == 2 ? "answer" : "?");
	}
	if (type == 0x86dd && length >= 14 + 40 + 1) {
		return n + snprintf(out, size, "IPv6 next %u kind %u", ip[6], ip[40]);
	}
	if (type != 0x0800 || length < 14 + 20 || (ip[0] & 0xf) < 5) {
		return n + snprintf(out, size, "type %#x", type);
	}
	const size_t head = 4u * (ip[0] & 0xf), whole = (size_t)ip[2] << 8 | ip[3];

	if (whole < head || 14 + whole > length) {
		return n + snprintf(out, size, "IPv4 that says %zu bytes", whole);
	}
	const char *const sum = coral_sum_right(coral_sum(0, ip, head)) ? "right" : "WRONG";
	const uint8_t *l4 = ip + head;
	const size_t rest = whole - head;

	if (ip[9] != 17 || rest < 8) {
		return n + snprintf(out, size, "IPv4 protocol %u, sum %s", ip[9], sum);
	}
	const size_t udp = (size_t)l4[4] << 8 | l4[5];
	const uint32_t pseudo = coral_sum(0, ip + 12, 8) + 17 + (uint32_t)udp;
	const char *const inner = l4[6] == 0 && l4[7] == 0 ? "absent" :
	    udp == rest && coral_sum_right(coral_sum(pseudo, l4, rest)) ? "right" : "WRONG";
	const unsigned from = (unsigned)l4[0] << 8 | l4[1], to = (unsigned)l4[2] << 8 | l4[3];

	n += snprintf(out, size, "%sUDP %u to %u, sums %s and %s", ip[16] == 255 ? "" : ip[16] >= 224 ? "" : "for one address, ", from, to, sum, inner);
	if ((from == 68 && to == 67) || (from == 67 && to == 68)) {
		static const char *const kinds[] = { "?", "discover", "offer", "request", "decline", "ack", "nak", "release", "inform" };
		unsigned kind = 0;

		for (size_t at = 8 + 240; at + 2 < rest && l4[at] != 255; at += l4[at] == 0 ? 1 : 2u + l4[at + 1]) {
			if (l4[at] == 53) {
				kind = l4[at + 2] < 9 ? l4[at + 2] : 0;
			}
		}
		const size_t used = strlen(out);

		if (used < size) {
			n += snprintf(out + used, size - used, ", DHCP %s, client %s", kinds[kind],
			    rest >= 8 + 34 && memcmp(l4 + 8 + 28, own, 6) == 0 ? "us" : "another");
		}
	}
	return n;
}
