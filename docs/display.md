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

<img src="marker.png" width="320" alt="QEMU framebuffer with the Coral FDT checked screen, two RAM banks, 26 fixed ranges, eight pools and zero reserve entries">

## Hardware review

The program expects EL1, translation and the data cache off, a bounded ARM64 image below the FDT at `0x84500000`, and the production Coral overlay. It checks the GIC, timer, PSCI, panel, memory cells, banks, splash and dump alias, fixed reservations, allocation pools, reserve table and external ramdisk. A mismatch can leave the CPU parked with the previous bootloader screen still visible. A green map result only says that the described ranges leave the proposed 1 GiB window free. The display probe never reads or writes that window.

The splash begins at `0x9c400000`. Contiguous 1440 × 3040 × 4 drawing uses 17,510,400 bytes of its 36 MiB reservation. Side rails and horizontal bars help detect an incorrect 5,760-byte test pitch. A correctly aligned photograph is useful evidence. A DPU register measurement would establish the real pitch. A black screen cannot locate the failing stage.

Before any supervised test, independently verify the target product, stock build, slot, lock state and a matching [recovery archive](https://developers.google.com/android/images#coral). An [unlock](https://source.android.com/docs/core/architecture/bootloader/locking_unlocking) erases local data. This project provides no automated device boot or flash command. Record the image hash, the full screen and whether stock Android returns. The reset request is made 45 seconds after drawing. If hung, see [Google's forced restart instructions](https://support.google.com/pixelphone/answer/6377386). Do not infer that an accepted download ran.
