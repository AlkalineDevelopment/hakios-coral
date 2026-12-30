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

## An AI agent at the other end

The cable was built so that an AI coding agent can work on this port by itself. An agent can write a driver without it.
But then a person has to start the phone, try the change, describe what they saw and copy the log, for every single
attempt. With the cable the agent sees the result of its own work on the real device.

```
change the code -> build -> phone-usb fastboot, start the new image from RAM -> wait until iOS is up
      ^                                                                              |
      |                                                                              v
decide what to try next <- read the log, the recording, the picture <- tap, swipe, open apps
```

One round takes about ten minutes, four of them for the build. Between the versions of 2026-12-29 and 2026-12-30 the
phone was started 76 times in 17 hours, many of them at night.

### What it was used for

| Task | How the agent went about it |
|---|---|
| **Hitches while scrolling** | Recorded late frames during the same swipes again and again, read which threads ran in them, and changed one thing at a time. That turned up a Bluetooth thread that woke 4,000 times a second, and a 3 MB cache that had never been switched on for the processors |
| **Does a change really help?** | Switched that cache on and off by turns, 14 times within one start, and compared. The phone's temperature could not blur the result that way |
| **Display faults** | Took pictures while pages moved and searched them for the black boxes that drawing in tiles used to leave |
| **Cameras** | Opened iOS's Camera app, took photos with each lens, looked at them, and went back to the code for focus, colour, noise and zoom |
| **Programs that crash** | Read the names of crashing programs in the live log. Two system services had ended every ten seconds, because nothing told them how the system is signed |
| **Trying out apps** | Opened one app after the other, scrolled, closed it, and looked for slow frames and crashes |
| **Before and after** | Started the published version and the new one and put both through the same round of gestures, for the numbers in the [gallery](gallery.md#a-day-of-making-it-smoother--runs-266-to-269) |

### What went wrong, and what it taught

- **Look after every step.** A test that swiped by the clock met a slow App Library, opened the Calendar by mistake and
  went on scrolling in it. Now each step ends with a picture, the next one waits for the right page, and a step that ended
  elsewhere is thrown away.
- **Try a test on every version it is meant for** before a long run. The new version had one more app, its App Library
  looked different, and part of a long comparison had to be done again.
- **Doubt the instrument.** For hours the recorder read call chains while the program ran on, so most came out cut off
  and pointed at the wrong suspects.
- **Time the tool itself.** Each picture took six seconds until someone asked why. One missing request from the Mac was
  the reason, and now it takes 0.3.
- **Change one thing at a time.** Two changes in one build, on a phone that happened to be cooler, looked like a success
  that was mostly the temperature.

### What still needs a person

How smooth something feels, how it sounds and how the panel really looks. The slow Apps page in Settings and the lag of
the keyboard were both noticed by a person first. The agent's own test had missed them, because it only swiped fast.

### The same idea elsewhere

Any project whose result runs on a device can do this. It takes five things:

1. **See**: a picture of the real screen, in under a second.
2. **Act**: taps, swipes and buttons that take the same way through the system as a finger.
3. **Read**: the live log and a recording made for the question at hand, not only a pass or fail.
4. **Recover**: restart into the next build without a hand on the device. Here nothing is ever flashed, so the worst a
   bad build can do is end in Android.
5. **Give way**: a person always comes first. The sign at the top says who is touching, and the agent waits for its turn.

Limits belong in the tools and not only in the agent's instructions. A phone with a warm battery is not started, the
speakers can be locked for tests at night, and a release build leaves the cable out.
