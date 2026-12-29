# iOS system image on Pixel 4 XL UFS

[Run 79](gallery.md#ios-volumes-on-ufs--run-79) mounted the full System, OS Cryptex and App Cryptex on the physical Pixel 4 XL. XNU reads the image in place. The small boot package carries the kernel, its verification index and a 4 MiB first stage. No Linux relay, packed selection of system blocks or emulator is involved.

## What Android manages

This experiment uses [Android Dynamic System Updates](https://source.android.com/docs/core/ota/dynamic-system-updates) for **storage only**. Android supports DSU for Android system images. Using that allocation for APFS follows the [HakiOS approach](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/arch/arm64/boot/src/dsu_place.c) and is experimental. The stock bootloader has no APFS boot target.

* On the unlocked 128 GB lab phone running TP1A.221005.002.B2, the existing `userdata` partition contains an Android-managed `system_gsi` allocation of 15,466,496,000 bytes. The installer also created 2 GiB of DSU user space. Only the [Data profiles](#writable-apfs-data) use that second allocation.
* The lab started with no DSU installation. The [Android 13 installer](https://android.googlesource.com/platform/frameworks/base/+/refs/tags/android-13.0.0_r31/packages/DynamicSystemInstallationService/) received a privately generated gzip file through its verification activity. The source digest matched the local 24B156 receipt and the upload digest matched on Android. The requested system size was the exact uncompressed length. Automatic activation was off.
* Android reported an invalid AVB footer because this disk contains APFS. The stock installer on this development phone completed staging. No operating system validation setting was changed. Devices that reject the file are unsupported.
* Before and after the temporary XNU boot, `adb -d shell gsi_tool status` reported **installed** and **disabled**. Keep it disabled. Do not choose **Restart** in the DSU notification. That asks Android to start the image as Android. **Discard** removes the backing allocation. The temporary 9.83 GiB transfer copy was removed after verifying the first mount and normal Android return.

The phone booted Android normally on slot A. No slot change was requested. A new Android installation, factory reset or DSU removal can invalidate the allocation. Never cache physical addresses between boots. The [measured GPT](hardware.md#2026-12-28--run-78--both-gpt-copies) has no unoccupied entry. This path does not require a partition resize.

## Writable APFS Data

[Run 102](gallery.md#writable-apfs-data--run-102) uses Android's existing DSU installation for storage. No separate APK, GPT resize, slot switch or DSU activation is involved. The [Alioth port](https://github.com/xiongnemo/hakios-alioth/blob/alioth/docs/alioth/status.md#L123-L127) uses the same two-allocation layout with HFS+. Coral uses [HakiOS's APFS writer](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/fs/apfs/apfs_rw.c) and its own direct UFS driver.

**These profiles can change flash contents.** Use this only on the dedicated lab install. Treat the experimental data volume as unencrypted and disposable. Android's DSU discard or wipe can destroy it. A forced reset can lose pending transactions.

* `bash lab/phone-dsu.sh data-init` builds the one-time provisioning image. On the phone it requires the expected DSU slot, installation and sizes. It accepts a recognized volume or initializes a fresh allocation whose Android header page is zero and whose next page lacks an APFS signature. It refuses a foreign owner, a mismatched volume or a partially initialized APFS container. A zero page alone cannot prove ownership.
* `bash lab/phone-dsu.sh data-trace` builds the normal follow-up image. This profile can mount an existing Coral Data volume and cannot provision one. It preserves iOS-created preferences, persona and migration state. A missing marker stops startup. Neither profile fabricates a previous OS version or a migration result.
* `bash lab/phone-dsu.sh data-emulate` builds the same kernel and first stage as `data-trace`, with the [cache rewrite](#shared-cache-without-pointer-authentication) switched off by its boot argument. Use the pair for a comparison.
* `bash lab/phone-dsu.sh data-no-watchdog` builds the [temporary comparison](#temporary-watchdog-comparison) for an already initialized Data volume. Only this profile changes service supervision.

Keep the per-install `$CORAL_LAB/private/coral-ufs/coral-data.tmpl` outside Git. Generate it **once** on a Linux host with [apfsprogs](https://github.com/linux-apfs/apfsprogs/tree/b9c4cb404f88ffab6c4f260bbab29a8fb4784907) and the pinned HakiOS `tools/apfs/mkvarapfs.py`. Run `python3 mkvarapfs.py coral-data.tmpl 524287 /path/to/mkapfs` in a new private directory. The empty case-sensitive volume has 524,287 blocks of 4 KiB. [The build](../tools/data_template.py) validates the sparse runs and container geometry. Regenerating the template changes its UUID and makes the old allocation fail identity checks.

The [metadata reader](../drivers/coral_dsu_live.h) follows the live ext4 directory entries under `/metadata/gsi/dsu`, checks the active slot, disabled state, complete marker and install directory, then reads the current `lp_metadata`. It never grants write access based on a signature scan. The [map validator](../drivers/coral_data_map.h) accepts exactly the read-only System and writable Data allocations on the measured backing device. Their aligned linear runs must be disjoint. The mapping is resolved on each boot. This relies on Android keeping the backing file extents pinned. XNU cannot perform a separate live F2FS FIEMAP check after Android has shut down.

The [driver](../drivers/coral_data_disk.h) reserves the first 4 KiB of `userdata_gsi` for the owner record. It binds the volume to the system index, the DSU data extents and the private template UUID. Only the remaining blocks back `/dev/coraldata`. PID 1 mounts the block device at `/private/var`. System retains its read-only digest-checked cache. Data uses the APFS page cache. The two devices serialize hardware queue ownership. The [write guard](../drivers/coral_data_request.h) rechecks each transfer descriptor against the live extent and admits cache synchronization without a data transfer. Partial-block updates hold the same mutex across the read and write.

`DATA RW NEW` means the initial metadata passed media readback and the first stage synced a marker, cleanly unmounted, mounted again and read it back. [Run 103](photos/ufs-reopen-103.png) showed `DATA REOPEN` after a power-button reset. The new kernel found the matching owner and the first stage read the existing template marker. This does not establish how far iOS migration got. A normal boot only continues after the three system mounts report read-only and Data reports writable.

### Lock screen without Metal

[Run 109](gallery.md#interactive-home-screen--run-109) reached the Lock Screen on the Pixel, then displayed the Home Screen and Stripe Yellow wallpaper in software. All four Data profiles set `CORAL_LOCK=1` and use the same components.

* [One list](../user/inject.list) names each private library and the single program that loads it. The [generator](../tools/inject.py) turns it into the first stage's string for `kern.exec_inject`. PID 1 opens every listed file, requires an empty kernel list, writes the string once and compares the readback. The [audit](../tools/pixel_startup.py) reads the libraries back from the finished stage and rejects a missing, extra, changed or differently assigned one.
* SpringBoard: the [display component](../user/springboard.m) also answers two questions that no service answers here. The activation state becomes 2 (activated) and a reason to run Setup becomes 0. Both 24B156 methods must match in type encoding and shared cache address. Otherwise neither changes. The seeded Setup preferences stay.
* The clock: with no `metal=1` or `arcturus=1` boot argument the same component sets `SBDisallowGlassTime` and `BSUIVibrancyEffectViewDisabled` for solid digits. They go to the process's argument domain. A plain `CFPreferencesSetAppValue` was stored on disk in a Mac test, and would outlast the change to Metal.
* PosterBoard: a [library](../user/poster.c) replaces the first poster, Mercury, with the collections poster during initial setup only. It does nothing once Metal is on.
* Wallpaper: PID 1 mounts a RAM union over `/Library/Wallpaper` and writes one file, the restore's own `DefaultWallpapers~iphone.plist` with Stripe Yellow (7370) as its default. The System volume is unchanged. The build stops if the restore's file is missing or has another form.
* An existing Data volume can already hold a Mercury poster. PID 1 [renames](../user/poster_store.h) `PRBPosterExtensionDataStore` to `PRBPosterExtensionDataStore.before-coral` once and records that in `/private/var/.coral-poster`. It never deletes a store. To undo it, rename the folder back and keep the marker.
* backboardd: a [small library](../user/edr.c) starts libEDR's server for display 1. The job already advertises that service, and nothing served it.

The console line `CORAL POSTER STORE` ends in `NEW` (nothing stored yet), `ASIDE` (renamed on this boot), `KEPT` (marker found) or `AMBIGUOUS` (two stores without a marker, both left alone).

On the startup bar the `BL` row takes turns with two others every ten seconds once a library has reported. `UI1/0 A1 S2` means the SpringBoard hooks went in once and were never refused, with one activation answer and two refused Setup reasons. `PO1/0 R1 E1/0` gives PosterBoard hooks installed and refused, replaced posters, then EDR servers started and refused. The return report prints both together. The kernel accepts each count only from the program that owns it. Most of these events come after the first real frame, when the bar is gone. The visible lock screen is then the evidence.

### Screen reported to iOS

The [loader](../loader/adt.c) reports the iPhone 11 screen, 828 × 1792 at 2, and the restore's `artwork-` properties from `/product`. Only the display gamut changes, to sRGB, as in HakiOS. The [profile generator](../tools/target_profile.py) checks these against each other. iOS then has a screen class it knows and draws 2.95 times fewer pixels. The boot framebuffer stays 1440 × 3040, and the [framebuffer driver](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/drivers/iokit/MiniIOMobileFramebuffer.cpp#L103-L110) scales each frame with bilinear filtering on four threads. The horizontal scale is 1.739 and the vertical 1.696, so shapes come out 2.5% wider. Touch positions are already fractions of the panel. [Run 109](photos/springboard-109.jpg) used this screen size and accepted both upward and horizontal swipes.

`CORAL_SCREEN=native bash lab/phone-dsu.sh data-trace` goes back to 1440 × 3040 at 3 without the artwork properties. That is the only switch. The build and the audit both read it.

The [startup bar overlay](../drivers/coral_bar.h) now searches for the bar, because its place on the iPhone 11 screen is not known yet. The first stage's failure screen keeps its native surface and fills either display size. A [driver patch](../patches/0045-compose-partial-swap.patch) composes a layer that covers only part of the screen in RAM. The scanout is Device memory, where the unaligned stores of a scaled partial layer would fault.

### File writeback

The initial Data driver used [buf_map_range](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/bsd/vfs/vfs_bio.c#L1378-L1395) for both directions. This maps clustered pages with read and write access. The [UPL mapping](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/osfmk/vm/vm_pageout.c#L8077-L8091) passes the protection to the kernel page map. [ARM XNU](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/osfmk/arm/pmap/pmap.c#L6123-L6133) marks a writable kernel alias modified on entry, even if the driver only reads the page. A subsequent [dirty-page check](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/osfmk/vm/memory_object.c#L122-L135) can select it for [another push](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/fs/apfs/apfs_rw.c#L515-L545).

From run 103, [Coral](../drivers/coral_data_disk.h) maps outgoing pages with `VM_PROT_READ` and incoming pages with `VM_PROT_DEFAULT`. Both use the same exclusive buffer range and paired unmap. The driver never clears a page's modified bit itself. A real concurrent modification must still reach the next writeback.

### Shared cache without pointer authentication

The [run 109 build](hardware.md#2026-12-29--run-109--interactive-springboard) included the rewrite table. This run did not measure the change in emulation rate.

iOS 27 programs are arm64e. The Pixel's cores lack that extension, so nearly every return, indirect call and pointer check ends in the kernel's emulator. [Run 106](boot-performance.md#kernel-time-on-the-first-setup-screen) sampled 2.4 million a second in SpringBoard. Other ports rewrite the shared cache on disk with HakiOS common's [pacstrip](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/arch/arm64/tools/pacstrip.c). It replaces each instruction with one plain instruction of the same length. Here the installed disk, its digest index and the Data owner record stay as they are. The [driver](../drivers/coral_dsu_reads.h) applies the [same rules](../drivers/coral_rewrite.h) to each 64 KiB group after its digest matches and before any cache can serve it.

`lab/ramkernel.sh` runs the pinned pacstrip on a temporary copy of the mounted cache. The [host tool](../tools/cache_rewrite.c) compares that copy with the installed disk through the kernel's APFS reader. It accepts only known instruction replacements inside executable mappings. The kernel table lists the affected ranges and the new page hashes, because XNU checks each cache page against the cache's code signature when a process first uses it. The tool then reads all cache files back through the kernel function and checks every page hash. This step needs the mounted OS Cryptex and free lab space for a second copy of the cache, at most 6 GiB. The run 109 build reported a 7,450 KiB table covering 79 cache files.

* The table names the digest index it was made for. A different index, a damaged table or a missing `coral_rewrite` argument keeps the disk closed with UFS code 95 or 96. `coral_rewrite=0` serves the original bytes.
* The first stage checks the switch, the CRC of the main cache file for that setting and one known instruction in the largest code file.
* The code of `libcorecrypto` stays original and keeps trapping. A required launchd task compares a stored value with a hash of this code. The replacement value used by other ports is known for 24B119 only.
* Programs and daemons on System are mostly compressed files. Their code is not in this table and still uses the emulator, as do the App Cryptex, the DriverKit cache, code generated at run time and the few instructions without a plain equivalent. A later step can apply the same function after decompression in the APFS reader, with a table per file and that file's own page hashes.

When no migration wrapper runs, four rows of the [launch trace](#launch-trace) report the result. `RW G W MS` gives code groups filled, millions of instructions replaced and the total time in milliseconds, or `REWRITE OFF`. The next three count emulated instructions a second for all processes. `RET`, `BR` and `BL` are authenticated returns, jumps and calls. `PAC`, `GA` and `LD` are pointer signing or checks, `PACGA` and authenticated loads. `RC`, `JS` and `SB` are `LDAPUR` or `STLUR`, `FJCVTZS` and the `SB` barrier. A `K` marks thousands.

## Local build and checks

Use the [direct build prerequisites](direct.md) and the private [24B156 inputs](userspace.md). Keep restore files, digests, generated code, binaries and device logs outside the repository. From this checkout run the following host-only build.

```sh
bash lab/phone-dsu.sh
```

The script reuses the kernel worktree, replaces its current outputs and checks the packaged Image against the original. The diagnostic container is `$CORAL_LAB/artifacts/dsu/coral-dsu.img`. Its checksums are in `artifacts/dsu/verified.sha256`, relative to the lab root. The build never contacts a phone or installs a DSU. Use only a supervised temporary boot of a matching device and disk. Never flash the container. A stalled phone can require a manual power restart.

## How the read-only diagnostic finds and checks the image

1. The direct loader validates the board, CPU, timer, memory map and idle UFS controller. The [XNU driver](../drivers/coral_ufs.c) reserves a 2,112 KiB aligned DMA pool for the DSU profiles. It [checks both GPT copies](storage.md#native-xnu-reads--run-77), including the expected geometry and 15 entries on LUN 0.
2. The [disk adapter](../drivers/coral_dsu_disk.h) reads the 16 MiB metadata partition for Android logical partition tables. It checks geometry, header and table digests and rejects conflicting usable maps. The [parser](../drivers/coral_dsu.h) requires read-only `system_gsi`, a single backing device of the measured size and non-overlapping aligned linear extents within `userdata`. The image must cover exactly 3,776,000 pages. There is no raw partition interface.
3. The [host index](../tools/dsu_index.py) records a SHA-256 digest for each of 236,000 groups of 64 KiB. Before exposing the disk, XNU verifies each container's first group and the last group of the file. Every subsequent cache fill must match its digest before a kernel caller receives data. A failed check stops further disk reads. The 64-line cache consumes 4 MiB. The media command set is limited to readiness, capacity and reads.
4. The [first process](../user/stage.c) mounts `/dev/rcoralsys` read-only, switches root to System and mounts both Cryptexes. The [volume checks](../user/volumes.c) cover all three mount flags, the kernel profile, eight CPUs and the size and CRC of 15 files. In the diagnostic the process draws the result and requests a restart after 25 seconds. The 180-second fallback is limited to this diagnostic.

The [hardware log](hardware.md#2026-12-28--run-79--ios-volumes-on-ufs) distinguishes the transfer checks from the on-demand reads. The entire source and upload were hashed. The phone did not read back every installed block in run 79. That diagnostic leaves the DSU data allocation untouched.

## Supervised startup

`bash lab/phone-dsu.sh startup` builds and audits the temporary `artifacts/dsu-startup/coral-dsu-startup.img` locally. It uses the same disk, kernel configuration and 15 file checks. The 4 MiB stage prepares a volatile writable `/var` from the restore template, mounts the Cryptexes, then replaces itself with Apple's unmodified `/sbin/launchd`. It leaves the new data volume without a previous OS version. Files created there do not survive a restart.

For this profile `coral_reset_after=0` schedules no elapsed-time reset. A kernel panic or return can display a diagnostic and request a PSCI reboot. The service watchdog still checks for heartbeats. A blocked kernel can require a manual restart. The short mount test retains its own display interval. No touch or temperature source depends on a 420-second deadline.

The console reports `UFS CODE` and the count of successful 64 KiB cache fills. The count includes repeat reads. `JOBS CHECK` reports verification separately from launchd cache delivery. The console retires when the first compositor frame takes over.

### Applications and Setup

The first process [registers 50 aliases](../user/pixel_startup.h) on the read-only System mount before the temporary `/private/var` covers the staged app directory. It then reads each `Info.plist` via `/Applications`. This verifies that the files are reachable. Launch Services registration and launching an app require separate evidence.

Use `bash lab/phone-dsu.sh setup-done` to request a first boot with Setup marked complete on the empty data volume. The default `startup` option leaves that preference absent. Both commands build locally and replace the same output. The optional profile creates the mobile account's `com.apple.purplebuddy.plist` exclusively, sets ownership and mode 0600, then compares the entire file with the generated bytes. The host [checks the final stage and kernel](../tools/pixel_startup.py) against the selected profile before packaging is accepted.

`A50 PREFS` (formerly `APPS 50 PREFS SET`) confirms the aliases and preference readback. It does not confirm that iOS honored the preference. This option never schedules a gesture or sets an activation, account or migration result. Swipe manually if the lock screen appears.

For a separate comparison, `bash lab/phone-dsu.sh setup-current` also records `LastSystemVersion` on the new, blank data volume. The value comes from the verified build, 24B156. The first process creates the files exclusively and reads them back. The audit rejects a prefilled `DMLastMigrationResults`. A fresh template can still need first-run initialization. Never apply this test to existing data.

Only `bash lab/phone-dsu.sh mi9-trace` adds the [Mi 9 migration result](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/userland/root26-darwin.sh#L318-L335). On the new RAM volume, both build fields say `24B156` and the previous result has `success` set to true. This is a synthetic comparison. No migration ran to create that record, so apps can still lack first-run data. `A50 SEED UUID OK` confirms the file readback and host UUID probe. It cannot establish whether iOS consumed the preference.

### Display completion on the Pixel

`bash lab/phone-dsu.sh display-trace` builds the fresh `performance-trace` profile with one extra component. This uses the 24B156 UFS image, Setup preferences, no previous migration record, 32,768 vnodes, queued reads, active thermal control and the normal service watchdog. The build runs on macOS with Xcode. It does not contact the phone.

The [Mi 9 builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/darwin/userland/root26-darwin.sh#L422-L427) gives SpringBoard a completion callback for panel transitions. Our [build](../lab/display.sh) applies a [small adaptation](../user/display.patch) to the same source in an isolated directory. The component forwards each request and completes it on the main queue after the requested ramp. A newer ramp finishes its predecessor once. Unsupported method signatures leave the methods alone. Coral omits the day-long idle extension and all panel power writes. It does not simulate a swipe.

The local 24B156 SpringBoard framework directly links BacklightServicesHost. Its two methods use the 64-bit mode signatures `v@:qd@?` and `v@:q@`. The [host test](../tests/display.m) exercises this pair, the 32-bit variant, an invalid signature, overlapping and reentrant requests and both idle timer policies. On this profile the phone stage carries one locally signed arm64e library on the read-only preboot volume. PID 1 checks the file, requires an empty HakiOS component list and verifies the SpringBoard-only registration before starting launchd. The original system volumes and launchd list stay intact.

Only `data-no-watchdog` adds a [five-minute extension](../user/display-idle.patch) to positive idle timeouts for a physical input test. The original method still decides whether a timeout applies. A missing or incompatible method, zero and negative results keep their original behavior. The extension does not affect power-key handling or the thermal controls. The [UFS input row](touch.md#live-input-row) reports each reader separately.

On the startup bar and final report, `BL I1 X0 R2 D2` would mean one installation, zero rejected interfaces, two requests and two returned completion calls. Each counter saturates at 255 and spans SpringBoard restarts. Migration kill details take priority on the bar. A zero count can mean a lost observation. The counters cannot prove that the lock screen appeared or confirm the [hypothesis from run 93](comparison.md#springboard-and-display-mode-completion).

### PowerLog comparison

`bash lab/phone-dsu.sh powerlog-trace` builds the same fresh profile as `display-trace` with one launchd preference. The [Mi 9 builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/darwin/userland/root26-darwin.sh#L319-L325) removes PerfPowerServices to avoid waiting for a synchronous PowerLog reply from an unavailable service. Coral already rejects execution of that program. The original 24B156 job still advertises three endpoints.

The [host check](../tools/pixel_startup.py) validates the label, executable, endpoints, policy and stage bytes. Before launchd, on a fresh volume the [first process](../user/pixel_startup.h) creates and reads back a root-owned `/private/var/db/com.apple.xpc.launchd/disabled.plist` containing only `com.apple.PerfPowerServices = true`. The RAM profile discards this preference on reboot. On persistent Data the file can survive a reboot. The override leaves the original signed job cache and watchdog deadlines unchanged.

On trace builds, `PPS1/0` means the file passed readback and the observer has seen no execution attempt. On a reopened Data volume the first stage leaves existing preferences alone, so `PPS0/0` is expected. A second digit of 1 means it saw an attempt before the execution refusal. Neither digit describes an actual client call. Silence cannot prove endpoint removal. Use `display-trace` for a control with the same tracing and no override.

### Temporary watchdog comparison

The question is whether the **original** SpringBoard can finish launching if it survives the first check-in deadline. Track the PID, elapsed time, main-queue callbacks, launch notifications and actual displayed frame. [Runs 104 and 105](boot-performance.md#did-the-four-new-measurements-cause-the-early-panic) lost their first SpringBoard at observer seconds 123 and 121.

The opt-in profile pairs the [Mi 9 demo changes](comparison.md#assembled-kernels-and-the-watchdog). The [first process](../user/pixel_startup.h) requires existing Data. It mounts a RAM union over `/private/var/db/com.apple.xpc.launchd`, checks the file system both before creation and on the open file descriptor before writing, and reads back an exclusive `disabled.plist` containing the baseline PowerLog preference plus `com.apple.watchdogd`. Lower lookups still see the underlying configuration. The in-memory override disappears at reboot. The original job list and the migration preferences are untouched by this override.

The [kernel](../drivers/coral_watchdog.h) retains the boot-stage service and omits the matching software timer. The physical sensor freshness check, LMH, battery, charging, temperature shutdown and ordinary panic return paths remain active. A hang may need a manual restart. `WD TRIAL` confirms the preference readback. `WD SEEN` means a process scan found watchdogd at least once. A short-lived daemon can escape the scan. Rebuild `data-trace` for ordinary supervision. Both profiles share the same output filename.

### Platform UUID

After run 89 the direct startup [loader](../loader/adt.c) supplies two inputs to XNU's platform expert. `chip-id` is a local SM8150 tag, 0x8150. `unique-chip-id` is an independent eight-byte random value created once in `$CORAL_LAB/private/coral.unit`. Keep this file private with the generated headers and images. Reuse the same lab directory to retain the identifier. The generator never reads a phone serial, copies an Apple identifier or borrows bytes from the kernel's random seed.

The [first process](../user/stage.c) calls `gethostuuid` with a 100 ms timeout. `UUID OK` means it received a [version 5 UUID](../user/coral_host.h). `UUID --` means no usable answer. The value stays off the console. In a profile with the version seed, the ordinary preference files remain present. The host-specific version files use the UUID that XNU actually returned. They are omitted if the probe fails. All writes stay in the fresh RAM file system. This checks a [possible startup wait](comparison.md#host-specific-preferences) independently of any migration outcome.

The [manual navigation setting](touch.md#touch-during-ios-startup) describes the lack of a Home key. The direct loader supplies the first stage's creation time as a lower bound for the calendar. Without a real-time clock the platform otherwise starts at the kernel build date, potentially earlier than the new preferences. Reusing an older package can still start behind real time.

### LaunchServices address lookup

Starting with run 101, the direct loader provides a lab label and two locally administered unicast addresses. The [profile generator](../tools/target_profile.py) derives them from the existing private lab unit and keeps them separate from the boot seed. No factory identifier is read. There is no radio driver, network registration or packet transmission in this change.

The [loader](../loader/adt.c) supplies the Wi-Fi and Bluetooth addresses in `/chosen`. A top-level `wlan` node carries the same six Wi-Fi bytes in `local-mac-address`. The platform expert publishes the node before launchd. The [startup check](../drivers/coral_platform_lookup.h) runs once without blocking on service matching. It displays only its result.

| Panel | Interpretation |
| --- | --- |
| `XNU UFS LOG` | No result from this check. |
| `UFS MAC OK` | All four checks passed. This says nothing about network connectivity or the time spent in user space. |
| `UFS MAC Xn` | Hex bit mask of successful checks. Bit 0 is Wi-Fi under chosen, bit 1 a distinct Bluetooth address, bit 2 the matching IOService property, bit 3 the platform lab label. |

The [HakiOS WLAN driver](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/drivers/iokit/BoardWLAN.cpp#L21-L32) describes a five-second network-controller fallback during application registration. Its [loader](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/arch/arm64/boot/src/run.c#L515-L528) provides the address pair separately. The local 24B156 MobileGestalt implementation contains a chosen-property lookup, service lookups and a conditional five-second run-loop wait. None of these observations establish how often that fallback ran on the Pixel. Compare wrapper identity, CPU time, the next identified bundle, exits and the first usable frame across boots.

The live diagnostic reports snapshots of DataMigrator (`DM`), Setup (`SU`) and PreBoard (`PB`) until the first compositor frame. A 0 means unseen, 1 means seen earlier and 2 means present in the latest sample. A process can finish between observations. The counters describe process presence only.

### Pixel temperature inputs

The [SoC sampler](../drivers/coral_startup.h) reads all 28 TSENS channels. A separate [battery gauge](relay.md#pixel-battery-gauge) supplies cell temperature. Seven additional groups use [Pixel channel masks](../drivers/coral_domains.h) for AOSS, the CPU subsystem, the full chip, both controller banks and two performance cores. Each produces the mean and maximum of a complete sample. With the original CPU, GPU, NPU and battery sources, the driver publishes 26 products. A filtered mean shares the raw source with its unfiltered counterpart. The groups overlap and are not 26 independent sensors.

The [profile generator](../tools/pixel_startup.py) accepts only the pinned 24B156 thermal profile. It maps the product names in a private volatile mount. The system disk stays read-only. Run 82 removed 11 unmatched entries. Run 83 restored the full 62-entry index order, with 39 measured rows under supervision, 12 original calculated rows and 11 unavailable rows including the already optional `Tarc`. No service supplies invented data for an absent instrument. The stock Pixel exposes a Bosch BMP380 pressure channel and a separate temperature channel in Android. Neither has an XNU provider here. A barometric pressure reading cannot serve as a temperature.

`HX` covers the first 16 products and `HY` the other ten. Each row shows published, opened and successfully read bit masks. A full row indicates at least one read from each source. It does not prove that a particular client remains healthy.

The [thermal guard](cpu-thermal.md) requires a fresh reading from all 28 SoC channels, the battery and the skin sensor. It also requires the charger path, both LMH controllers and a live clock worker. An input that is [missing twice](cpu-thermal.md#failed-readings) lowers requests. Six seconds without a healthy sample or worker heartbeat requests a restart. Watchdogd remains active. These checks run independently of the display. A hardware hang can also stall the guard.

### Job list verification

The [host check](../tools/dsu_trust.py) reads the N104AP StaticTrustCache from the local 24B156 IPSW. It requires agreement between the build identities, the manifest SHA-384 and a pinned SHA-256 for the cache. It confirms the job list's CodeDirectory hash in entry 416, and checks the detached signature and every job list page. The generated header contains two digests and stays outside the repository.

The [single-entry service](../drivers/coral_cache_service.h) implements a read-only query for a privileged client with the trust-cache entitlement. It matches the requested CDHash, opens the two fixed regular files on the same read-only root mount without following symlinks and verifies the complete envelope, CodeDirectory and all 619 pages, including the final partial page. No other hash is accepted. This is a build-specific trust decision for the port. It provides neither a general signing service nor Apple's device trust chain.

A value of 1 means the service registered. Steps 5 through 7 check the paths, the read-only mount, file sizes and page digests. Only a successful check shows PASS. The host [verifier test](../tests/job_cache.cpp) checks the original inputs, short reads, invalid queries, altered signatures and a change in each page.

## Performance profile

`bash lab/phone-dsu.sh native-trace` builds and audits the current startup image on the host. It combines the display and PowerLog comparisons, 32,768 vnodes, Setup preferences, a fresh data volume with no previous version or migration record, and the [physical cache and sensor changes](boot-performance.md). There is no scripted swipe. Each startup profile replaces the same local output. The [standalone diagnostic](#standalone-performance-check) has its own output and never starts iOS. Neither build command contacts the phone.

For comparison, `performance` selects the previous version marker used in [run 87](gallery.md#faster-startup-on-ufs--runs-86-and-87). The first four options below seed that value. `performance-fresh` retains the Setup preferences and both performance features without the version marker. The slot-zero metadata checks, read-only mounts, digest checks, independent temperature guard and service watchdog remain active during iOS startup.

| Option | CPU frequency | Read queue |
| --- | --- | --- |
| `setup-current` | Inherited speeds with thermal ceilings | Single slot |
| `queue-test` | Inherited speeds with thermal ceilings | Compare depths |
| `clocks` | Active thermal control | Single slot |
| `performance` | Active thermal control | Compare depths |
| `performance-fresh` | Active thermal control | Compare depths |
| `performance-trace` | Same as `performance-fresh`, with optional [bar diagnostics](#watching-the-first-frame) | Compare depths |
| `current-trace` | Same as `performance`, with the version seed and bar diagnostics | Compare depths |
| `mi9-trace` | Same as `current-trace`, with an explicit previous success record | Compare depths |
| `display-trace` | Fresh data with display completion | Compare depths |
| `powerlog-trace` | Display completion and volatile PowerLog override | Compare depths |
| `native-trace` | Demand-based CPU clocks with LMH, PowerLog and migration tracing | Compare depths, request 1 GiB cache |

### Queued UFS reads

The [preflight](../drivers/coral_dsu_reads.h) reads two sets of 31 groups with slot zero, checks their digests and compares every byte with the [queued transfers](../drivers/coral_dsu_queue.h) at depths 1, 4 and 31. The second pass reverses the order. The driver chooses a deeper queue only for an improvement over 10%. A command or data error stops the trial. A timed-out slot and its DMA area stay quarantined until restart. The driver clears the pool on first use, then clears only the touched bytes once per handback. The [timer audit](../tools/ufs_timer.py) checks the actual linked kernel for counter reads.

The camera shows microseconds per 64 KiB in `Q1`, `Q4` and `Q31`. These transfer times exclude comparison and hashing. `DEPTH` is the queue limit and `MAX BATCH` is the largest live batch. `EXTRA` counts additional groups in live batches. `CALLERS` is the maximum number of overlapping disk callers. `READ OVERLAP` is the percentage arriving with another call outstanding. `IO TIME` measures seconds holding the storage lock, including time preempted. `WAIT` and `HASH` or `SHA ARM` give the shares of that time waiting for hardware and checking digests. Cache fills can include the same group more than once.

The [driver](../drivers/coral_dsu_reads.h) maps each 64 KiB group into one of 64 cache lines. Groups 4 MiB apart share a line. The active request now reserves its cache hits before adding any waiting reads. The batch also preserves waiting hits regardless of slot order. Evictions required by the active request are still allowed. The [controller test](../tests/ufs_queue.c) covers both conflicts at every index with depths 4 and 31. In these deliberately conflicting cases the requests took four commands instead of six, or three instead of five. These counts do not predict the frequency of conflicts on a phone.

A waiting request publishes its starting group and the length of its range, capped at eight groups. File reads in this APFS build are at most 128 KiB and span up to three groups when unaligned. The queue considers all first groups before subsequent ones and records service per group. In a host test with ten non-overlapping 128 KiB requests, the driver submitted 20 commands in one batch at depth 31 or five batches at depth 4. The original single-group hints took ten batches at either depth. The digest count stayed at 20.

### UFS lanes

The [device tree check](../loader/layout.c) requires two wired lanes per direction. On [run 109](photos/gpu-109.jpg), the Pixel reported **`L1-2 G3B`** and UFS code 0. The queue test measured 244, 156 and 127 µs per 64 KiB at depths 1, 4 and 31 respectively. These measurements compare queue depths after the lane change.

The Data profiles read the [live UniPro state](../drivers/coral_ufs_link.h) once, after both GPT copies match and before any allocation map, digest or Data access. The console replaces `TEST` in the transfer table with the lanes and gear. `L1-2 G3B` means one lane at first, two now, high-speed gear 3, series B. The final report shows the same label beside `UFS`. `kern.hakios.coral_ufs` and the kernel log carry the raw word described in the [report header](../drivers/coral_ufs_report.h).

If exactly one lane is active each way and both ends report two connected, the driver stages two lanes and writes the existing power mode back, which applies them. It never writes a gear, series or different mode. It reads everything again and continues only on an exact match. The queue is idle throughout and every wait is limited to one second. Unknown modes, an armed auto-hibernate timer, an older fatal event or a refused read leave the link as it was and set `link_note`. If there was nothing to read, the console shows that number as `LINK N1` for auto-hibernate or `LINK N3` for a refused read.

| UFS code | Lane change stopped because |
| --- | --- |
| 120 | A UIC command never completed, or the controller left its idle state. |
| 121 | The controller or device refused a new attribute value. |
| 122 | No power mode result arrived. |
| 123 | The change was rejected, or a fatal link event followed it. |
| 124 | The readback differs from the requested state. |

After any of these the link is uncertain. Neither disk is registered, the queue stays quarantined until reset and the mount fails with the code on screen. Turn the change off with `CORAL_UFS_LINK=1 bash lab/phone-dsu.sh data-trace` (read only) or `CORAL_UFS_LINK=0` (no UIC access at all). Other profiles default to 0. `CORAL_UFS_LINK=2 bash lab/phone-dsu.sh bench` builds the read-only comparison, whose screen shows only the effect on Q1, Q4 and Q31. The [host model](../tests/ufs_link.c) covers success, two lanes already active, one connected lane, and a refusal, timeout or wrong readback at every command. It cannot show that this PHY accepts the change.

A transfer wait ends after five seconds, always on a doorbell read taken after the deadline. A preempted poller therefore cannot report a finished command as a timeout. A doorbell that is still set gives code 13 and the same quarantine.

### CPU clocks and cooling

All supervised DSU startup profiles and the standalone performance diagnostic use the same [Pixel 4 XL LMH and thermal policy](cpu-thermal.md). The storage-only `read` profile does not request this control path. The loader checks the live board configuration and the kernel validates all 55 non-boost clock rows before using them. An incompatible table or failed LMH initialization blocks handoff to iOS.

The performance profiles request frequencies based on the busiest CPU in each group. The comparison profiles keep the inherited rows as their maximum, lowering them when cooling is required. Both respect the Pixel's skin limits, independent CPU cooling zones and the shared memory temperature limit. The [wired charger](../drivers/coral_skin_adc.h) can reduce current or stop charging. This build cannot raise the inherited limit or restart charging.

`REQ` and `PEAK` list MHz for CPUs 0–3, 4–6 and 7. Independent cycle counters measure the peaks over roughly one second, including idle time. A peak can predate the current request. `LMH OK` confirms the firmware calls, reference supplies and interrupt registration. The alternating `IRQ` row counts interrupts for each controller and shows the physical isolation mask in hex. A zero count does not demonstrate mitigation.

`MAX` identifies the hottest reading since boot across 28 internal sensors. `A` and `B` identify TSENS0 and TSENS1, followed by the channel number in the [SM8150 thermal map](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/qcom/sm8150-thermal.dtsi#101). `BAT` comes from the separate fuel gauge. Neither measures the skin. Following [Google’s three-read sequence](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/tsens2xxx.c#299), the sampler gives a missing channel two further chances before declaring the sample incomplete. Coral requires a valid status bit on every accepted reading.

### Reading the live log

The [physical startup view](../drivers/coral_ufs_view.h) keeps the low-level input and service diagnostics above the title. The clock at the right of the title measures seconds since XNU started the console. The five compact rows cover file checks, launchd, cache delivery, early boot and job verification. A service PID means the process was present during that sample. Data Migrator can move between `ACTIVE` and `SEEN` more than once. Neither status certifies the outcome of migration.

* **CPU MHz** lists requested and measured peak rates together for the small, big and prime CPU groups.
* **Chip now**, **max** and **battery** show degrees Celsius. The maximum includes a channel identifier. An amber chip value marks the LMH high threshold. The battery changes color at the first reduced-current hot tier.
* **UFS reads** reports the read status, total verified 64 KiB groups, additional groups served in batches, selected depth and maximum observed batch. The test table compares microseconds per group. The bottom rows show time holding the disk lock, peak caller count, hardware wait and hash percentages, and the proportion of requests that overlapped.

On a service exit, a full-width amber message takes the place of the app and Setup row directly below `JOBS CHECK`. The message can persist after a service restarts. It identifies the process, signal and XNU exit namespace. A kernel panic draws a separate report.

Above the title, `TM` and `DM` give the current thermalmonitord and DataMigrator PIDs. A dash means absent from that sample. `X` counts exits. For the most recent migration exit, `R` means a return status and `S` means a signal. The thermal message replaces the pin row when available. The kernel retains only a category and known sensor identifiers from the bounded watchdog description.

When thermalmonitord is present or has exited, `HID` counts distinct temperature products successfully copied during the last 30 seconds. `T` counts products whose most recent caller matches the current thermalmonitord PID. An intermediary may also read products. `AGE` measures time since the most recent successful copy, and `E` counts failed copy requests. These observations measure local delivery. Only watchdogd can report the result of its service poll.

The [host layout test](../tests/ufs_view.c) draws the reports with ordinary, empty and extreme values, and checks text bounds, overlap and refreshes. A render is a preview. Gallery images come from hardware.

### Vnode capacity

The physical DSU startup profile supplies a four-byte `kern.maxvnodes` value of **32,768** in the Apple device tree under `/defaults`. This is the [Mi 9 initializer's target](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/3a3c33d22a643915d79405bdcf04f4825266c57d/init/init.c#L2409-L2434) for Coral's memory size. The Pixel has its own PID 1. Setting the property before [BSD startup](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/bsd/dev/unix_startup.c#L171-L190) lets XNU use the target when it initializes its filesystem caches. The previous default in the linked kernel was 1,024.

Trace builds show `VN` in the logd timing cell. The two numbers are the allocated vnode count, including cached entries, and the kernel's current target. The counts are sampled independently. A high count alone cannot tell how many entries are reclaimable. Verify the second number on the hardware before attributing a change to the new target.

### Watching the first frame

The normal console retires when the compositor draws. For a long first start, `bash lab/phone-dsu.sh performance-trace` adds `coral_bar_log=1`. The [diagnostic](../drivers/coral_bar.h) finds the startup bar and checks its shape and margins on the Pixel's boot framebuffer. On matching frames the presenter draws above the strip. It leaves the IOSurface and bar pixels untouched. The first different frame retires the readout for this boot. If the first frame is different or the geometry changes, the readout may never appear.

The existing two-second sampler supplies the text. The presenter skips a busy sample and never waits on the disk. A stationary readout can also mean no new frame arrived.

| Row | Meaning |
| --- | --- |
| `XNU` | Elapsed console seconds, watchdog beats and presentation count |
| `SB BB TM` | Current SpringBoard, backboardd and thermalmonitord PIDs. Zero means absent in this sample. |
| `DM` | DataMigrator PID, cumulative exits, latest return or signal and active helper count |
| `PL` | Active migration wrapper processes, exits and abnormal or nonzero exits. A wrapper may host more than one operation. |
| `UFS` | Verified 64 KiB fills, controller result and seconds holding the disk lock |

Trace profiles also retain the first confirmed SIGKILL of Data Migrator and its plug-in wrapper separately. The [observer](../drivers/coral_migration.h) matches a pending request to a committed exit by XNU's per-boot process identifier. It never changes the signal. A collision or a missed request leaves the sender unknown. Two optional lines fit above the startup bar. Before handoff, Data Migrator's first kill replaces the pin row unless a thermal service exit has priority.

For example, `DM134 S9 N2 LD1` would identify Data Migrator PID 134, signal 9, exit namespace 2 and a request in launchd's context at PID 1. `PL` identifies a wrapper. Other sender tags are `WD` for watchdogd, `RB` for runningboardd, `BB` for backboardd, `SB` for SpringBoard, `DM` for the migrator, `K` for the kernel, `P` for another process and `UNK` for no match. Kernel-initiated actions can run in a caller's context. The tag alone cannot determine policy or intent.

After run 91, a Jetsam exit (`N1`) displays the [reason code](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/bsd/sys/kern_memorystatus.h#L272-L295) in place of the sender. Examples include vnode exhaustion (`J3`), VM page shortage (`J4`), a process memory limit (`J7`) and an idle exit (`J9`). `J255` marks a code outside the display range. The row retains the first kill per role. Later exits can have different causes.

This view cannot identify individual migration plug-ins or certify success. It is intended to separate ongoing disk activity and service turnover from a bar that continues animating on its own.

### Measuring cache reuse and contention

After preparation, trace profiles collect a separate window of UFS statistics. The [probe](../drivers/coral_cache_probe.h) uses 160,368 bytes on the host, including a 29,500-byte bitmap for distinct fills. The comparison profiles keep a 4 MiB direct-mapped payload. The counters exclude the four opening groups and the sweep's 62 verified references. The original `UFS` total includes those. An accepted batch contributes fills only after every member passes verification.

| Panel | Interpretation |
| --- | --- |
| `N D U` | Group lookups delivered to callers, simulated direct 4 MiB fills and actual unique verified groups |
| `8W4` | Simulated fills with eight-way LRU at 4, 16 and 32 MiB |
| `8W64` | Simulated fills at 64, 128 and 256 MiB |
| `512 … 1G …` | Simulated fills at 512 MiB and 1 GiB |
| `R W C` | Actual repeat fills, distinct waiter fills consumed at least once over total waiter fills, and seconds clearing DMA buffers |
| `H…/… M…/… US` | Upper bounds for p95 and p99 time acquiring the disk mutex. H covers reads completed from cache after acquisition, M reads requiring the controller. |
| `RAM A RD` | RAMFS file pages, available memory and cumulative bytes requested by successful readers, in MiB |

The terminal UFS line retains `U`, `R` and the two p99 bounds. The wait timer starts just before locking. Each bucket rounds up to a power of two in microseconds. `K` rounds up to thousands of microseconds, `LONG` exceeds 4,194,304 µs and `--` means no samples. `POLL` is the controller-wait share inside the lock. A hit after acquisition can include a wait while another caller fetched the data.

For any shadow model, estimated hit rate is `1 − fills/N`. Compare candidate fills with `D`. The models replay demand order without speculative reads, waiter reservations, DMA latency or memory pressure. The real driver can produce a different number of fills. An outstanding waiter fill can still be used later. Counters are sampled independently without taking the disk mutex, so a busy sample can straddle a request.

### Native trace on the bar

`native-trace` requests an eight-way 1 GiB data cache after disk verification. The [reserve](../drivers/coral_dsu_reserve.h) checks for at least 2 GiB available before allocation and 1 GiB before each slab. If allocation fails or the pressure callback confirms less than 768 MiB available, the 4 MiB staging cache remains usable. Monitor actual capacity on the bar.

| Field | Meaning |
| --- | --- |
| `SK FCC C` | Skin in °C, wired ceiling in mA, current data cache in MiB. A reported error supersedes these values. |
| `BND` | Most recent matched open of a migration executable or Info.plist for the sampled wrapper. The prefix indexes the 57 known bundles. It cannot determine completion. |
| `WAIT S T D P` | Decimal block hints for the first thread sampled in SpringBoard, thermalmonitord, Data Migrator and the wrapper. 2 means Mach receive, 10 user lock, 98 unknown wait and 99 unavailable. Zero can also mean no matching task. |
| `L…/… V B` | Cumulative RAM mount and writer lock acquisition times in ms, valid TSENS channels and battery °C. |
| `DIE M A/B F` | Current hottest die reading, peak, peak source and reductions due to invalid inputs. Amber sensor rows indicate an invalid observation. |
| `D G R` | Model fills for 4 MiB direct and 1 GiB eight-way caches, then actual repeat fills. Shares a row with storage wait percentiles and thermal details, rotating every ten seconds. |
| `LMH …/… ISO` | Limit registers in MHz and physical CPU isolation mask. A register sampled outside a mitigation event can reflect an idle request. |
| `IRQ …/… HI SV` | Controller interrupt counts, two-bit HIGH/LOW observation and hex HAL severe CPU mask. |
| `T…/… L…/…` | Fast sensor reads recovered by a retry and reads still missing, each displayed up to 999999. The last pair gives the lowest observed nonzero limit in MHz below each controller's maximum during mitigation. Zero means none captured. |

Run 100 showed the instantaneous limits, interrupt counts and input cuts. The additional `T…/… L…/…` row was added afterward. The minimum can include a ceiling requested for PoP memory temperature. It does not measure delivered CPU frequency. One missed input can affect several requests and an input cut can have a different cause, so the sensor and clock counters need not agree.

The fast governor now follows the three consecutive status reads in [Google's TSENS driver](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/thermal/tsens2xxx.c#294) when the valid bit is missing. XNU requires a valid sample even if all three invalid values agree. Failed bus reads and implausible temperatures go directly to the existing fail-safe path. The separate one-second display sampler has its own retries.

The [run 98 photograph](photos/ufs-launchservices-98.png) predates the continuously visible die and battery fields. `LOCK MS` then showed the same two acquisition times and both storage rows appeared together.

### Service counters below the bar

The [bar overlay](../drivers/coral_bar.h) samples services every two seconds. The camera can capture the same presented sample several times. `PL` CPU above the bar is cumulative CPU time in seconds for the oldest observed wrapper. Service CPU below the bar is a rate over consecutive samples of the same process.

| Field | What it measures |
| --- | --- |
| `LS`, `L2`, `MI`, `CM` | The two oldest observed lsd processes, installd and containermanagerd. CPU 100 is one core. P is the portion on performance cores in the same units. A new PID starts with `SAMPLE --`. |
| `OPEN A E N` | Unique System app and extension manifests opened by lsd or installd, then all matched opens including repeats. The 24B156 inventory has 264 app and 601 extension directories. From run 105, N also counts opens in 334 framework plug-in directories. Cryptexes and PID 1 checks are outside this count. Opens cannot determine how many registrations succeeded. |
| `BUSY P E` and `EXIT` | Cluster non-idle estimates from XNU accounting, then observed lsd and installd exits. A cluster can total 400. These numbers include other tasks. |
| `DATA R W F E` | Whole MiB read and written on Data, completed device flushes and the latched media error. Cumulative writes can exceed capacity. The bottom Data timer measures controller ownership in seconds. |
| `IO V C D` | From run 103 this replaces the summary wait row on Data boots. V counts MiB accepted by ordinary APFS write calls across all callers. C counts successful clustered buffer writes. D is remaining media traffic written, including checkpoint metadata and rounding. V and C overlap. Memory-mapped writes can reach C without a write call. |
| `LS …K DB C R E` | KiB accepted by APFS write operations from lsd, successful named .csstore creates and replacements, then tracked errors. OP 1, 2 and 3 indicate create, rename and write. A database rename does not prove that the full migration completed. |
| `R W H C …S` | Runnable and waiting thread counts, one selected wait hint and its BSD syscall number, then seconds since that thread last ran. The observed 368, 375 and 544 are workq_kernreturn, kevent_id and ulock_wait2. A waiting thread may be idle while another thread runs. |
| Peer name, PID, age and ID or `RX` | Sample of a special-reply Mach receive. The destination PID was observed when the request or receive link was made. RX has no captured message ID. IDs are hexadecimal and can be shared across XPC methods. |
| `SLOW` | Rotating per-caller count of completed special-reply receives lasting at least 250 ms, last peer PID and elapsed tenths of a second. Includes timeouts. Intervals can overlap. |

The [sampler](../drivers/coral_ipc_sample.h) prefers a linked special reply when scanning waiting threads and takes no message payloads. Sampling can miss short calls, unlinked asynchronous work or colliding thread slots. A workqueue hint, a receiver name or one slow sample alone does not establish a bottleneck.

### Launch trace

From [run 105](gallery.md#inside-springboard-startup--run-105), the Data profiles show an extra page while SpringBoard is present. After 42 observer seconds the [sampler](../drivers/coral_startup.h) alternates every three samples between the regular view and the launch trace. This also works before the first presentation. The bar overlay still retires on a different frame.

| Field | How to read it |
| --- | --- |
| `SB BB …S F` | Process IDs, observer seconds and completed presentations. Host time starts earlier at fastboot acceptance. |
| `V DM PL X` | Four [pre-launchd file checks](../user/stage.c), followed by Data Migrator PID, oldest sampled wrapper PID and wrapper exits. The digits describe the pending migrate file, mobile migration preference, mobile DataMigration preference and root migration preference in order. 0 means missing, 1 empty, 2 nonempty, 3 another error or file type. The check reads metadata only. |
| `OPEN A E F` | Distinct app, extension and framework plug-in manifests opened by LaunchServices or installd in the [24B156 inventory](../tools/migration_ids.py). |
| `DB O P M D` | [LaunchServices](../drivers/coral_apfs_sample.h) read-opens of names ending in `.csstore`, the subset before the first observed create or replacement, missing lookups and successful removals. Counts cover all matching names. |
| `SAVE MI IX E` | Successful replacements, the subsets concurrent with recent open reply routes from installd and installcoordinationd to that lsd, then recorded errors. The overlap window is 60 seconds. A simultaneous call need not have caused a save. |
| `LS`, `TOP`, `SB U K` | The selected lsd, highest observed task rate and SpringBoard. User and kernel CPU are percentages of one core across all threads. The final XB and PK values are task CPU rates. |
| `UL T O`, `OP W D N` | Longest sampled installation or wrapper user-lock wait so far. Thread, owner if known, operation, whole seconds since descheduling, remaining deadline at observation and sample tick. A dash means no finite deadline was recorded. Until a match, these rows show MI and IX waits. |
| `RW`, `RET BR BL`, `PAC GA LD`, `RC JS SB` | Shown in place of `XB PK IX B` and the three `PL` rows while no migration wrapper runs. See the [cache rewrite](#shared-cache-without-pointer-authentication). |
| `XB PK IX B` | SplashBoard, passd and installcoordinationd PIDs. Wrapper bundle open flags are 1 for PassbookDataMigrator and 2 for SpringBoard, combined across the boot. |
| `MI LS`, `IX LS`, `PL MI/IX/XB/PK/SB`, `SB BB` | [Matched special-reply receives](../drivers/coral_ipc_sample.h) by caller and peer. The three counts are total, timed out and other non-success results. M is the longest observed duration in whole milliseconds. These include previous process lifetimes. Pending calls and asynchronous work can be absent. |
| `MAIN Q N E A` | [SpringBoard sampler](../user/launch.m) flags in hex. 1 for a main-thread constructor, 2 for a launch-finished notification, 4 for active, 8 for a shared-cache range. From run 106, 0x10 means the first entry is the program counter. Q counts main-queue callbacks, N identifies a background sample within that PID, E is the thread-state result. A gives seconds since publication when space permits. |
| `MAIN RUN T` or `H C P W` | The kernel found the identified main thread without a wait flag, or recorded a wait hint, syscall, linked peer and age in seconds. RUN includes runnable threads. The lower SB line can describe a different thread. |

The six numbered lines hold up to 18 shared-cache instruction indices. Each line starts with its row number, then three eight-digit hex fields. For the matching cache, add four times the index to its unslid base. Ignore empty padding. A saved return address usually points one instruction beyond the call. The [stack reader](../user/launch.m) walks a running thread and can return a partial chain. Match N and PID before counting fresh samples. The thread-state reader and the kernel wait sampler run independently.

The [history buffer](../drivers/coral_history.h) retains 128 formatted pages. A matching exit pins the prior sample for the first SpringBoard exit and first abnormal wrapper exit. During the [existing 20-second return interval](../patches/0041-correlate-startup.patch), the report stays up for eight seconds, then each saved page appears for six seconds. An absent match falls back to the latest sample. `SB NO CHECKINS` combines the earlier page with a classification of the later watchdog exit description. The pages disappear on reset.

### SpringBoard CPU accounting

The [main thread](../user/launch.m) reports its identity before starting the background sampler. The [kernel](../drivers/coral_ipc_sample.h) checks that identity and reads XNU's thread CPU and runnable clocks without waiting for the scheduler lock. The [trace view](../drivers/coral_history.h) uses six installation rows when there is no active wrapper. If installer history also needs those rows the views alternate. The clock starts at attachment to each new SpringBoard task. A task change resets the readings. Eight distinct launches have separate storage.

| Row | Denominator and interpretation |
| --- | --- |
| `CPU …S SAMPLE …S` | Elapsed and classified time. One in four successful scan intervals receives detailed accounting. Gaps can make a window longer than two seconds. |
| `SBK` and `MTK` | Percent of classified kernel CPU for all SpringBoard threads and for the main thread respectively. E is a successful software instruction handler, S a supervisor call, V a user instruction or data abort and O everything else. O includes unclassified interrupted work and displaced thread tags. V alone does not establish a storage read. |
| `MAIN U K R W` | Percent of elapsed wall time in user code, kernel code, runnable off CPU and non-runnable. A dash indicates missing or inconsistent clocks. W includes idle waits. R rounds to the nearest percent. |
| `MT K ON OFF` | Kernel share of the main thread's CPU during the classified windows and the remaining CPU from the independent XNU ledger. Workloads differ across windows. |
| `EMU K/S SB MT` | Thousands of successful software instruction returns per sampled second for the process and for the main thread. The main thread is included in the process count. |

The [accounting hooks](../patches/0043-account-springboard-cpu.patch) consume the existing XNU time differences at user transitions and context switches. [Per-CPU counters](../drivers/coral_account.h) retain no task pointers. An attributed interval includes trap handling and associated kernel work through return or deschedule. It cannot isolate the cost of a particular instruction. The sampler's own overhead, interrupted work, incomplete windows and rounding also affect these numbers. Percentages can sum to 99 or 101.

### Reading a return after the bar

[Run 94](hardware.md#springboard-watchdog-panic-on-the-pixel) captured the earlier layout. The [terminal report](../drivers/coral_return_view.h) on the [physical Pixel](photos/ufs-panic-105.png) groups the cause, UI, migration, thermal service, clocks and storage. The amber reason stays below the area often cropped by the camera. The panicked task can be the reporter. In run 94 watchdogd reported an expired SpringBoard check-in.

* `RET` gives the instruction index of the call to `loader_return` relative to the matching kernel's `__TEXT` base. Use the symbol containing `__TEXT + 4 × index` in that same build. `NA` means the address did not pass the range checks. `P` means XNU reported an active panic, `R` means it did not. The two sizes are the text examined and the total valid buffer span, rounded up to KiB. A missing or invalid header can leave both sizes at zero.
* The first `SB` line identifies the first observed SpringBoard exit. A second line records the latest distinct one. `R` gives a return status, `S` a signal and `N` the [exit namespace](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/bsd/sys/reason.h#L145-L177). `N1 J3` would indicate a vnode-related Jetsam exit. `N32 BLS` identifies BacklightServices. Only explicit display-mode watchdog text in that namespace produces `CB DM` or `CB DM SI`. The observer retains no description text.
* `DM X`, `PL X` and `BAD` are cumulative Data Migrator exits, wrapper exits and failed wrapper exits. The report shows the latest migrator exit and first failed wrapper. A matched kill has priority over the longest single continuous wrapper observation. An exit alone cannot certify migration success.
* While the startup bar is visible, a trace can show `PL411 1930S CPU41.7S`. This example means the oldest sampled wrapper was present for 1,930 seconds and accumulated 41.7 seconds of task CPU time. A sample gap or a new process identity starts a new observation. A wrapper can run several plug-ins. Low CPU can also reflect scheduling or work delegated to a different service.
* `TM` shows the first and most recent thermalmonitord exits. Times on exit rows use the startup observer's clock. `EXIT HID` gives the number of channels with successful copies in the 30 seconds before the latest exit. `T` counts those whose latest recipient was the exiting PID. `NOW` uses the later sample. A list of missing sensors takes priority, with the combined mask from all reports and exit counts marked `X` and `T`. Successful delivery by itself cannot prove acceptance by the daemon. The two hex groups show published, opened and copied masks for products 0–15 and 16–25.
* `RAMFS` and `AVAIL` show aggregate file pages across RAM mounts and XNU's available pages in MiB. `HI` and `LO` are independent extrema at the two-second sampling interval. These figures exclude RAMFS metadata from the file count and can miss short pressure spikes. Ancillary service errors take priority in this area.
* `BELOW MAX` reports the fraction of valid sampled requests below the highest table entry in each CPU domain. It does not measure executed cycles. Native reports use `LO` for the same percentages. They also show the three requested frequencies in MHz, skin in °C and the wired ceiling in mA, or the relevant error codes.

The [loader](../loader/adt.c) supplies a [512 KiB panic area](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/arch/arm64/boot/src/conventions.h#L30-L38). [XNU records the length of the text](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/osfmk/arm/model_dep.c#L737-L811) before adding a compressed stack snapshot. The previous code discarded the entire description when the combined size exceeded 256 KiB. The [return path](../patches/0033-return-report.patch) now checks the header, cursor and stack boundary and limits the scan to the text. If XNU has yet to finalize the text length, it examines at most the first 4 KiB. The watchdog separately retains a fixed label when it invokes a panic. Its deadlines and reset behavior are unchanged.

Run 93 used [the direct UFS arguments](../loader/adt.c) with `coral_dsu=1` and `coral_reset_after=0`. That path enables reset on exit and returns before scheduling any restart timer. Android also reported `watchdog` after the deliberate timed restart in [run 03](hardware.md#2026-12-26--xnu-tests-0305). That string alone cannot identify an iOS service. No panic buffer or return call site was recovered from run 93.

### Checking UFS data on Arm

In run 89 at 169 seconds, verification accounted for 68% of the 45.2 seconds spent holding the disk lock. Hardware waits accounted for 16%. This identifies an early cost. It does not explain the time spent on the later progress bar.

The [selector](../drivers/coral_dsu_digest.h) enables the [XNU Arm provider](../drivers/coral_dsu_sha2.h) only for full 64 KiB groups after the queue comparison succeeds and all eight cores report SHA2 capability. A missing, unsupported or invalid core keeps the original provider. Metadata checks and kernel-wide defaults are unchanged.

The first four eligible groups have to match the same pinned digest with both providers. After that, `SHA ARM` replaces `HASH` on the console. Every later group still needs a full digest match before publication. A mismatch fails the read. The linked-kernel check inspects calls from both paths, timer placement, instruction support and vector saves. The [host model](../tests/ufs_queue.c) tests selection, fallback and failures.

On Apple Silicon, run `bash lab/verify-digest.sh` after preparing the pinned XNU tree. The [test](../tests/dsu_digest.c) compares both providers with CommonCrypto for 960 size and alignment combinations and times synthetic groups. It removes its temporary objects on exit. These are Mac measurements. Compare the Pixel's own `IO TIME`, digest share, fill count and time to first frame at equivalent milestones.

### Standalone performance check

`bash lab/phone-dsu.sh bench` builds a temporary Pixel 4 XL diagnostic. The command only builds and verifies the image. It requires the local 24B156 system disk and an archived read trace. Set `CORAL_BENCH_TRACE` to choose a compatible private trace. The generated header contains page numbers and one expected output digest. The [generator](../tools/bench_trace.py) rejects unaligned requests and workloads outside its size bounds. No VM runs.

On the Pixel, the test process stays PID 1 after checking the three volumes and 15 files. It never executes Apple launchd. Two processes append 4 KiB records to the same RAM file. PID 1 reads all 32 MiB back, checks order within each stream and removes the file. The two acquisition timers sum time across callers, including uncontested acquisitions. Their sum can exceed elapsed wall time.

The [disk test](../drivers/coral_dsu_bench.h) reserves the larger cache once, measures the allocation separately and runs the same workload four times. Read A uses 4 MiB direct mapping. Read B uses 1 GiB with eight ways. Each starts cold. The order A, B, B, A checks whether the direction changes as the phone warms. The 64 staging slots remain separate. On verified consumption the [cache](../drivers/coral_dsu_wide.h) exchanges buffer pointers with an unpinned victim. Every 64 KiB fill must match its digest before publication. A second check over all ordered 4 KiB outputs runs outside the timed section. A pass requires both the expected fill count and the full output digest.

The result screen gives milliseconds and fills per pass. The aggregate row gives milliseconds in controller wait, verification and DMA clearing. The depth sweep is in microseconds per group and excludes comparison. RAM times are microseconds. Die and cell readings are tenths of a degree. Skin is hundredths of a degree, with the peak, raw ADC code, error, number of samples and throttle mask. PID 1 requests a restart after showing the result for 25 seconds. A separate kernel callback is scheduled for 180 seconds. Both depend on kernel execution.

## A start that hung on Bluetooth

Runs 117, 120 and 132 stopped before the first real screen, with idle processors. [`phone-usb stacks`](../tools/phone_usb.c) showed the chain in run 132: SpringBoard's main thread waits for chronod's list of widgets, chronod asks bluetoothd whether an app has a Bluetooth device, and there is no bluetoothd. It quits without a controller. A question sent at the wrong moment stays with launchd. The RAM overlay that switches off PowerLog and watchdogd then listed `com.apple.bluetoothd` too, until 2026-12-29, when this port got a Bluetooth driver. The controller has its firmware before SpringBoard starts, so that bluetoothd finds it. If the controller fails twice, this hang can come back: `coral_bt=0` does not help then, only the overlay does.
