# Cameras and speakers

What works in iOS's own Camera app and what iOS plays, as of 2026-12-30.

## Cameras

| Camera | Sensor | In the app |
|---|---|---|
| Rear, wide | Sony IMX363, 12 MP | 1x, autofocus |
| Rear, telephoto | Sony IMX481, 16 MP | takes over by itself past its own magnification, if there is light enough |
| Front | Sony IMX520, 8 MP | fixed focus |

The Pixel 4 XL has no ultra-wide lens, so there is no 0.5x, and the app is told so.

| Works | Notes |
|---|---|
| Preview, tap to focus, brightness slider | |
| Zoom from 1x to 10x, by button and dial | |
| Photos with every pixel of the sensor | Three to five frames are laid over each other, about a second for each photo. In near darkness and in bursts four pixels count as one |
| Live Photos, Time-lapse, flash | Films are silent while there is no microphone |
| Flashlight from the Lock Screen | 100 mA for each of the two LEDs. The device tree allows 300 |
| Video, 1080p at 30 frames a second | Recorded and played by the phone's video hardware |

| Does not work | Why |
|---|---|
| 4K, 60 frames a second, slow motion | Not on offer in the app |
| Panorama | Needs a feature the Metal plug-in's compiler lacks |
| Portrait with a blurred background | No depth yet |
| Night mode | Can be switched on and adds nothing |
| Settings > Camera | Does not react |
| Flashlight in Control Center | iOS offers no button there |
| Face unlock | Its infrared parts are left alone |

The camera is the hottest thing the phone does. After five minutes the case is at about 48 °C, and Google's
[limits for the skin](cpu-thermal.md) hold the clocks down. A closed app turns the sensor off.

The way of a picture: sensor and lens ([`coral_camera.c`](../drivers/coral_camera.c)), receiver and memory
([`coral_capture.h`](../drivers/coral_capture.h)), HakiOS's capture device in iOS, then colours, scaling and merging on
the GPU ([`camera.metal`](../user/camera.metal)). The sensors' settings and the colour tables come from the phone's own
files. They stay in the private lab and are not in this repository.

## Speakers

Both speakers play what iOS plays, 48 kHz in stereo: the audio DSP takes the sound from memory
([`coral_sound.c`](../drivers/coral_sound.c)) and two CS35L36 amplifiers make it loud
([`coral_amps.h`](../drivers/coral_amps.h)).

- iOS's loudest is **16 dB under Android's**. There is no protection of the speakers by measuring them yet, as Android
  has it, and the amplifiers' own boost stays off. `phone-usb loud N` changes it for one start, 6 dB at the most.
- `phone-usb sound 6` keeps the phone silent for tests, `sound 5` ends that.
- **The microphones are silent.** Their chip needs its own firmware and start.

## Trying single parts

`phone-usb camera N`, `audio N`, `sound N`, `chips N` and `video N` ask for one step each, and `phone-usb log` shows
what came of it. The steps are listed in [`phone_usb.c`](../tools/phone_usb.c). `tests/test_media.py` runs both
drivers against simulated chips.
