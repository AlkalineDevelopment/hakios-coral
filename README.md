# HakiOS for Google Pixel 4 XL

An experimental native XNU port for **Pixel 4 XL (coral)**, targeting **iOS 27.2.1 (24B156)** on the Snapdragon 855. XNU reads the iOS system volume from the phone’s UFS storage. All phone tests use temporary boots. **Do not flash the test images.**

The Pixel 4 XL **boots all the way into iOS** and is usable there: unlock it, open apps, take photos, browse in Safari, find yourself in Maps.

| Lock Screen | Home Screen |
| :---: | :---: |
| <img src="docs/images/lock-screen-188.png" width="300" alt="The iOS Lock Screen at 8:59 with a striped yellow wallpaper, Wi-Fi and a charging battery"> | <img src="docs/images/home-screen-188.png" width="300" alt="The iOS Home Screen with app icons and the Dock over the same wallpaper"> |

Both are screenshots taken from the running phone over USB. This is the phone itself, photographed during an [earlier start](docs/gallery.md#interactive-home-screen--run-109):

<img src="docs/photos/springboard-109.jpg" width="320" alt="The Pixel 4 XL displaying the iOS Home Screen with app icons, the Dock and yellow striped wallpaper">

## What works

- **iOS itself**, on all eight CPU cores, with 5 GiB of the phone's 6 GB of RAM and another 330 MB set aside for graphics. Apps and settings are kept between starts.
- **Graphics.** [Metal](docs/metal.md) on the Adreno 640 draws the iOS interface and Maps, [in tiles](docs/metal.md#drawing-in-tiles) inside the GPU's own fast memory.
- **Display.** 90 Hz while something moves and 60 Hz while nothing does. Brightness slider and Auto-Brightness.
- **Touch and buttons.** Multi-touch, side button and volume keys.
- **[Cameras](docs/camera-and-sound.md)** in iOS's own Camera app: wide and telephoto on the back, and the front camera. Autofocus, flash, and zoom from 1x to 10x that changes lenses by itself. Photos, Live Photos, Time-lapse and 1080p video.
- **[Sound](docs/camera-and-sound.md#speakers)** from both speakers.
- **Flashlight.**
- **[Wi-Fi](docs/network.md)**, 2.4 and 5 GHz. The phone rejoins its network by itself, and Safari loads pages.
- **[Bluetooth](docs/bluetooth.md)** finds nearby devices. Pairing and sound are not tested yet.
- **[GPS](docs/gps.md).** The phone's own receiver puts the blue dot in Maps, to about 10 m.
- **Sensors.** Rotation, motion, compass and heading, ambient light, proximity, step counting and Raise to Wake.
- **Heat.** Google's own [temperature limits](docs/cpu-thermal.md) for this phone's CPU, GPU and memory. Charging follows its battery limits.
- **[Speed](docs/smoothness.md).** Google's clock rules for CPU, GPU and memory, with its boost when an app opens. The chip's 3 MB system cache serves both the CPU and the GPU. [What a day of tuning brought](docs/gallery.md#a-day-of-making-it-smoother--runs-266-to-269).

Not working yet:

- **Microphones**, so videos are silent, and **face unlock**.
- **Everything that needs an Apple Account or FairPlay**: App Store, iMessage, FaceTime, iCloud.
- **Cellular** is left out on purpose. The modem runs in its low power mode, for Wi-Fi and GPS only.

## See and control the phone over USB

This is a development build, and it is made to be debugged. A Mac on the USB cable can read the live kernel log, take screenshots, tap, swipe, press buttons and restart the phone.

**The point of it is to close the loop for an AI coding agent.** The agent changes the kernel, builds it, starts it on the real phone, uses iOS with its own taps and swipes, looks at the screen, measures, and goes round again. It can do that for hours without anyone at the phone. Between the version of 2026-12-29 and the one of the next day lie 76 starts in 17 hours, and much of what the [gallery](docs/gallery.md#a-day-of-making-it-smoother--runs-266-to-269) shows for that day was found this way. Nothing about the idea is special to this phone. [How it works, with examples](docs/hands.md#an-ai-agent-at-the-other-end).

```sh
clang -O2 -framework IOKit -framework CoreFoundation -framework CoreGraphics -framework ImageIO \
    tools/phone_usb.c -o phone-usb
./phone-usb log                       # the kernel log
./phone-usb shot screen.png           # what the screen shows
./phone-usb tap 414 900               # in pixels of the screenshot
./phone-usb swipe 414 1780 414 700    # up from the bottom
./phone-usb restart                   # back to Android
```

A small sign at the top of the screen shows who touched it last: `USER` for a person, `RC` for the Mac. [All commands and settings](docs/hands.md). It is only in builds with `CORAL_USB=1`, because whoever holds the cable controls the phone.

| A person | The Mac |
| :---: | :---: |
| <img src="docs/images/sign-user.png" width="300" alt="The top of the iOS Home Screen with a small green sign above it: USER"> | <img src="docs/images/sign-rc.png" width="300" alt="The same place with an orange sign: RC"> |

## Build the board into HakiOS

Use a Mac with full Xcode, an iPhoneOS SDK and Homebrew. Keep downloaded sources, build products and private logs outside this checkout.

For an existing [writable APFS Data](docs/dsu.md#writable-apfs-data) installation, build the temporary package locally with `bash lab/phone-dsu.sh data-trace` after preparing the private inputs. Building leaves the phone untouched. Booting that profile writes to the DSU data allocation. The [volatile profile](docs/dsu.md#supervised-startup) keeps changes in RAM. The older smoke test below is optional.

```sh
brew install gawk llvm lld python@3.12 xz autoconf automake qemu dtc lz4 zstd openssl@3
bash lab/common.sh fetch
bash lab/common.sh check
bash lab/common.sh kernel
bash lab/common.sh smoke
```

The smoke test uses QEMU with a Cortex-A76 CPU, 6 GiB of guest RAM and the open HakiOS test root. Its PID 1 is a small test shell named `launchd`. No Apple userspace or phone connection is needed. See [status](STATUS.md) for evidence and limits.

## Credits

This project builds against [HakiOS common](https://github.com/oosexgang/hakios-xnu-kernel) and Apple's open-source XNU. Board work draws on [ios-coral](https://github.com/tutpyhoon/ios-coral/tree/coral-flame-port/coral), [ios-flame](https://github.com/NWylynko/ios-flame), [Flame diagnostics](https://github.com/dimasmds/ios-flame), [Mi 9 Cepheus](https://github.com/not-exyy/hackios-xnu-kernel-cepheus), [Project Relish](https://github.com/project-relish/ProjectRelish), [Guacamole](https://github.com/coreycusick/ios-guacamole), [iPadOS-nabu](https://github.com/hxfuxyy/iPadOS-nabu) (modem, Wi-Fi and Bluetooth drivers), [Sunfish](https://github.com/lopro104/hakios_device_google_sunfish) and [Linux on Coral](https://github.com/HemangKumawat/omarchy-mobile-coral).

Independent research project. Apple and Google do not sponsor it. Supply your own authorized software. Keep firmware, device dumps, personal logs, proprietary files and credentials out of Git.

## Display and memory diagnostic

[Build and test the standalone Pixel loader](docs/display.md). The test runs the same ARM64 code under QEMU with Coral and Flame device trees. Temporary device tests are supervised separately. No command in this guide unlocks or flashes a phone.

[Browse the boot photos](docs/gallery.md) · [Hardware log](docs/hardware.md) · [Storage tests](docs/storage.md) · [Memory map](docs/memory.md) · [Smoothness](docs/smoothness.md) · [Cameras and speakers](docs/camera-and-sound.md) · [Screen and touch over the cable](docs/hands.md) · [Wi-Fi and the network rules](docs/network.md) · [Bluetooth](docs/bluetooth.md) · [GPS](docs/gps.md) · [90 Hz target](docs/display.md#native-90-hz-target)
