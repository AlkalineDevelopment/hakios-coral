# First display test

This is a standalone ARM64 program. Its only intended external effects are drawing into one reserved boot splash buffer and requesting a warm restart through PSCI. It has no XNU, Android kernel, Apple files, UFS operations, partition commands, drivers or updater. Keep the handset out of these build steps.

## Reproduce on an Apple Silicon Mac

Use Homebrew LLVM and LLD, Python 3.12, Git, device-tree-compiler (dtc), LZ4 and QEMU. Install ffmpeg for the optional capture. By default the lab is in `~/Developer/coral-lab`. Set `CORAL_LAB` to an absolute location outside Git to move it.

```sh
export PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
python3 tools/inputs.py
python3 tests/test_map.py -v
bash lab/arm64.sh
python3 tools/bootimg.py
python3 tools/bootimg.py --check
python3 tools/handoff.py --image "${CORAL_LAB:-$HOME/Developer/coral-lab}/artifacts/probe/Image.audited"
```

The input tool checks the hashes of Google's public SM8150 trees, overlay table, mkbootimg and avbtool. It also verifies the libfdt revision and a clean source directory. Repeat the first command with `--offline` to reuse a verified download. Build and test outputs stay local. The v2 Android image contains two unmodified base trees, an LZ4 frame, an empty newc archive and explicitly unsigned integrity metadata. It requires an owner-unlocked bootloader. No firmware file or system image is needed to build it.

## What the simulator checks

QEMU loads the **unpacked bytes recovered from our image** and passes a tree in x0. Its two Linux RAM banks are a test fixture based on [another handset's measurements](https://github.com/tutpyhoon/ios-coral/blob/eec0042fb8710f97a2c8f0ba0f5abd82494e0986/coral/hardware_observations.json). Only QEMU receives the fixture. Google's raw tree lacks the live RAM map and fails inspection by itself.

The test checks the first and last pixels, the surrounding guard pages and a sentinel at the start of the proposed kernel window. It repeats the run with a Pixel 4 overlay and requires a parked CPU and an untouched viewport. The screenshot below is guest memory captured by QEMU. The emulator's timer reports 625 in units of 100 kHz. SM8150 should report 192.

<img src="images/marker.png" width="320" alt="QEMU framebuffer with the Coral FDT checked screen, two RAM banks, 26 fixed ranges, eight pools and zero reserve entries">

## Hardware review

The program expects EL1, translation and the data cache off, a bounded ARM64 image below the FDT at `0x84500000`, and the production Coral overlay. It checks the GIC, timer, PSCI, panel, memory cells, banks, splash and dump alias, fixed reservations, allocation pools, reserve table and external ramdisk. A mismatch can leave the CPU parked with the previous bootloader screen still visible. A green map result only says that the described ranges leave the proposed 1 GiB window free. The display probe never reads or writes that window.

The splash begins at `0x9c400000`. Contiguous 1440 × 3040 × 4 drawing uses 17,510,400 bytes of its 36 MiB reservation. Side rails and horizontal bars help detect an incorrect 5,760-byte test pitch. A correctly aligned photograph is useful evidence. A DPU register measurement would establish the real pitch. A black screen cannot locate the failing stage.

Before any supervised test, independently verify the target product, stock build, slot, lock state and a matching [recovery archive](https://developers.google.com/android/images#coral). An [unlock](https://source.android.com/docs/core/architecture/bootloader/locking_unlocking) erases local data. This project provides no automated device boot or flash command. Record the image hash, the full screen and whether stock Android returns. The reset request is made 45 seconds after drawing. If hung, see [Google's forced restart instructions](https://support.google.com/pixelphone/answer/6377386). Do not infer that an accepted download ran.

## Native 90 Hz target

Android on this Pixel enumerated 1440 × 3040 at both 60 and 90 Hz. The stock Coral overlay agrees. Under the S6E3HC2 command-mode panel, timing 0 is 60 Hz and timing 1 is 90 Hz. Both specify Display Stream Compression with 720 × 40 slices, one slice per packet, 8 bits per component and 8 compressed bits per pixel. Primary TE is wired to GPIO 8. The auxiliary display's line is different.

The current XNU path inherits a bootloader-configured scanout. A working 90 Hz path will need three independent observations.

1. Confirm the selected panel and display-engine timing. Preserve 60 Hz as a fallback.
2. Measure the panel's TE signal over time. A nominal period is about 16.67 ms at 60 Hz or 11.11 ms at 90 Hz. Account for missed pulses separately.
3. Measure completed, distinct presentations at that cadence with damage tracking and synchronized buffer ownership. Count missed deadlines and check for tearing. A mode table, a CPU loop or a single camera photo cannot prove presentation cadence.

## Read-only TE measurement

```sh
bash lab/linux.sh qemu
bash lab/arm64.sh panel
python3 tools/bootimg.py --kind panel
python3 tools/bootimg.py --kind panel --check
bash lab/board-vm.sh panel
```

The [SM8150 pin controller](https://android.googlesource.com/kernel/msm/+/refs/heads/android-msm-coral-4.14-android13/drivers/pinctrl/qcom/pinctrl-sm8150.c) places GPIO 8 on the north tile, function 1 for MDP vsync. After cross-checking the active primary display, panel, mode table, phandles and mux, the [probe](../loader/panel.c) reads only configuration and input level. It never writes the pin or talks to the panel. Any MMIO abort after the board check requests a reset.

The 19.2 MHz architectural counter timestamps 49 rising edges within 1.25 s. A classification requires 46 of 48 periods within about 5% of the target. The [fixture](../tests/panel.inc) aborts on output writes and unexpected reads. QEMU tested wrong board, mode, GPIO and compression, two invalid pin states, constant levels, 75 Hz, dropped pulses, 60 Hz and 90 Hz. The 90 Hz case here is synthetic.

[Run 27](gallery.md#display-timing--run-27) found all 48 intervals between 16,684 and 16,689 µs on the Pixel. This establishes the inherited 60 Hz cadence. The iOS builds send the 90 Hz command at the first frame, and the panel follows. [Between 60 and 90 Hz](../drivers/coral_rate.h), a touch or a moving picture asks for 90 and two quiet seconds allow 60. A dim panel stays at 90, after the factory image's own limit, because the change is visible there.
