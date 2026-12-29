# What starts on the Pixel

**Interactive SpringBoard.** [Run 109](gallery.md#interactive-home-screen--run-109) booted iOS 27.2.1 on the Pixel 4 XL using the UFS system image and existing writable Data. A swipe opened the Home Screen. The GPU stopped during startup, so software rendering handled the interface.

**Direct UFS boot.** In [run 79](gallery.md#ios-volumes-on-ufs--run-79), the Pixel booted XNU and the 4 MiB first stage through fastboot. The [read-only disk](dsu.md) supplied the full iOS 27.2.1 System, OS Cryptex and App Cryptex from internal storage. The test process changed the root to System, verified the mounts and checked 15 files before requesting a restart. Android owns the backing allocation. The iOS test has no write path to it.

**Native Coral boot.** Google's bootloader starts the Coral loader from RAM. XNU starts our own small process on a 4 MiB APFS volume. In [run 30 with 27.2](gallery.md#ios-272-volume-reads--run-30) and [run 31 with 27.2.1](gallery.md#ios-2721-volume-reads--run-31), that process mounted the original iPhone System volume, changed the root to it, mounted both Cryptexes and read 15 files successfully. The original system blocks are in RAM. The test ends with a timed reset. In [run 36](gallery.md#running-apples-vm_stat--run-36), the first process also ran Apple’s `vm_stat` as a child. These runs end before Apple's iOS launchd starts.

**Resident RAM disk.** A [temporary Linux loader](relay.md) places the RAM disk directly in memory before it starts XNU. [Run 48](gallery.md#ram-disk-above-the-bootloader-limit--run-48) used a 347 MiB disk on both the phone and the A76 model. The [timed startup trial](relay.md#timed-launchd-trial) replaces the test program with Apple's launchd and moves the restart timer into the kernel. On the Pixel, [run 50](hardware.md#2026-12-27--run-50--apple-launchd-on-the-pixel) confirmed the Darwin Bootstrapper banner on a 1.56 GiB disk. In [run 59](gallery.md#ios-startup-bar--run-59), the Pixel displayed the iOS startup bar after the first IOSurface replaced the diagnostic console.

**Cortex-A76 VM.** Apple's `/sbin/launchd` reported early boot complete with the full iOS 27.2.1 (24B156) disk. The serial log recorded a SpringBoard process. After `backboardd` submitted its first BGRA surface, the QEMU framebuffer showed the Apple logo. We have yet to verify a home screen or input.

The two launchd profiles mount a writable RAM overlay on `/usr/lib` to expose the original libobjc and libffi trampoline libraries on the OS Cryptex. Services can traverse the mount directories. The RAM-backed `/var` starts with an empty persona dictionary. Both leave the original APFS containers read-only.

**Earlier startup experiment.** The initial Mac QEMU runs used an emulated CPU with pointer authentication. Both iOS 27.2 and 27.2.1 reached the Darwin Bootstrapper banner and stopped when `launchd_cache_loader` exited with `Unable to find AMFI`.

![QEMU displaying Apple launchd boot tasks and an AMFI lookup error](launchd-24B119-qemu.png)

[Fresh upstream builds on the Mac](qemu-reference.md) repeated the startup test with 10 GiB assigned to QEMU, the standard virtual input devices and no Pixel kernel changes. All six stopped at the same lookup. The [comparison](qemu-reference.md#what-matches-upstream) explains how the full-disk tests differ from the prepared RAM image upstream describes.

## What the numbers mean

| iPhone 11 input | Blocks on full disk | Blocks used for the read test | File bytes compared |
| --- | ---: | ---: | ---: |
| iOS 27.2, 24B119 | 3,774,464 | 1,553 | 9,160,102 |
| iOS 27.2.1, 24B156 | 3,776,000 | 1,558 | 9,160,110 |

* The full disk contains System, SystemOS and AppOS in that order. Each is an unmodified APFS container produced by macOS Disk Utility. The VM attaches the disk read-only. Only the temporary RAM filesystem supplies writable `/private/var`.
* [Disk tracing](../tools/ios_sparse.py) collects 4 KiB blocks from the **file read test**. The phone image contains a table and these blocks at their original logical addresses. Every included block is compared with the complete disk during assembly. A missing block returns an I/O error. The table cannot supply a complete iOS installation.
* [The open process](../user/volumes.c) checks three read-only APFS mount flags and compares full sizes and CRC32 values with those read from the Mac mounts. The files include SystemVersion, launchd, dyld, the cache loader, amfid, two job lists with their signatures, SpringBoard, backboardd, Settings, the main dyld cache file and an App Cryptex program. See the [full inventory](../tools/ios_checks.py). The other dyld cache parts are outside the scope of this test. CRC32 checks transfer correctness only. The Data profiles for the Pixel can [rewrite cache code in memory](dsu.md#shared-cache-without-pointer-authentication). They compare the main cache file with a second CRC computed for that view.
* A CPU mask of 255 means eight logical CPUs reported their own `ID_AA64ISAR1_EL1`. The two PAC rows show masks for the APA/API and GPA/GPI fields. All eight readings on the Pixel were zero for both. Stock Android also reported neither `paca` nor `pacg` in its CPU feature lists.
* Apple's [arm64e documentation](https://developer.apple.com/documentation/security/preparing-your-app-to-work-with-pointer-authentication) explains the use of authenticated pointers. On both releases, `lipo -archs` identified only arm64e in launchd, dyld, launchd_cache_loader, cc_fips_test, amfid, SpringBoard, backboardd and Settings. The read-only inventory test stops before executing them.

## Startup verification

The stock job list describes 732 launch daemons, including the MobileFileIntegrity job. The Mac's `codesign --verify --strict` check succeeded on launchd, dyld, launchd_cache_loader, cc_fips_test and amfid, plus the two original startup lists with their paired detached signatures. The launchd list and its signature differ across releases. The launchd, cache loader and amfid executables match across releases. Verify each release independently.

The Mac checks establish internal consistency of the selected inputs. They do not reproduce iOS platform trust. The port's boot log calls its kernel AMFI policy a stand-in. The original tests ended at a lookup failure with no observed signature rejection. The presence of the executable `amfid` on disk alone does not establish a working kernel service. The startup list determines which jobs to run. It cannot supply missing kernel functionality. See Apple's [code signing overview](https://support.apple.com/guide/security/app-code-signing-process-sec7c917bf14/web).

## Checking the boot profile

The [Coral defconfig](../coral/system_defconfig) uses the upstream HakiOS format. The [profile resolver](../tools/coral_profile.py) checks the Pixel 4 XL SoC, CPU topology and SMC conduit with the upstream board reader. It rejects repeated, unknown or mismatched options.

* On the Pixel and its serial fixture, [XNU reports](../drivers/coral_cpu.h) which settings it actually received. A mask of 63 means all six conditions below held. The open first process independently checks the board, active CPUs, visible boot arguments, mount flags and selected files.
* The full-disk VM uses its own virtual board, interrupt controller and virtio disk. It gets the common RAM-root selection through HakiOS's defconfig reader. The VM launcher chooses four or eight CPUs. The host verifies the selected programs and lists, then the guest checks its own profile and 15 file transfers before requesting Apple's launchd.
* The VM reached the same AMFI error with four and eight CPUs on both 24B119 and 24B156. The subsequent profile includes `launchd_unsecure_cache=1`. The newer Cortex-A76 VM runs use the kernel's software instruction emulation and skip the unsupported DriverKit daemon. On 24B156, launchd received its cache and reported early boot complete. This experiment does not establish an Apple chain of trust or a usable UI.

| Bit value | Condition checked by XNU |
| ---: | --- |
| 1 | Eight CPUs requested |
| 2 | Physical CPU 7 selected for handoff |
| 4 | Screen console requested |
| 8 | RAM root selected |
| 16 | Sparse table starts at 4 MiB |
| 32 | Built without UFS, virtio block, IOKit media and the APFS checker |

<img src="system-profile-qemu.png" height="440" alt="QEMU simulation showing kernel mask 63, three volumes and 15 matches">

This is a QEMU framebuffer. The [hardware record](hardware.md) distinguishes the USB timing measurements from the earlier camera observations.

## Reproduce on the Mac

Use the [direct boot dependencies](direct.md) and a local HakiOS checkout at the [pinned revision](../lab/sources.env). The preparation script requires macOS with `diskutil image` support for the given images. The host tested here runs macOS 27.2. Use Python 3.12. Store a matching, authorized iPhone12,1 restore outside this repository. Allow roughly 50 GiB of temporary free space per release in addition to the archive. Keep the resulting images, logs, compiled payloads and camera originals private.

```sh
export PATH="$(brew --prefix python@3.12)/libexec/bin:$PATH"
export CORAL_LAB="$HOME/Developer/coral-lab"
build=24B156
# $CORAL_LAB/private/apple/24B119/iPhone12,1_27.2_24B119_Restore.ipsw
# $CORAL_LAB/private/apple/24B156/iPhone12,1_27.2.1_24B156_Restore.ipsw
bash lab/common.sh fetch
bash lab/common.sh kernel
python3 tools/ios_inputs.py "$build"
bash lab/ios-vm.sh trace "$build" 8
```

Preparation checks the pinned SHA-256, model and manifest. It uses read-only mounts under `private/apple/$build/mounted`, leaves them available for the checks, and saves its input receipt under that build. The trace command reads the selected files through XNU and builds the small private RAM image. The earlier 24B119 files stay in a separate directory. The larger VM boot is an independent experiment.

```sh
bash lab/ios-vm.sh boot "$build" 8
```

Boot mode uses Cortex-A76, with up to 2,400 seconds for software instruction emulation. It stops after eight swaps or an error. The wrapper checks the serial log for launchd, cache delivery, early boot completion, backboardd and an actual BGRA swap. Inspect `launchd-8.png` to identify what was drawn. Exit 3 reports the earlier AMFI stop. These VMs have no USB or network adapter.

### Run the phone profile in two emulators

Complete the Docker and QEMU setup in [direct boot](direct.md#verify-the-hardware-image-in-a-local-linux-vm) first. The following commands use the selected build's trace output and replace only the lab's generated artifacts. They issue no phone commands.

```sh
cp "$CORAL_LAB/private/apple/$build/test/coral-system.img" "$CORAL_LAB/artifacts/coral-system.img"
bash lab/ramkernel.sh system
bash lab/arm64.sh vsystem
python3 tools/boot_xnu.py --system --cpus 8
bash lab/arm64.sh system
python3 tools/bootimg.py --kind system
bash lab/verify.sh system
bash lab/phone-vm.sh system
python3 tests/volume_error_vm.py
```

The default success display lasts 45 seconds. For the shorter measurement, run `export CORAL_HOLD=25` before the trace and keep it set through the phone simulation. The negative test omits the mapping for block zero in a temporary copy of the virtual RAM disk. It requires an I/O error, no success marker and a reset after six seconds.

The serial fixture checks the guest report. The second emulator checks the actual ARM64 Image recovered from the Android container, exercises reservation conflicts, compares its full displayed frame and tests the reset. Each boot image includes a fresh random seed, so its digest changes on rebuild. The [hardware record](hardware.md) gives the exact inputs tested on the Pixel.

### Run the arm64e child test

With the same prepared disk and pinned tools, use a separate trace for the extra executable and its shared libraries. The `vmstat` mode checks the Mac signature and architecture, traces read requests on a Cortex-A76 guest, and packages the original APFS blocks with a timed PID 1. The commands below replace generated artifacts under the lab only.

```sh
build=24B156
bash lab/ios-vm.sh vmstat "$build" 8
cp "$CORAL_LAB/private/apple/$build/test/coral-vmstat.img" "$CORAL_LAB/artifacts/coral-system.img"
bash lab/ramkernel.sh system
bash lab/arm64.sh vsystem
python3 tools/boot_xnu.py --system --cpus 8 --vmstat
bash lab/arm64.sh system
python3 tools/bootimg.py --kind system
bash lab/verify.sh system
bash lab/phone-vm.sh system --vmstat
python3 tests/volume_error_vm.py
```

The [packer](../tools/pack_ramdisk.py) stores one flag per 4 KiB page of the assembled md0 and includes all nonzero pages in order. The loader validates the map before writing RAM. The host payload test compares the reconstructed disk against the entire original file. An untraced APFS block still returns an I/O error. This distinction matters because the omitted zero-filled pages include unused portions of the block table.

The [parent](../user/vmstat.c) checks for the utility’s 16 KiB page heading and the free, active and wired field names on a pipe, then requires a clean wait status. It reports a failure if the child times out. The result panel is drawn by the port. See the [run 36 log](hardware.md#2026-12-27--run-36--apple-vm_stat-on-the-pixel) for the statistics-count warning and the limits of this measurement.
