# GPS

Works on the phone since run 186 (2026-12-29): Maps opens at the right place, with the blue dot and its direction.

The receiver is part of the modem. It runs in the modem's low power mode, with no SIM and no cellular radio. The first
rough position came after 36 s near a window, and one good to about 10 m after 90 s (run 181).

| Step | Where |
|---|---|
| The modem's location service (QMI LOC) is started and read | HakiOS `loc.c`, [`coral_gnss.h`](../drivers/radio/coral_gnss.h) |
| `gpsd` gets a receiver to talk to in place of an iPhone 11's | [`gnss.cpp`](../user/gnss.cpp), after HakiOS `gnss_device.cpp` |
| `locationd` takes the way to `gpsd` that works here, and accepts a position without Apple's raw measurements | [`location.c`](../user/location.c) |
| `locationd` does not start the client of a cellular modem, which it would wait for without end | [`location.c`](../user/location.c), run 182 |
| Maps gets a Metal device. It draws the map and the dot with nothing else | [metal.md](metal.md) |

iOS gives the receiver the time and a rough position from Wi-Fi, which shortens the search.

The kernel log has the number of satellites and how good a position is, never the position. A screenshot of Maps shows
where the phone is, so none belongs in this repository.

`phone-usb modem 121` turns the receiver on for 15 minutes without iOS asking for it, `phone-usb modem 120` off.
