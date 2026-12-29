# Wi-Fi and the network rules

Status on 2026-12-29: the Pixel joins a WPA2 network by itself, gets an address and loads pages in Safari (run 172).
The driver is iPadOS-nabu's (`drivers/radio/`), with this phone's changes in the commits after its import.

## How it starts

`hakios_mpss_init()` in `drivers/radio/mpss.c` takes the 2 MB that the modem needs for its files, in one piece, at the
start of the kernel. A thread runs the 21 steps 20 seconds later. `coral_wifi=0` leaves that to the cable
(`phone-usb modem 21`). If a step fails the phone goes on without Wi-Fi and the log says why. In run 173 the memory was
asked for 86 seconds into the start instead, when none was left in one piece: step 10 stopped, no Wi-Fi.

iOS has its own switch in Settings. It works on the radio once `en0` is there. Not tested yet.

## OPEN: iOS refuses its own programs the network

**This is strange and not understood. The workaround is in place, the cause is not found. Come back to it.**

What happens without the workaround: the phone joins, the router offers an address, the offer reaches the socket of
`configd` (port 68), and iOS's network rules (NECP, `bsd/net/necp.c`) keep it from `configd`. No address, no internet.
In that state Safari hung at launch and was killed after 20 seconds. With the workaround it works; whether the rules
were the reason was not looked at separately.

The workaround: `patches/0073-network-rules.patch`. NECP notes in the log what it would refuse ("NECP: let through") and
refuses nothing. So "Local Network" and other blocks per app do nothing on this phone. The owner of the phone agreed.

Seen so far:

| Rules | Set by | Hits | What we know |
|---|---|---|---|
| order 5000, all interfaces and an agent type | process 39, `terminusd` | `remotepairingdeviced`, `replicatord`, `fitnessintelligenced`, an `intelligenceflow…` | For programs that ask for the link to an Apple Watch. None is paired. Looks normal. Not our problem. |
| orders 18090 to 18106, by address, protocol or "local networks", with the mark LOCAL_NETWORK | process 283 in run 173, name unknown | `mDNSResponder` | iOS's Local Network privacy. It should let Apple's own services through. **Best lead for `configd`, not proven:** the rule that hit `configd` was never caught by name. |

Ruled out by measurement:

- The signatures. `configd`, `mDNSResponder`, `nehelper`, `wifid` and SpringBoard all count as Apple's and as intact
  (run 171, flags `0x22000001`), also with a library of ours beside them.
- A general block. NECP's "drop all" and "drop unentitled" are both 0.
- The radio. Power save, speeds and keys were each tested (runs 167 to 169).

Not a cause, but easy to mistake for one: the access point sends what the phone says to all back to it. The driver
drops these echoes. And many routers send their DHCP offers to all, so a count of frames for this phone alone is no
sign of whether answers arrive.

Where to look next:

1. Which rule hits `configd`: the log now has one line per rule and program. Run without Wi-Fi traffic of other
   programs, or note `configd` alone.
2. Who process 283 is (`phone-usb stacks 0` lists the programs), and which rule should let Apple's services through
   before the Local Network rules. Its condition is probably one that this kernel answers differently: an entitlement,
   a signing identifier, "platform binary", or one that iOS 27.2 has and this kernel does not know.
3. Whether iPadOS-nabu sees it too. Nothing in its code or notes speaks of it.

When the cause is fixed, patch 0073 goes.
