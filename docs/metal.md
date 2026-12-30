# The Metal plug-in

iOS draws with this plug-in on the Pixel 4 XL. The first image that carried it, in [run 109](gallery.md#interactive-home-screen--run-109), still used software rendering, because the [GPU driver](gpu-port.md) stopped at `GPU E5 COMMAND DB` before it could advertise the plug-in.

iOS asks for a Metal plug-in by name. This port uses HakiosMetal from the Mi 9 Cepheus tree, which compiles Apple's shaders for the Adreno 640 itself.

```sh
brew install bison flex llvm llvm@21 lld meson ninja openssl@3 python@3.12
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
bash lab/metal.sh build
bash lab/metal.sh test
bash lab/phone-dsu.sh data-trace        # CORAL_GPU=0 leaves the GPU and the plug-in out
```

The first build fetches the pinned Cepheus commit, Mesa 25.0.7 and four Python packages, all with fixed hashes. Results go to `artifacts/metal` in the lab. Two labs at different paths gave the same bytes for every file.

## The bundle

| | |
| --- | --- |
| `HakiosMetal` | 8.2 MB, arm64e, signed ad hoc. `pacstrip` rewrote every pointer authentication instruction that would trap here. None is left, and nothing else this processor lacks |
| `share/hakios-metal-cache` | 564 shaders compiled on the Mac, 3.8 MB |
| Metal's own symbols | Every import resolves in the 24B156 shared cache |

[`patches/metal`](../patches/metal) changes the plug-in:

| Patch | Why |
| --- | --- |
| 0001 | Builds with Apple's current C++ library. The list of programs comes from this port |
| 0002 | A pointer that can be null. The Setup greeting draws its letters with one and was refused. Pointers stepped through a loop of several blocks kept their first value, silently |
| 0003 | A sum over each file in the shader cache. Without it a file cut off by a restart would be run by the GPU at every boot |
| 0004 | The sweep compiles fragment functions as pipelines do, so its output can seed the cache |
| 0005 | Reports the first 240 finished command buffers, see below |
| 0006 | Render targets and framebuffer reads that depend on function constants, and calls of functions that a pipeline did not link because it cannot reach them. RenderBox draws SwiftUI with these |

## Shaders of 24B156

[`tools/metal_sweep.py`](../tools/metal_sweep.py) compiles the libraries from the mounted restore. The build stops if a vertex or fragment function of QuartzCore is refused.

| Library | Vertex | Fragment | Kernel | Refused |
| --- | --- | --- | --- | --- |
| QuartzCore | 39/39 | 156/156 | 8/54 | Tile shaders. This device says it has none |
| SetupAssistantSupportUI | 2/2 | 4/4 | | |
| RenderBox | 24/24 | 49/58 | | Eight need the custom function of their pipeline. `resolve_color_fragment` |
| MercuryPosterExtension | 11/16 | 12/24 | 8/12 | The `tori`, `Ajisai`, `Jurin` and `shippou` posters. Celosia compiles |
| Gradient and dynamic posters | 1/1 | 20/24 | 11/11 | Four VFX functions that need theirs linked |
| Contact and watch face posters | 7/7 | 10/10 | | |
| SiriUICore, MediaCoreUI, PhotosSwiftUICore | 21/21 | 30/30 | 1/1 | |
| VFX | 80/80 | 153/153 | 356/368 | Ray tracing |
| Portrait | 1/1 | 3/3 | 112/123 | Tile shaders |
| CoreImage | | | 60/150 | The uber shaders, through function tables |

"Compiles" means that ir3 made code for this GPU. Whether the picture is right needs the phone. The Mac build of Mesa stops on failed assertions, which the phone's build does not check. Functions that failed one, the `tori` posters among them, would misbehave instead of being refused.

Eight QuartzCore functions take function constants, the uber shaders among them. Those variants are compiled on the phone when CoreAnimation first asks, then kept.

## Delivery

The plug-in is part of the boot image, so nothing has to be copied to the phone first. With `CORAL_GPU=1` the first stage has exactly 16 MiB instead of 4, uncompressed. 2.8 MiB of it are free.

| Limit | Allowed | Used |
| --- | ---: | ---: |
| Unpacked kernel image | 64 MiB. The bootloader puts the image at `80080000` and the device tree at `84500000`, 68.5 MiB later, and the firmware owns what follows from `85700000` | 48.2 MB with the GPU driver |
| Boot partition, compressed | 64 MiB | 23.5 MB |

The largest image that has started on this phone had 47.0 MB (run 33).

Before launchd the stage mounts a RAM filesystem with `MNT_UNION` over `/System/Library/Extensions` and links the bundle there. In 24B156 `getMetalPluginClassForService` calls `stat` on `/System/Library/Extensions/HakiosMetal.bundle` and wants a directory, so it follows the link. There is no Sandbox kext in this kernel, so file modes decide who can read it. The [audit](../tools/pixel_startup.py) reads the files back from the finished image and checks bytes, architecture, signature, modes and owner.

## Who gets a device

| Program | Metal |
| --- | --- |
| `backboardd` | Always |
| `Maps` | Yes. It draws the map and the position with Metal alone. Without a device both stay empty (run 185) |
| `iconservicesagent` | Yes. Drawn in software, half of the icons in Settings came out empty. iOS keeps what it has drawn, so the [first stage](../user/metal_stage.h) puts the store of the old ones aside once |
| `cameracaptured`, `Camera` | Yes. The camera service scales and turns the preview with Metal, and the app draws its controls over it |
| `PosterBoard`, `MercuryPosterExtension` | Not by default |
| `SpringBoard`, `Setup` | Not yet. Their shaders compile, but the Mi 9's list does not include them |
| Everything else | No |

`CORAL_METAL_CLIENTS=PosterBoard,MercuryPosterExtension,Setup` changes the list of one build. An empty value leaves backboardd alone. The loader passes it as `metal_procs`.

A program that is not listed loads the plug-in, which returns nil from `initWithAcceleratorPort:`. In 24B156 the caller, `processPendingCreateIOAccelServiceRequests`, skips a nil device, and `MTLCreateSystemDefaultDevice` then returns nil without a failure report. That is what every program sees today.

## Metal or software

`kern.hakios.coral_metal` is 1 while `IOAcceleratorES` names the plug-in. The [GPU driver](gpu-port.md) sets the names after its test and may take them away later. PID 1 can write 0 to take them away. Nobody can set them from user space.

- The kernel leaves `CA_DISABLE_ASYNCHRONOUS` out of backboardd's environment while the value is 1. It asks at every start, so a backboardd that starts after a withdrawal gets the software setting back.
- Libraries inserted into Apple's programs call `coral_metal_on()` or `coral_metal_for("PosterBoard")` from [`user/metal.h`](../user/metal.h).

A build stops when Metal is not there. The [first stage](../user/metal_stage.h) prints `CORAL METAL ON` and `CORAL METAL REQUIRED`, or it names the broken part and the boot ends. If the GPU driver gives up later, or backboardd dies twice, the phone shows `METAL` with the reason for 20 seconds and restarts.

`CORAL_METAL_FALLBACK=1` builds a phone that goes on with the software renderer instead. Its first stage prints one of these:

| Line | Meaning |
| --- | --- |
| `CORAL METAL ON` | The bundle is in place and the trial file is on Data |
| `CORAL METAL NOT NAMED` | The GPU driver failed or is not built in. Software renderer |
| `CORAL METAL HELD BACK` | The last Metal boot never finished 240 command buffers in backboardd. This boot uses software, the next one tries Metal again |
| `CORAL METAL BUNDLE UNREADABLE`, `CACHE UNAVAILABLE`, `TRIAL UNAVAILABLE` | Metal is withdrawn and the boot goes on in software |
| `CORAL METAL STILL NAMED` | It could not be withdrawn |

The trial file is `/private/var/db/hakios-metal-cache/trial`. PID 1 writes and syncs it, backboardd removes it. A frame that hangs the phone therefore does so once, not at every boot.

## Shader cache

`/private/var/db/hakios-metal-cache` on Data belongs to root with mode 1777. Each user has a private folder inside. File names start with a hash of the compiler, so another build never takes an old file, and backboardd removes files of other builds. A file with a wrong sum, length, owner or mode is compiled again. The read-only seed in the bundle is looked up second.

## Drawing in tiles

The Adreno 640 has 1 MiB of memory of its own. A pass that fits is drawn there tile by tile and written to the RAM once. `CORAL_TILES` chooses at build time:

| `CORAL_TILES` | Passes with several draws |
| --- | --- |
| 0 | Drawn straight into the RAM |
| 1, the default | Drawn in tiles |
| 2 | For comparing: by turns in tiles, in tiles with the GPU first sorting which triangles touch which tile, and straight into the RAM. The sorting won nothing (run 255) |

Programs that read what they have just drawn find that memory at 1 MiB on this chip and at 0 on the one the plug-in was written for ([`patches/metal/0009`](../patches/metal/0009-tile-memory-base.patch)). With the wrong address black boxes flickered while something moved. The gain is on the page about [smoothness](smoothness.md#what-helped).

## Not shown yet

- How long the variants with function constants take to compile on this phone.
- How much memory pressure comes from 12 MiB more of RAM disk plus the plug-in in every program that asks for Metal.
