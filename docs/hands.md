# The screen and a finger over the cable

Builds with `CORAL_USB=1` let the lab Mac see the screen and touch it. Whoever holds the cable can do so, as they can
read the kernel log and restart the phone. `coral_hands=0` at the start leaves it out.

```
phone-usb shot FILE.png            what the panel shows
phone-usb tap X Y [MS]             500 ms and more is a long press
phone-usb swipe X Y X2 Y2 [MS]     lifts while it moves, so a page flies on
phone-usb drag X Y X2 Y2 [MS]      rests before it lifts
phone-usb key power|up|down        a short press of a button
```

Places are pixels of the last picture, or of iOS's own screen before the first one.

| When | Picture | Finger |
|---|---|---|
| The first 12 seconds of the kernel | no, the cable is not up yet | no |
| The text of the start, before iOS draws | yes, 1440 x 3040 | no |
| iOS | yes, in the size it draws in | yes |
| A kernel panic and its report | no, nothing answers the cable then | no |

- **The picture** is a copy of the buffer the panel shows, taken by the cable's thread, packed without loss (QOI) and
  fetched in pieces of 4 KiB, in about a third of a second. It has what iOS drew. It says nothing about brightness,
  colors or flicker of the panel itself, and little about smoothness.
- **The finger** is the tenth of the touch controller. The touch thread moves it every 4 ms and sends the reports it
  sends for real ones, so real fingers work at the same time.
- **Who is touching** shows at the top of the screen: `USER` for 5 seconds after a person's touch, `RC` (remote
  control) for 30 seconds after the last request of the Mac, whose steps are often many seconds apart. The later of the
  two wins. The Mac's touches wait until no person has touched the screen for 5 seconds, and give up after half a minute.

  | A person | The Mac |
  | :---: | :---: |
  | <img src="images/sign-user.png" width="300" alt="The top of the iOS Home Screen with a small green sign above it: USER"> | <img src="images/sign-rc.png" width="300" alt="The same place with an orange sign: RC"> |

- What else the cable can do is on the pages about [smoothness](smoothness.md#measuring) (why frames were late) and
  [metal](metal.md).
- The code is in `drivers/coral_hands.h`, `drivers/coral_usb_service.h` and `drivers/coral_fts.c`. `tests/hands.c`
  unpacks pictures and follows gestures.

The three lines at the top of the screen are gone by default. `phone-usb status` has the same lines, `coral_lines=1`
brings them back:

| Line | Example | Meaning |
|---|---|---|
| 1 | `F86 MAX42 G5.0 C1.2` | frames in the last second, the longest wait between two in ms, ms a frame for the GPU, ms a frame for our own drawing |
| 2 | `257 0% R762 T16 S44` | GPU clock in MHz, how busy the GPU is, memory clock in MHz, memory traffic, temperature of the case in °C |
| 3 | `60HZ 0MA FULL U0` | the panel's rate, current into the battery, the charger, the cable's own state |
