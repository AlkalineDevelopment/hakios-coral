# Measuring startup on Pixel 4 XL

[Run 109](hardware.md#2026-12-29--run-109--interactive-springboard) reached the iOS 27.2.1 Lock Screen about 50 seconds after fastboot acceptance. A manual swipe opened SpringBoard by 67 seconds. The phone reused Data with the temporary watchdog comparison. These times include the wait for a person to swipe and do not measure first-time migration.

## What accounts for the long wait?

**The repeated SpringBoard failure can be investigated on existing Data.** On [the same 24B156 image](gallery.md#springboard-on-reused-data--runs-103-and-104), the time to the first captured watchdog panic fell from 2,859.3 to 268.1 seconds after reusing Data. Run 104 recorded zero wrapper exits and zero presentations. This is a shorter route to the failure, with no evidence of an interactive screen. Keep this volume for the SpringBoard investigation.

### Where the 44 minutes went

Times below are first camera observations from fastboot acceptance on [run 103](hardware.md#2026-12-29--run-103--reopening-data). They partition elapsed time. A wrapper can host several plug-ins concurrently.

| Interval | Duration | Evidence |
| --- | ---: | --- |
| 0–79 s | 1 min 19 s | Startup bar by 73 s, first observed migration wrapper near 79 s. |
| 79–1,514 s | 23 min 55 s | LaunchServices registration and initial database saves. The wrapper itself used 0.9 CPU seconds in 1,431 s. |
| 1,514–2,283 s | 12 min 49 s | System app installation, other migration work and repeated database replacements. Second clean wrapper exit. |
| 2,283–2,648 s | 6 min 5 s | SpringBoard and other migration bundles, repeated SplashBoard calls and the first recorded wrapper failure. |
| 2,648–2,671 s | 23 s | More wrappers ran. Last bar sample followed by darkness. |
| 2,671–2,859 s | 3 min 8 s | The phone reported two SpringBoard watchdog kills and then a panic. |

From 139.3 to 1,484.3 s, 245 of 266 distinct readable samples showed LaunchServices using at least one core. Its median was 135.5%, with 99.1% of the summed sample rates on performance cores. System and Data controller time grew by 4.1 and 9.0 seconds across those 1,345 seconds. These are sampled task rates and overlapping controller times. They cannot measure time inside one registration function.

[Run 94](hardware.md#springboard-watchdog-panic-on-the-pixel) ended in a SpringBoard watchdog panic at 5,454 seconds. During a 597-second interval late in that run, the screen gained one presentation. The watchdog gained 59 beats. XNU verified another 858 groups and held its storage lock for approximately half a second more. The disk cannot explain most of that interval. Removing every read instruction in that interval would still leave the unanswered question of what the client was waiting for.

[Run 95](hardware.md#2026-12-28--run-95--short-ufs-performance-trace) observed 0.3 seconds of CPU time for a migration wrapper over 78 seconds. That counts only this task. [Run 102](hardware.md#2026-12-29--run-102--writable-apfs-data) added [service measurements](dsu.md#service-counters-below-the-bar). At 219 seconds the wrapper was waiting. LaunchServices used 171% of one core in the sampled interval. Over the next 86 seconds the number of distinct extension manifests opened by LaunchServices or installd grew from 7 to 70 while wrapper CPU remained at 0.3 seconds. A quiet wrapper can coexist with ongoing registration work.

## APFS writeback on the phone

[Run 102](hardware.md#2026-12-29--run-102--writable-apfs-data) created a new Data volume. [Run 103](hardware.md#2026-12-29--run-103--reopening-data) reopened it with a [corrected buffer mapping](dsu.md#file-writeback). The linked driver passed protection 1 to `buf_map_range_with_prot` on device writes and 3 on reads. Flushes and write bounds stayed in place.

| First observation | 102 time (s) | 103 time (s) | 102 writes (MiB) | 103 writes (MiB) | 102 Data queue (s) | 103 Data queue (s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Startup bar | 85.5 | 73.0 | 856 | 17 | 4.6 | 0.6 |
| [264 app manifests](gallery.md#apfs-writeback--runs-102-and-103) | 163.8 | 139.3 | 1,690 | 77 | 28.7 | 8.4 |
| 19 extension manifests | 249.2 | 215.6 | 4,023 | 138 | 59.0 | 12.9 |
| 70 extension manifests | 305.5 | 270.8 | 5,630 | 205 | 82.2 | 13.4 |
| 110 extension manifests | 335.6 | 307.9 | 8,245 | 223 | 95.0 | 13.6 |
| 162 extension manifests | 598.6 | 558.9 | 35,244 | 260 | 223.8 | 14.4 |
| 275 extension manifests | 765.2 | 711.5 | 52,621 | 274 | 305.7 | 14.9 |

The 19 to 70 interval is especially useful. Writes fell from 1,607 to 67 MiB and controller time fell from 23.2 to 0.5 seconds. The interval still took about 56 seconds on both boots. Each of the 12 visible service samples in this interval on run 103 showed LaunchServices using at least one core. The migration wrapper stayed at 0.4 CPU seconds.

Between 110 and 162 extension opens, queue occupancy fell from 128.8 to 0.8 seconds and elapsed time fell from 263 to 251 seconds. Of 51 different readable samples on run 103, 47 showed LaunchServices using at least 100% of one core. The median was 151%. The performance cluster accounted for over 99% of its sampled CPU use. Only one slow linked reply was recorded for LaunchServices by the end of the interval, a 0.3-second receive linked to the container manager. The probe misses short calls, other kinds of waits and activity between samples.

The counters include repeated transfers since boot. Controller time includes reads, writes and flushes, and can overlap CPU work. The 264-app samples both show 6,173 KiB of ordinary writes by LaunchServices. An open does not establish that registration succeeded. Reusing a partially populated volume also changes the workload. These observations cannot isolate the mapping change or predict total startup time.

### Sustained writes after 275 extension opens

The strongest comparison starts when the total number of matched opens first held steady after 275 extensions. This excludes initial volume creation and most of the difference in early reads. Both camera windows span 256.9 seconds at the precision of the log. Values below are changes within the window.

| Pixel observation | Run 102, 771.3–1,028.2 s | Run 103, 717.5–974.4 s |
| --- | ---: | ---: |
| Ordinary writes by LaunchServices | 7,494 KiB | 7,439 KiB |
| All writes on the Data device | 27,443 MiB | 25 MiB |
| Completed storage flushes | 336 | 274 |
| Controller time for Data | 129.4 s | 0.6 s |
| Controller time for System | 0.3 s | 0.3 s |
| Median LaunchServices CPU, 52 distinct samples each | 139.5% | 145.5% |

The [two phone screens](gallery.md#apfs-writeback--runs-102-and-103) show cumulative totals at about 1,030 seconds. The sustained high write rate disappeared. LaunchServices still ran on the performance cores. Its ordinary writes measure only one process and exclude memory-mapped changes, so dividing the first two rows would give a misleading write amplification factor.

### Reading a stationary extension count

Through run 104 the [inventory](../tools/migration_ids.py) covered 264 apps, 275 plug-ins inside those apps and 326 built-in ExtensionKit bundles. It omitted framework plug-ins. Run 105 adds a separate counter for them and keeps the original app and extension totals comparable. The [observer](../drivers/coral_migration_watch.h) counts the first open of each tracked manifest by either service. It cannot show which 275 entries were opened.

The local 24B156 InstalledContentLibrary gives a reason to expect a gap. The built-in enumeration in `ICLWorkspace` passes option 2 to `MILaunchServicesDatabaseGatherer`. Its scan mask is `0x8fa`. In `MIFilesystemScanner`, bit 4 enables the framework scan and bit 11 enables the subsequent ExtensionKit scan. The former checks both `PlugIns` and `Extensions` under frameworks. Applying the same bundle checks as the inventory found 330 and 4 additional eligible bundles respectively under System's public and private frameworks. Eligibility does not establish which bundles iOS selected.

On run 103 the interval from 275 to 276 distinct extension manifests lasted 429.6 seconds. LaunchServices used at least one core in 82 of 86 distinct readable samples. System and Data controller times grew by 0.5 and 1.1 seconds respectively. During the first part of the gap, from 717.5 to 902.2 seconds, the counts held at `A264 E275 N3705` while ordinary LaunchServices writes rose from 12,232 to 19,671 KiB. All 601 tracked extensions had been opened by 1,484.3 seconds. The trace cannot assign the gap to a particular registration call.

### After the first database save

Between 1,518.4 and 2,016.2 seconds on [run 103](hardware.md#2026-12-29--run-103--reopening-data), wrapper 715 gained 122.9 CPU seconds in 497.8 seconds of elapsed time. LaunchServices wrote another 509,324 KiB and the observer counted 50 more database creates and 50 more replacements. Multiple saves can concern the same app. Data writes grew by 1,822 MiB and the driver completed 14,480 flushes. The [APFS commit path](https://github.com/oosexgang/hakios-xnu-kernel/blob/af2c28996adea7dabcc63fe323a8170e1e8b9dd3/fs/apfs/apfs_w.c#L1284-L1314) flushes around a checkpoint superblock. Data held the controller for another 72.3 seconds and System for 7.8 seconds. CPU activity and storage can overlap.

The [next long wait](photos/ufs-install-wait-103.png) showed syscall 515, `ulock_wait`. In the local 24B156 SystemAppMigrator the installation group has a deadline of 40 seconds times the number of pending installations. Its libdispatch group wait can reach this syscall. The last observed wait age was 117 seconds. The following sample showed a receive linked to PID 726. No stack, pending count or timeout result was captured, so the duration cannot identify the caller.

The [two photos](gallery.md#springboard-migration--runs-94-and-103) compare the same [wrapper exit counter](../drivers/coral_startup.h). Run 94 still had one exit at 4,479 XNU seconds. Run 103 had two clean exits by 2,283.1 seconds from fastboot acceptance. Both the software and Data state changed between runs. This establishes earlier progress by count. It cannot isolate the effect of a single change or predict the first interactive frame.

### Launch images and the wrapper exit

Wrapper 1118 opened SpringBoard's migration bundle at 2,289.2 seconds. The last bundle label later changed to Passbook. The phone recorded repeated receives linked to SplashBoard PID 1127 including 4.8 and 9.8 seconds. The [selected semaphore wait](photos/ufs-splash-wait-103.png) reached 297 seconds. The selected wait changed by 2,628.4 seconds. A wrapper can do all three things on different threads.

The local 24B156 SpringBoard migrator calls a launch-image capture routine and allows 300 seconds for completion. The 297-second sample is consistent with that deadline. It does not identify the semaphore. The same build lists a 60-second timeout for the ordered Passbook plug-in and runs the SpringBoard plug-in concurrently. The coordinator can defer action while another plug-in runs. No single 360-second SpringBoard timeout was found.

The [wrapper kill](photos/ufs-worker-exit-103.png) at 2,648.4 seconds matched Data Migrator 120, signal 9, namespace 2. The [later SpringBoard kills](photos/ufs-panic-103.png) had namespace 20, the watchdog. The second failure recurred twice without a recorded wrapper exit. Skipping launch images or removing Passbook would leave that second failure unexplained.

### SpringBoard before the first frame

[Run 105](hardware.md#2026-12-29--run-105--springboard-launch-trace) used the same Data again. The first visible trace showed a nonempty mobile migration preference and [one store opened for reading](photos/ufs-trace-open-105.png) before any observed store create or replacement. The final counts were five opens, two removals, two replacements and zero tracked save errors. The app, extension and framework counters stayed at zero. This is evidence of persisted state. Neither the preference contents nor individual registration results were read.

| SpringBoard PID | Evidence from the matching 24B156 shared cache |
| --- | --- |
| 34 | [Icon folder localization](photos/ufs-trace-folders-105.png) reached SpringBoardHome's `SBHIconStateUnarchiver`, UIKit, UTType and the LaunchServices localized-string record. At observer second 120 the selected Live Activities reply was 39 seconds old, while the main thread had no wait flag. The [first exit message](photos/ufs-trace-checkin-105.png) reported no successful check-ins. |
| 254 | [Application list load](photos/ufs-trace-record-105.png) showed FrontBoard reading an app's short version via an LSRecord getter. The main thread was in `ulock_wait2` with a displayed age of zero seconds. It had no wait flag 14 seconds later. No continuous 14-second wait was measured. |
| 332 | CoverSheet gesture defaults queried a device property. Later the [last stack](photos/ufs-trace-last-105.png) showed UIKit resizing subviews and setting frames through QuartzCore. The presentation count was still zero. |

The application list stack has three checkable call sites in the unslid 24B156 cache. `FBSApplicationLibrary` calls `dispatch_apply` at `0x1a8dac7fc`. The application info initializer calls the short-version getter at `0x1a8d5cd18`. The LaunchServices record getter calls the recursive lock at `0x186ce7b84`. A single short lock sample during a parallel load cannot establish a deadlock.

Across the three PIDs the [new trace](dsu.md#launch-trace) recorded 135 completed SpringBoard-to-backboardd special-reply receives, zero Mach timeouts, zero other receive errors and a maximum of 91 ms. A pending reply would be outside that total. No published sample showed the main-queue callback, launch-finished notification or active notification. Sampling runs on a separate queue. For example, sample 11 persisted across 23 seconds of changing task rates. Treat a repeated sample number as the same stack.

| PID | Distinct readable observer intervals | Distinct stack sample numbers | Median CPU as % of one core | Median kernel share of CPU |
| ---: | ---: | ---: | ---: | ---: |
| 34 | 17 | 8 | 101% | 63.2% |
| 254 | 3 | 2 | 206% | 60.7% |
| 332 | 10 | 5 | 166.5% | 60.8% |
| All | 30 | 15 | 107.5% | 61.4% |

The [task sampler](../drivers/coral_migration_watch.h) takes differences in XNU's per-task user and system times across consecutive observations. Count each displayed PID and observer second once, including the last retained page. Compute `U + K` and `K / (U + K)` from the rounded rates before taking each median. All 30 readable intervals had K above U. The eight intervals with a different task in the top row also showed a high kernel share for that other task, with a median of 62.8%. This makes a common execution cost worth examining. These are CPU shares across threads, with gaps between samples. They cannot apportion elapsed startup time or identify which kernel operations ran.

<details>
<summary>SpringBoard readings used for the medians</summary>

Each entry gives the observer second, user percentage and kernel percentage in that order. The final entry came from the saved page. A replay of second 120 was excluded.

| PID | Observer second / U / K |
| ---: | --- |
| 34 | `42/41/72` `44/48/83` `46/50/81` `55/28/54` `57/30/55` `59/28/48` `73/75/118` `75/56/87` `77/43/66` `85/26/45` `87/33/57` `89/39/66` `98/34/56` `100/35/59` `106/36/57` `117/37/64` `120/38/68` |
| 254 | `151/95/145` `165/32/50` `176/81/125` |
| 332 | `189/66/101` `191/37/58` `193/85/127` `218/25/40` `221/77/119` `223/76/116` `231/61/91` `233/38/61` `235/65/101` `239/73/114` |

</details>

### Did the four new measurements cause the early panic?

The phone had already reproduced the early panic in run 104. The hashes of its kernel, APFS boot stage, ARM64 Image and fastboot package all matched run 103. The four additions in [4eefff7](https://github.com/AlkalineDevelopment/hakios-coral/commit/4eefff7) instrumented LaunchServices reuse, installation waits, launch images and SpringBoard exits for run 105. They did not extend any service deadline.

| Run | First captured panic after fastboot | SpringBoard kills, observer seconds | Panic, observer seconds | First kill to panic |
| --- | ---: | ---: | ---: | ---: |
| [103](photos/ufs-panic-103.png) | 47 min 39.3 s | 2,713 and 2,774 | 2,833 | 120 s |
| [104](photos/ufs-panic-104.png) | 4 min 28.1 s | 123 and 183 | 242 | 119 s |
| [105](photos/ufs-panic-105.png) | 4 min 25.5 s | 121 and 181 | 239 | 118 s |

Use one clock for each subtraction. The repeated boot removed 43 min 11.2 s before the first recorded panic. The two SpringBoard kills stayed about one minute apart. On the last two boots the report showed 23 heartbeats. The [explicit service expiry](../drivers/coral_watchdog.h#L181-L189) and a [lost daemon heartbeat](../drivers/coral_watchdog.h#L46-L60) take different paths. Only the first one matches these reports. Data reuse explains the shorter path to the failure. It does not establish that reading an old file killed SpringBoard or prove every migration plug-in succeeded.

### Identifying kernel work

Six of the 15 distinct run 105 stack samples began just after an instruction handled by the port's software compatibility path. Four began after a supervisor call. These are leads only. The old sampler could use a return address when the current program counter fell outside the shared cache, and [XNU briefly stops the thread for a state read](https://github.com/apple-oss-distributions/xnu/blob/xnu-12377.121.6/osfmk/kern/thread_act.c#L849-L864). A delayed sample can appear on several pages.

The linked run 105 kernel continued to update two shared debug counters after they finished logging. [The change](../patches/0042-bound-exception-logging.patch) stops writes after the 16 initial exception messages and after each instruction category's final logging milestone. The linked code branches around both updates at steady state. This saves shared writes. The time saved on the Pixel has not been isolated.

The [CPU trace](dsu.md#springboard-cpu-accounting) measures the main thread independently of stack delivery. Compare its wall time running, queued and waiting before attributing a delay to any kernel path. The [Mi 9 comparison](comparison.md#assembled-kernels-and-the-watchdog) separates common XNU behavior from the board and launch profile.

### Kernel time on the first Setup screen

[Run 106](hardware.md#2026-12-29--run-106--first-setup-controls) followed one SpringBoard process through the previous two kill times. At the [last trace](photos/ufs-cpu-106.png) its main thread had been observed for 168 seconds, with 41 seconds of detailed windows. These counters are cumulative from attachment. The clocks include launch work before the diagnostic pages became visible.

| Measurement | Physical reading |
| --- | --- |
| Main thread, percent of elapsed time | 27% user, 34% kernel, 0% runnable off CPU at display precision, 39% non-runnable |
| Kernel share of main-thread CPU | 57% during detailed windows, 55% outside them |
| Main thread, percent of sampled kernel CPU | 94% software instruction path, 2% supervisor calls, 4% VM aborts, 0% other |
| Process, percent of sampled kernel CPU | 90% software instruction path, 6% supervisor calls, 3% VM aborts, 0% other |
| Successful software instruction returns per sampled second | About 2.406 million across SpringBoard, including 1.475 million on the main thread |

The common instruction path accounts for most of the sampled kernel CPU. It emulates arm64e pointer authentication. Run 109 included the [shared-cache rewrite](dsu.md#shared-cache-without-pointer-authentication) alongside storage and display changes, so its timing cannot isolate the effect of the rewrite. The main thread also spent about 66 seconds non-runnable. No evidence assigns all of those waits to a single service. The last stack, sample 20, was 77 seconds old. Its preferences call chain cannot explain that whole interval. The next camera frame displayed [Setup controls](photos/ufs-setup-controls-106.png).

This run changed the watchdog profile, logging and instrumentation together. It establishes that the original process lived long enough to reach a frame under this combination. It cannot isolate the logging speedup, prove successful supervised startup or extrapolate the main-thread percentages to the earlier 44-minute registration pass.

## Real cache and lock measurements

The cache-size suggestions in the Coral performance notes were tested against seven archived A76 read streams. The table gives percent fewer 64 KiB fills relative to a cold, direct-mapped 4 MiB cache. The last column uses a different workload, the 63,989 lookups at 161 seconds in run 95. That comparison used a 4 MiB real cache plus simulated tags on the Pixel. It measures repeat reads, not elapsed time.

| Capacity | Direct, archive | Four ways, archive | Eight ways, archive | Eight ways, run 95 |
| ---: | ---: | ---: | ---: | ---: |
| 4 MiB | 0% | 0.47% | 0.53% | 0.98% |
| 16 MiB | 1.67% | 1.97% | 2.02% | 4.23% |
| 32 MiB | 2.51% | 2.94% | 2.93% | 5.88% |
| 64 MiB | 3.53% | 4.07% | 4.17% | 7.58% |
| 128 MiB | 4.68% | 5.25% | 5.36% | 9.34% |
| 256 MiB | 6.48% | 6.81% | 6.74% | 11.77% |
| 512 MiB | 8.82% | 9.48% | 9.71% | 15.66% |
| 1 GiB | 11.33% | 13.11% | 13.52% | 19.90% |

The [replay tool](../tools/cache_replay.py) can validate the returned bytes against the source disk. A synthetic stride of 64 groups exposed direct-mapped conflicts. Real traces showed more benefit from capacity. The physical [run 96](hardware.md#2026-12-28--run-96--physical-cache-replay) and [run 97](hardware.md#2026-12-28--run-97--charger-readback-and-second-cache-comparison) used actual data buffers. On each boot the Pixel replayed the same 276,316-page stream in A, B, B, A order. All eight ordered output digests matched.

| Physical cache | Mean of four passes | Fills per pass | Available before apps in run 97 |
| --- | ---: | ---: | ---: |
| A · 4 MiB direct | 12.656 s | 25,107 | 5,002 MiB before allocation |
| B · 1 GiB eight-way | 10.779 s | 21,707 | 3,975 MiB after allocation |

**Keep the larger cache for native startup.** Time inside reads fell 14.83%, or 1.877 seconds per pass, with 13.54% fewer fills. Even charging a full allocation to each B pass would leave a 13.02% reduction. This fixed sequence excludes time spent starting services. It gives no estimate for the duration of migration. Run 98 confirmed that the cache was active under iOS. Its [pressure handler](../drivers/coral_dsu_reserve.h) can give the memory back if available memory falls below 768 MiB. That transition was not observed on the phone.

| Candidate | Evidence and decision |
| --- | --- |
| Wider cache | Keep the separate 64 staging slots and promote into eight-way sets after validation. A pinned set keeps its staged data. A failed group invalidates the batch. Protect pending hits by group identity even when slots alias. |
| Queue and SHA | Compare with the same preparation, depth sweep, digest selection and cold cache. The sweep generates 248 commands and verifies 62 reference groups. Four preparation groups precede it. The 31 limit is a ceiling. The serial replay isolates caching. |
| DMA clearing | 731 ms of 46.798 s across four physical passes. Keep the single touched-span clear, ownership checks and timeout quarantine. |
| Storage mutex | Run 95 hit-only p95/p99 acquisition buckets ended at 16.384/65.536 ms. Miss buckets ended at 1.024/32.768 ms. The long tail deserves tracking. The observed late stall had very little disk activity. Defer a separate unlocked hit path until correlated waits justify pinning shared buffers across lock boundaries. |
| Verification overlap | In run 96, 28.289 s of controller wait and 3.986 s of digest work establish the scale of possible overlap. Even hiding all verification would save at most 8.52% in that test. Keep the existing validated publication order. |
| RAM-backed data | Two concurrent writers plus complete readback of 32 MiB took 174 ms on the Pixel. Writer acquisition time summed to 84 ms. Same-file contention is measurable. Check real migration acquisition totals before changing file ordering or bounce buffers. RAM usage and available memory are sampled separately. |
| Persistent data | The Pixel has a dedicated Data volume from run 102. Run 104 reopened it and reached the SpringBoard failure without the long visible migration. Preserve the volume and measure actual store opens. No synthetic success record is required for this comparison. |

## Reference ports

* The [Mi 9 builder](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/darwin/userland/root26-darwin.sh#L311-L343) removes the advertised PerfPowerServices job to avoid a synchronous PowerLog permission wait when the executable is refused. Coral writes a single volatile launchd override and verifies it. An absent execution attempt does not establish whether a client found a dead endpoint. The [Mi 9 display code](https://github.com/not-exyy/hackios-xnu-kernel-cepheus/blob/8205f6261fcad999bb2dd76b24e578662f9b92ca/userland/userland/src/inject.c#L637-L674) describes another synchronous wait involving the EDR notification service. Check actual callers before adding a display service. Keep the watchdog, the fresh migration state and manual swipe.
* [Scion’s S9 measurements](https://github.com/Scion-Project/scion-kernel/blob/00d42ed413d2683aa591f801abf581af106f48d6/docs/ios27/SPEED.md#L107-L141) separate first frames, GPU availability and later background work. The cold 27.3 GPU checkpoint is 121–147 seconds. All cores can remain busy for 16–24 minutes. This is another SoC, OS build and graphics path.
* The [Pixel 4a instructions](https://github.com/lopro104/hakios_device_google_sunfish/blob/6a6de55a0e0fc3019e83b21c87d38a55244b88a6/ios27/BUILDING.md#L155-L161) report a roughly 90-second lock screen with a slower initial creation of a persistent data volume. Coral used fresh RAM data through run 101. Run 102 was the first startup with [writable APFS Data](dsu.md#writable-apfs-data).
* [ProjectMalum’s Pi 5 timeline](https://github.com/Cam396/ProjectMalum/blob/ff707d5a043e8d5df16c6f8c007b765c0ba35eba/docs/BOOT_PROFILE.md#L1-L46) assigns 146 seconds of one macOS run to a late desktop phase. Its useful technique here is separating intervals and measuring worker CPU and wait activity before changing the scheduler. Its desktop daemons and graphics hardware differ from Coral.

## CPU, skin and charging

The phone runs Android TP1A.221005.002.B2 with kernel `4.14.276-g6ef255005cea`. Its normal thermal engine uses `sdm-therm`. The [reported SKIN zone](https://android.googlesource.com/device/google/coral/+/refs/tags/android-13.0.0_r12/thermal_info_config_coral.json#209) is `sdm-therm-monitor`. Both map to PM8150L AMUX_THM2_PU2, channel 0x4e, in [Google's thermal tree](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-thermal.dtsi#169) and the local factory DTB with overlay 10. XNU verifies both references, the ADC route and bus ownership. Conversion follows the [ADC5 driver](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/iio/adc/qcom-spmi-adc5.c#467) and [100 kΩ curve](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/iio/adc/qcom-vadc-common.c#741).

Two standalone runs produced 72 successful readings. Skin was 31.81 °C at the [46-second checkpoint](photos/ufs-skin-98.png) under iOS and 34.58 °C at [99 seconds](photos/ufs-launchservices-98.png). Android samples bracketing the tests were consistent with those values. They were taken at different times. This verifies a working measurement path over the observed range. The phone stayed below the first skin threshold.

The table summarizes [Google's normal-mode policy](https://android.googlesource.com/device/google/coral/+/refs/tags/android-13.0.0_r12/thermal-engine-coral-normal_mode.conf) read from this Pixel, SHA-256 `15bc31b5bbe28904210df3da30ee8368782d81a3a9b397a055b73de255151a69`. The two numbers in the first column are trip and clear temperatures in °C. They refer to **skin**. The separate cell thermistor and the hottest of the 28 die readings can give very different values.

| Trip / clear | Stock action | Native XNU profile |
| --- | --- | --- |
| 39 / 38, 41 / 40, 43 / 42 | Wired charging states 1, 2, 3 | Limit the configured ceiling to 1,800, 900, 450 mA respectively, never raise it |
| 40 / 39, 42 / 41, 44 / 43 | CPU 7 ceilings | 2,131.2, 1,804.8, 1,401.6 MHz respectively |
| 46 / 44, 47 / 46 | Additional CPU 0 and 7 limits, GPU limits | CPUs 0–3 at most 940.8 MHz and CPU 7 at most 1,056 MHz |
| 48 / 47 for CPUs, 48 / 46 for charging | Stronger CPU and GPU limits, charge disable | 672 MHz on CPUs 0–3, 825.6 MHz on CPU 7, stop wired charging |

Skin contributes no direct ceiling on CPUs 4–6. The current [CPU governor](cpu-thermal.md) samples the high skin monitor every second, the three CPU 7 loops and wired charging every two seconds. The graphics clock and wireless charging controllers remain outside this implementation.

The [charger table](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-battery.dtsi#204) specifies 1,850, 925 and 500 mA for [active thermal votes](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/google/google_charger.c#3616). After run 98 the driver gained Google's [25 per thousand reduction](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/google/google_charger.c#558) before division into [50 mA steps](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/google/sm8150_bms.c#927). The raw register values are 36, 18 and 9. A changed value before the write or a failed readback after it prevents a successful result. The [test](../tests/osm.c) exercises both cases and all 256 starting settings. Run 97 showed a 2,000 mA ceiling. [Run 100](photos/ufs-lmh-100.png) already showed 1,800 mA before skin reached 39 °C. This does not establish that the skin controller caused the change. The ceiling differs from both measured draw and the USB input limit.

Google's [cell charging table](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/arch/arm64/boot/dts/google/sm8150-floral-battery.dtsi#154) is a separate control loop. The [battery driver](https://android.googlesource.com/kernel/msm/+/6ef255005ceaae118d35fba8585de7ba1d4d5efb/drivers/power/supply/google/google_battery.c#2677) tracks current, voltage tier, charging state and temperature. The port uses the temperature table and initial voltage tier to reduce the current ceiling or disable charging. It leaves charging voltage, re-enable and wireless charging to Android. The [hardware and host evidence](cpu-thermal.md#verification) are recorded separately.

## What to check next

1. **Keep existing Data.** The two returns in about 4½ minutes reproduce the startup failure. Preserve the previous version and results written by iOS. Leave the watchdog enabled.
2. **Separate CPU from waiting on the main thread.** Compare its own user and kernel time with the whole task. Measure time runnable, running and waiting. If a wait dominates, follow the same thread to its owner or reply peer. If execution dominates, count where the kernel spends that time. The [profile](../coral/ram.config) had the upstream sampling profiler disabled during run 105.
3. **Judge progress by launch events.** Look for the first main-queue callback and launch notification, a successful watchdog check-in, the first presentation, then a visible interactive frame. A layer operation alone proves none of these.
4. **Keep first-start costs separate.** An actual installation or launch-image migration is still needed to assess the new installer deadline and SplashBoard counters under load. The repeat boots provide no such workload. Thermalmonitord exited twice in run 103 and zero times in both repeats. Its restarts cannot account for the repeated SpringBoard failure.
