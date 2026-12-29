// SPDX-License-Identifier: MIT
// Whose radio rules apply. This phone's radio stores no country. Networks announce
// theirs (802.11d, element 7), and the firmware has the rules for it. The network's
// own word comes first, then what most of the others say. The firmware still has to
// allow the channel, so a wrong word can only forbid.
#pragma once
#include <stdbool.h>
#include <stdint.h>

static inline bool
coral_ie_country(const uint8_t *ie, unsigned bytes, char cc[3])
{
	for (unsigned at = 0; at + 2 <= bytes && ie[at + 1] <= bytes - at - 2; at += 2u + ie[at + 1]) {
		if (ie[at] == 7 && ie[at + 1] >= 6) {
			const char a = (char)ie[at + 2], b = (char)ie[at + 3];

			if (a < 'A' || a > 'Z' || b < 'A' || b > 'Z' || (a == 'X' && b == 'X') || (a == 'Z' && b == 'Z')) {
				return false;                   // "no country" has codes of its own
			}
			cc[0] = a;
			cc[1] = b;
			cc[2] = 0;
			return true;
		}
	}
	return false;
}

/* 0: nobody says. 1: the network itself. Else how many others agree, two at least and more than for any other. */
static inline unsigned
coral_area_country(const struct hakios_sta_bss *own, const struct hakios_sta_bss *all, unsigned count, char cc[3])
{
	char seen[8][3];
	unsigned votes[8] = { 0 }, kinds = 0, best = 0, second = 0, which = 0;

	if (own->elements_length <= sizeof(own->elements) && coral_ie_country(own->elements, own->elements_length, cc)) {
		return 1;
	}
	for (unsigned i = 0; i < count; i++) {
		char other[3];
		unsigned k = 0;

		if (all[i].elements_length > sizeof(all[i].elements) ||
		    !coral_ie_country(all[i].elements, all[i].elements_length, other)) {
			continue;
		}
		while (k < kinds && (seen[k][0] != other[0] || seen[k][1] != other[1])) {
			k++;
		}
		if (k == kinds) {
			if (kinds == 8) {
				continue;
			}
			memcpy(seen[kinds++], other, 3);
		}
		votes[k]++;
	}
	for (unsigned k = 0; k < kinds; k++) {
		if (votes[k] > best) {
			second = best;
			best = votes[k];
			which = k;
		} else if (votes[k] > second) {
			second = votes[k];
		}
	}
	if (best < 2 || best == second) {
		return 0;
	}
	memcpy(cc, seen[which], 3);
	return best;
}
