# Wi-Fi and the network rules

Status on 2026-12-29: the Pixel joins a WPA2 network by itself, gets an address and loads pages in Safari (run 172).
The driver is iPadOS-nabu's (`drivers/radio/`), with this phone's changes in the commits after its import.

## How it starts

`hakios_mpss_init()` in `drivers/radio/mpss.c` takes the 2 MB that the modem needs for its files, in one piece, at the
start of the kernel. A thread runs the 21 steps 20 seconds later. `coral_wifi=0` leaves that to the cable
(`phone-usb modem 21`). If a step fails the phone goes on without Wi-Fi and the log says why. In run 173 the memory was
asked for 86 seconds into the start instead, when none was left in one piece: step 10 stopped, no Wi-Fi.

iOS has its own switch in Settings. It works on the radio once `en0` is there. Not tested yet.

Run 174 is the first start without the cable: all 21 steps, joined, and an address 11 seconds after the lock screen.

## Why iOS refused its own programs the network

Found in run 187, fixed since run 188: an address a third of a second after joining, pages in Safari, and iOS's network
permissions in force. `patches/0073-network-rules.patch` is the fix, a few lines of the kernel moved.

The router offered an address, the offer reached the socket of `configd`, and iOS's network rules (NECP,
`bsd/net/necp.c`) kept it from `configd`: no address, no internet. The rules were those of Local Network privacy, which
`nesessionmanager` sets. Apple's own programs should never get as far as them. The table from the phone (session order
2010, shortened):

| Order | For | Result |
|---|---|---|
| 18070 | programs signed `com.apple.tv` | go on at 18080 |
| 18075 | everyone | go on at 18120, behind all that follows here |
| 18090, 18092 | addresses on the local network | refuse |
| 18104, 18106 | the same | refuse |

Apps that need the permission get rules of their own ahead of these. The kernel compared the name of the signature only
inside the part for rules that also name an app. Rule 18070 names none, so its name was never looked at and it held for
everyone. All programs went the way of the Apple TV app, past 18075 and into the refusals.

The kernel here is built from Apple's published source of iOS 26 (xnu-12377.121.6) and runs iOS 27.2.1. The older iOS
presumably had no rule of this shape. The check now stands by itself, as every other condition does.

Until then a workaround (commit fc274cb) noted refusals and carried none out, which switched iOS's network permissions
off. It is gone. What else was looked at on the way and was not the cause: the signatures of Apple's programs, NECP's
general blocks, the radio's power save, speeds and keys, rules the kernel does not know (it refuses none), and the rule
of `terminusd` at order 5000. That one is for the link to an Apple Watch and refuses rightly, as none is paired.

Not a cause, but easy to mistake for one: the access point sends what the phone says to all back to it. The driver
drops these echoes. And many routers send their DHCP offers to all, so a count of frames for this phone alone is no
sign of whether answers arrive.

## The connection that ended after a minute

Until run 182 `wifid` left the network 60 s after every join of its own and joined again 3 s later. It was not the
radio. The driver refused request 564 (FILTER_MONITOR_EVENTS). `wifid` then stops setting itself up before it listens
for the address of `en0`, takes the network for one that leads nowhere, and leaves. ProjectRelish found the same on its
phone. The driver now takes 564 and the other notices of its kind (`drivers/radio/apple80211.c`). They change nothing
in this radio.
