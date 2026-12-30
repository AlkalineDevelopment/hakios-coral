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
| orders 18090 to 18106, session order 2010, by remote address or "local networks", with the mark LOCAL_NETWORK | `nesessionmanager` | **`configd`**, `mDNSResponder` | **This is the one** (run 174: orders 18090, 18092 and 18106 hit `configd`). iOS's Local Network privacy, "Installing default local network access policies". The router is on the local network, so its offer counts. Apple's own services should be let through first, and here they are not. Why is open. |

Ruled out by measurement:

- The signatures. `configd`, `mDNSResponder`, `nehelper`, `wifid` and SpringBoard all count as Apple's and as intact
  (run 171, flags `0x22000001`), also with a library of ours beside them.
- A general block. NECP's "drop all" and "drop unentitled" are both 0.
- The radio. Power save, speeds and keys were each tested (runs 167 to 169).

Not a cause, but easy to mistake for one: the access point sends what the phone says to all back to it. The driver
drops these echoes. And many routers send their DHCP offers to all, so a count of frames for this phone alone is no
sign of whether answers arrive.

Where to look next:

1. Which rule should let Apple's services through before the Local Network rules, and why it does not match. A skip
   rule does match `configd` when its socket is bound (rule 25 in run 171), but not when a frame arrives. The missing
   condition is probably one that this kernel answers differently: an entitlement, a signing identifier, "platform
   binary", "system signed", or one that iOS 27.2 has and this kernel does not know. `necp_policy_dump` or a list of
   all rules in the kernel log would show it.
2. Then let that condition hold and take patch 0073 out. Local Network permissions per app work again after that.
3. Whether iPadOS-nabu sees it too. Nothing in its code or notes speaks of it.

When the cause is fixed, patch 0073 goes.

## The connection that ended after a minute

Until run 182 `wifid` left the network 60 s after every join of its own and joined again 3 s later. It was not the
radio. The driver refused request 564 (FILTER_MONITOR_EVENTS). `wifid` then stops setting itself up before it listens
for the address of `en0`, takes the network for one that leads nowhere, and leaves. ProjectRelish found the same on its
phone. The driver now takes 564 and the other notices of its kind (`drivers/radio/apple80211.c`). They change nothing
in this radio.
