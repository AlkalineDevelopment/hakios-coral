# What transfers to Coral

## Mi 9 startup on iOS 27.2.1

The [Mi 9 README](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/README.md) reports SpringBoard on build 24B156 with its system volume on UFS. The project also has a separate RAM recipe. Both use a prepared file layout.

| Path | What lives in RAM | Where later reads go |
| --- | --- | --- |
| [Mi 9 UFS boot](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/boot-ufs.py#L120-L132) | Loader, kernel and 4 MiB bootstrap | A system volume on a device-specific `darwin` partition |
| [Mi 9 RAM build](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L26-L40) | A prepared root and a system image of at most 3,392 MiB | Files in that prepared image |
| [Coral read-through QEMU](trace.md) | Small stage, index and one source page | All three containers on a read-only 15,466,496,000-byte host file |
| [Coral phone · Data profiles](dsu.md#writable-apfs-data) | Kernel, verification index, 4 MiB stage and System cache | Three containers in the 14.4 GiB UFS allocation and a separate 2 GiB DSU allocation for writable Data |
| [Coral phone · historical](relay.md) | The stage, index and selected compressed pages | Resident pages only. An absent page returns an I/O error |

The [resident disk slot](../loader/layout.h) limits the old relay to 1,792 MiB. That limit is distinct from the fastboot download limit and the capacity of internal storage. [Run 79](gallery.md#ios-volumes-on-ufs--run-79) mounted all three volumes directly. The Pixel keeps its original partition map and verifies each 64 KiB group before use. The Mi 9 uses a different layout and an optional mechanism for saving data.

The Mi 9 script checks for SpringBoard, Setup, PreBoard, fsck and both names in its launchd arrangement. Coral's [first process](../user/stage.c) switches roots and executes the system's original `/sbin/launchd` directly. The first run 64 candidate had all mapped blocks of the Setup executable but lacked the 14 blocks of PreBoard's executable. We added those and six other PreBoard blocks before any transfer to the phone.

The Mi 9 [graphics setting](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L153-L157) addresses an asynchronous QuartzCore failure after Setup opens. The Coral trial requests synchronous composition for backboardd alone. Run 63 did not establish that its bus error had the same cause. The Mi 9 [root preparation](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L129-L140) also checks for SpringBoard and backlight libraries. Its [userspace notes](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/userland/root26-darwin.sh#L303-L307) describe a display notification server and a timeout when it is absent. Coral has yet to establish whether the same wait occurs here.

### SpringBoard and display mode completion

In [run 93](hardware.md#the-last-two-bar-samples-and-return-to-android) the display went dark after the migration bar. SpringBoard had a new PID on the return screen. The original 24B156 launchd list includes both SpringBoard and backboardd. Both jobs have `RunAtLoad` and `KeepAlive` set, and backboardd advertises `com.apple.backlightd`. A declared service and a running process do not prove the display acknowledged a request.

The [Mi 9 implementation](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/components/brightness/inject_backlight.c#L1-L22) reports that a missing CoreBrightness display-mode completion can abort SpringBoard. Its [root builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/userland/root26-darwin.sh#L422-L427) supplies the completion in SpringBoard. This is separate from the [software brightness control](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/Documentation/backlight.md#L21-L31) that scales framebuffer pixels.

Coral's [board](../coral/board.dts) describes a software backlight. The [build configuration](../coral/ram.config) disables that backend. The only reference to `AppleARMBacklight` in the assembled kernel sources was a type check in IOPMrootDomain. No provider or equivalent completion bridge was found in the tested startup path. The 24B156 BacklightServicesHost framework contains the matching display request, completion and `CB_DM` watchdog messages. A missed completion is a plausible explanation for a SpringBoard exit. Run 93 did not record a readable exit reason for that process or establish why XNU returned.

In [run 94](hardware.md#springboard-watchdog-panic-on-the-pixel) the Pixel loaded the [Mi 9 completion path](dsu.md#display-completion-on-the-pixel) in SpringBoard. The [return trace](dsu.md#reading-a-return-after-the-bar) showed three installations and zero recorded requests or callbacks. Both recorded SpringBoard exits carried watchdog namespace 20. Neither carried BacklightServices namespace 32. The final panic named SpringBoard as the overdue service. This run leaves the cause of the missed check-in open and provides no evidence of a pending display-mode callback.

### Data migration on first start

The [Mi 9 root builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/userland/root26-darwin.sh#L319-L335) describes a progress bar while iOS migrates an older data volume. Its [preference locations](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/userland/userland/build.sh#L574-L593) include the root and mobile accounts, a second preference domain and two forms of the current-host path. The Coral A76 guest that displayed the startup bar logged a running `com.apple.datamigrator` before its first presentation. That timing alone does not establish what was holding the display.

Through run 101 Coral mounted a new RAM file system at `/private/var` for each trial. [Runs 102 onward](dsu.md#writable-apfs-data) use a separate writable APFS volume on the phone. The older relay and read-through profiles seeded `LastSystemVersion` for a blank volume. The UFS path in runs 80–83 started without a prior version. [Run 82](hardware.md#2026-12-28--run-82--pixel-thermal-inputs-and-setup-preferences) added an optional mobile Setup preference. A successful write and readback do not establish that Setup finished or that migration is complete.

[Runs 103 and 104](gallery.md#springboard-on-reused-data--runs-103-and-104) used identical boot bytes. The later boot returned a SpringBoard watchdog panic in 4 min 28 s without a recorded migration wrapper exit. [Run 105](boot-performance.md#springboard-before-the-first-frame) observed an existing LaunchServices database opening before any save and a nonempty mobile migration preference. This gives the Pixel a repeatable startup test without supplying a synthetic result.

In the local 24B156 restore, the normal migration decision checks the current and previous builds and a pending file at `/private/var/datamigrator/migrate`. The shipped empty template has no pending file. A matching build can therefore skip the migration window. A separate status query reads the previous result. [Run 90](hardware.md#2026-12-28--run-90--arm-verification-and-platform-uuid) supplied only the version. [Run 91](hardware.md#2026-12-28--run-91--mi-9-migration-record) also supplied the synthetic success result, following the Mi 9 recipe.

The 24B156 manifest lists Data Migrator as a system XPC service running under the mobile account. [Apple's XPC overview](https://developer.apple.com/library/archive/documentation/MacOSX/Conceptual/BPSystemStartup/Chapters/CreatingXPCServices.html) describes how launchd can terminate an idle service with SIGKILL. An exit count alone cannot distinguish normal service retirement from a failed startup.

The [Mi 9 template builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/tools/mkvarskel.py) also restores directory ownership and permissions. Run 68 supplied the version on a minimal directory tree. The [new Coral template](relay.md#fresh-data-volume-template) reads the metadata of 117 directories and ten regular files from the Pixel lab's copy of the iOS restore. In particular, both `buddy` and `datamigrator` belong to UID and GID 501.

A second pass through the [Mi 9 data-volume code](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/tools/mkvarskel.py#L23-L39) found an extra step after loading the restore metadata. It adds empty directories for services that need them on first boot. The Coral restore lacked 11 of those directories. [Run 75 prepares them in RAM](relay.md#fresh-data-volume-template) and covers the [Mi 9 startup jobs](relay.md#checking-the-mi-9-service-list) in the read-only disk. Neither check establishes that the services finished starting.

### Changes relevant to the Pixel

We compared all 1,699 tracked files in [Cepheus 3a3c33d](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/README.md) with the run 81 kernel tree prepared from [HakiOS af2c289](https://github.com/oosexgang/hakios-xnu-kernel/tree/af2c28996adea7dabcc63fe323a8170e1e8b9dd3). At matching paths 846 blobs agreed with our prepared tree and 513 more agreed with the older common base. Of the 340 remaining files, 188 were under `devices/cepheus`. These are file comparisons. The scan cannot establish what was in a private prepared root.

| Area | Pixel decision |
| --- | --- |
| Early boot | Keep performance core 7, timer interrupt 19, CPU enumeration, synchronous backboardd composition and the [verified job list](dsu.md#job-list-verification). |
| Temporary file system | Adapt the [ramfs attribute reader](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/fs/ramfs/ramfs.c#L2611-L2696) to allocate outside the lock and recheck length. Both reads and lists have [bounded retries](../patches/0027-ramfs-xattrs.patch). |
| DriverKit | [Return a disabled error](../patches/0028-no-driverkit-endpoint.patch) for the missing user driver endpoint. This does not supply a working DriverKit server. |
| System apps | [Preserve access](../user/pixel_startup.h) to 50 staged bundles when the new data volume covers their original paths. Check each manifest after switching root. |
| Thermal management | The [Mi 9 board sampler](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/drivers/board/thermal.c) reads SoC temperatures. We found no substitute readings for absent iPhone sensors in the published demo. Coral uses its own live measurements and [supervised board profile](dsu.md#pixel-temperature-inputs). |
| User interaction | The opt-in Setup preference is independent of input. Use the Pixel's digitizer. No boot-time gesture is scheduled. |
| Device-specific code | The Mi 9 panel, touch wiring, GPU power sequencing, firmware, backlight, audio, modem and storage write paths require separate board evidence. They are excluded from this UFS startup trial. |

### Service supervision

The Mi 9 [RAM script defaults to interactive mode](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L9-L12). Its [optional UI demo](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L103-L124) preconfigures Setup, schedules a gesture and disables watchdogd. The [boot arguments](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L153-L158) make the same distinction. A visible screen in that demo cannot establish successful thermal check-ins.

The [Coral watchdog](relay.md#reading-the-thermal-report) remains active. In a full-disk Cortex-A76 guest, thermalmonitord queried six providers that were absent from the I/O Registry. They were `AppleCLPC`, `ApplePMGR`, `AppleSMC`, `ApplePPM`, `AppleARMBacklight` and `IOPMPowerSource`. Some queries may have fallback paths. A failed lookup alone cannot identify the cause of a service timeout.

### Assembled kernels and the watchdog

Coral and Cepheus use the Snapdragon 855. The [Mi 9 hardware notes](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/guide/English/status.md) describe separate builds. They report a Home Screen and a 1080 × 2340 Adreno composition path. Coral uses its 1440 × 3040 panel and CPU composition. Those results do not specify a matching launch profile or a time to an interactive frame.

We compared the run 105 assembled kernel against two source paths at [Cepheus 8205f62](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/tree/8205f6261fcad999bb2dd76b24e578662f9b92ca). Counts compare file contents at shared paths under XNU 12377.121.6. They exclude the hardware kit, firmware and private image.

| Peer source | Shared paths | Byte-identical | Different |
| --- | ---: | ---: | ---: |
| Common Mi 9 kernel | 6,319 | 6,252 | 67 |
| [Darwin integration](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/devices/cepheus/nabu/darwin-kernel-integration.patch) on [1aa639d](https://github.com/oosexgang/hakios-xnu-kernel/tree/1aa639d878bf7fb70117e820101906b38b6b9103) with the general board overlays before camera work | 6,327 | 6,115 | 212 |

The common comparison matched 287 of 292 shared kernel files under `osfmk/kern`, 113 of 120 under `osfmk/arm64`, 38 of 40 under `osfmk/ipc`, 115 of 116 under `osfmk/vm` and all 35 under `bsd/vfs`. In particular, the core scheduler, thread state reader and synchronous exception handler matched. The scheduler's optional extra spill rule is inactive on Coral's performance-core boot. Both timer paths select interrupt 19. The CPU-kind allocation in `recount_startup` computes the same count for the physical topology. Neither comparison found a different algorithm for charging user and kernel time. File matches alone cannot establish runtime speed.

The Mi 9 [UI demo](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/devices/cepheus/build-ram.sh#L116-L123) disables the launchd job and [omits the software timer](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/devices/cepheus/build-ram.sh#L155-L159). Its normal interactive recipe keeps supervision. The separate [resident builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/devices/cepheus/nabu/resident.py#L60-L68) removes the explicit zero from the input arguments. Its [watchdog driver](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/devices/cepheus/nabu/darwin-kernel-integration.patch#L12966-L12971) requires an explicit one. The [Coral comparison](dsu.md#temporary-watchdog-comparison) follows the paired UI demo changes without the demo gesture.

## Starting on a performance CPU

The [Mi 9 port](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/tree/3a3c33d22a643915d79405bdcf04f4825266c57d) targets the same Snapdragon 855. The following observations come from source inspection.

| Reference | Evidence | Implication for Pixel 4 XL |
| --- | --- | --- |
| [Mi 9 chip map](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/soc.dtsi#L64-L74) | Eight CPUs, physical index in Aff1, slow-core bitmask 0x0f | Physical 0–3 form the E group and 4–7 the P group |
| [Loader CPU nodes](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/boot/src/run.c#L587-L643) and [kernel configuration](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/include/pexpert/BCM2837.h#L10-L21) | E and P group tags based on physical identity, AMP enabled | Preserve two types in XNU even when reordering the logical CPUs |
| [RAM demo](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L155-L162) | Requests eight CPUs, omits a boot CPU override | This script alone does not show how many CPUs scheduled user work |
| [Storage launcher](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/boot-ufs.py#L35) | Requires `bootcpu=7` in its kit | Demonstrates a performance-first policy in a separate boot path |
| [Resident loader](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/boot/src/othercore.c#L4-L14) | UEFI stays resident on the original CPU while a different CPU runs XNU | With eight physical CPUs, holding one back leaves at most seven for XNU |
| [Pixel 4a script](https://github.com/lopro104/hakios_device_google_sunfish/blob/6a6de55a0e0fc3019e83b21c87d38a55244b88a6/ios27/boot.sh#L31) and [chip map](https://github.com/lopro104/hakios_device_google_sunfish/blob/6a6de55a0e0fc3019e83b21c87d38a55244b88a6/sunfish/soc.dtsi#L84) | Also selects CPU 7, with six small cores | A different chip. The boot policy is relevant, the core masks differ |

The Mi 9 fork and its [original common base](https://github.com/oosexgang/hakios-xnu-kernel/tree/e72c3edd61e1fde30a1588fabdfb6c00b97b861e) share the same AMP configuration header. The Mi 9 changes to the Mach patch do not change the Edge migration table. No claim is made about the donor's measured load distribution. Our [dispatch test](smp.md#worker-dispatch) checks work placement separately from CPU registration.

## Clocks and startup timing

The [Mi 9 RAM recipe](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/build-ram.sh#L155) sets `cpufreq=0`. Its [clock driver](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/drivers/board/cpufreq.c#L773-L786) leaves the inherited requests alone. The [UFS launcher](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/devices/cepheus/boot-ufs.py#L34-L36) reads a separate kit's boot arguments. Its return timer cannot establish a time to the lock screen.

[HakiOS Redwood](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/device/xiaomi/redwood/product.json#L22-L33) requests higher clocks and active thermal control. [Coral](dsu.md#performance-profile) uses the same thermal arithmetic with the [Pixel OSM layout](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/clk/qcom/clk-cpu-osm.c#589), its own frequency tables and separate die and cell limits. The [before and after photographs](gallery.md#faster-startup-on-ufs--runs-86-and-87) compare the same physical phone and iOS build.

### What the clocks measure

| Port | Published time | What happened |
| --- | --- | --- |
| [Scion Galaxy S9, Exynos 9810](https://github.com/Scion-Project/scion-kernel/blob/00d42ed413d2683aa591f801abf581af106f48d6/docs/ios27/INSTALL-S9.md#L275-L282) | About two minutes on a fresh root, 20–40 seconds on later starts | First picture. Its [build process](https://github.com/Scion-Project/scion-kernel/blob/00d42ed413d2683aa591f801abf581af106f48d6/docs/ios27/UPDATING-IOS.md#L64-L67) checks a prepared data version. |
| [Pixel 4a](https://github.com/lopro104/hakios_device_google_sunfish/blob/6a6de55a0e0fc3019e83b21c87d38a55244b88a6/ios27/BUILDING.md#L155-L161) | About 90 seconds, with a slower first boot | Lock screen. This port [keeps its data volume](https://github.com/lopro104/hakios_kernel_google_sunfish/blob/0e73d7357bdd64425047edfca075fca7ec0e24f3/README.md#L17-L29) on storage between boots. |
| [Redwood](https://github.com/oosexgang/hakios-xnu-kernel/commit/3c32b48c29574100f55ef6db8ebbf87a0bcd5144) | About 210 seconds fresh and 60 restored | Period of busy cores. The [Home screen example](https://github.com/oosexgang/hakios-xnu-kernel/commit/1acf46b05e4f4d93b8d1fd0bb434e7f38931465a) includes a scheduled gesture. |
| [Pixel 4 XL, run 89](hardware.md#2026-12-28--run-89--fresh-ufs-startup-with-clock-control) | About 186 seconds from the startup clock | First visible bar. The 24B156 system image stays on UFS. Every boot starts with new writable data in memory. |

The S9 instructions now cover the same 24B156 restore as Coral. An exact comparison needs the same start and finish events and the same initial state. Coral reached the first bar on fresh data. Setting a version string on an empty volume in run 88 did not replicate an initialized volume. The screen alone cannot identify which later operation is slow.

### Host-specific preferences

Two older ports report a similar long wait. [Sweet on iOS 16.7](https://github.com/dipa-studio/ios-sweet/blob/45263bee51df4a0f55cdf9c649af886399488ddb/NOTES.md#L75-L83) recorded about an hour of progress. [Trogdor on iPadOS](https://github.com/chiba233/Trogdor-ipadOS/blob/dc4041a8c0d3f411eb39ae9a38971764322c4bbd/docs/hardware-tests.md#L1204-L1215) continued presenting frames for 3,372 seconds while a migration wrapper remained alive. Both tested the version stored for the mobile account. These reports suggest what to measure on 24B156. They cannot identify a blocked process on Coral.

The [Mi 9 loader](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/arch/arm64/boot/src/run.c#L454-L466) supplies the two `/chosen` fields that XNU uses to generate a platform UUID. Coral omitted both through run 89. In the pinned XNU tree, `IOPlatformExpertDevice::generatePlatformUUID` requires both fields on Arm. `IOBSDGetPlatformUUID` waits for the published resource, with no deadline when the caller passes a zero timeout. The [direct probe](dsu.md#platform-uuid) uses a bounded wait. No device-specific identifier is recorded here.

### Where the I/O cost is

The [Mi 9](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/drivers/board/ufshc.c#L885-L932) and [Pixel 4a](https://github.com/lopro104/hakios_kernel_google_sunfish/blob/0e73d7357bdd64425047edfca075fca7ec0e24f3/drivers/board/ufshc.c#L885-L932) drivers overlap UFS transfers. [Coral](dsu.md#queued-ufs-reads) already tests up to 31 slots, then batches actual demand. Run 89 selected depth 31 and reached ten reads together during startup by 169 seconds. The hardware wait accounted for 16% of the time inside the disk lock. Digest verification accounted for 68%. This led to a [separate Arm provider check](dsu.md#checking-ufs-data-on-arm). The startup clock, service PIDs, UFS timings and later screen changes are distinct measurements.
