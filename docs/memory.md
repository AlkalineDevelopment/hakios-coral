# Accounting for RAM on Coral

[Google specifies 6 GB of LPDDR4x](https://support.google.com/pixelphone/answer/16043605?hl=en-AS) for the Pixel 4 XL. The installed memory, ranges ABL passes to an OS, kernel-managed RAM and free RAM are four different measurements.

## Android measurements on this handset

| Reading | Value | Meaning |
| --- | ---: | --- |
| `MemTotal` | 5,596,588 KiB | About 5,465 MiB managed by Linux on the stock build |
| `CmaTotal` | 233,472 KiB | 228 MiB of contiguous allocation capacity |
| `dumpsys meminfo` GPU | 227,600 and 226,360 KiB | Snapshots of Android's accounting, dependent on workload |
| Splash range | 36 MiB | A fixed display reservation. One 1440 × 3040 BGRA viewport occupies 17,510,400 bytes |

Do not sum these numbers. Some accounting overlaps, some memory can be reclaimed and some regions are already outside the managed total. The splash range has room for two raw viewports. The current display driver copies into one. This fact says nothing about hardware page flipping.

## GPU allocation

The stock Coral tree specifies four KGSL pools. Their initial requests amount to 64 MiB if fully populated.

| Allocation granularity | Initial units | MiB | Extra allocation flag |
| --- | ---: | ---: | --- |
| 4 KiB | 2048 | 8 | yes |
| 8 KiB | 1024 | 8 | yes |
| 64 KiB | 256 | 16 | no |
| 1 MiB | 32 | 32 | no |

The Android 13 [KGSL allocation path](https://android.googlesource.com/kernel/msm/+/refs/heads/android-msm-coral-4.14-android13/drivers/gpu/msm/kgsl_sharedmem.c) uses pages for normal user allocations with an MMU. Its [pool implementation](https://android.googlesource.com/kernel/msm/+/refs/heads/android-msm-coral-4.14-android13/drivers/gpu/msm/kgsl_pool.c) obtains memory from the OS and can fall back to smaller allocations. A future native driver should map buffers on demand, track their owners, synchronize with the device and reclaim unused allocations. XNU here uses 16 KiB pages. Our driver will need its own allocation policy. Adreno acceleration remains off. The [GPU plan](gpu-port.md#memory) proposes 330 MiB from the lower bank, untested on the Pixel.

## Boot policy

The [Devicetree specification](https://devicetree-specification.readthedocs.io/en/latest/chapter3-devicenodes.html#reserved-memory-node) distinguishes a fixed `reg` reservation from a request for `size` bytes within `alloc-ranges`. The latter constrains placement. Treating the entire placement range as occupied excludes almost all RAM below 4 GiB.

The `banks` probe inspects the live FDT. It writes only to the boot image's own working memory and the existing display. It checks whether a contiguous 5 GiB upper bank is available and whether all eight dynamic requests fit together below it. The table below is the candidate layout checked on every boot. Ends are exclusive.

| Range | MiB | Policy |
| --- | ---: | --- |
| `80000000..bcc00000` | 972 | Lower bank, held outside XNU. Includes firmware, boot image, FDT, display, DMA room and gaps |
| ↳ `ac800000..bac00000` | 228 | Space within the lower bank for the eight requests, in table order in [the map checker](../loader/layout.c) |
| `bcc00000..c0000000` | 52 | Gap, always excluded |
| `c0000000..200000000` | 5120 | Candidate contiguous bank, including 1 MiB for the panic area |

Each requested DMA size is a multiple of 4 MiB. The proposed placement satisfies all supplied alignments. It leaves all of the lower bank outside general XNU allocations. The loader does not start DMA devices or program the pools. A later driver must negotiate actual buffer placement before use. Any unrecognized pool, reduced bank, conflict with a fixed range, external ramdisk or memreserve entry in either proposed area prevents the larger profile.

```sh
python3 tests/test_map.py -v
bash lab/arm64.sh banks
python3 tools/bootimg.py --kind banks
python3 tools/bootimg.py --kind banks --check
bash lab/board-vm.sh banks
```

The VM tests a wrong phone, two different reservation conflicts, an incompatible pool, a smaller bank and a clean map. A VM pass alone cannot authorize a range on a physical phone.

## GPU buffers below iOS's memory

GPU buffers were ordinary XNU pages, 212 MB of them after six minutes of use. The 330 MiB set aside for them in the lower bank stood empty. [`coral_pool.h`](../drivers/coral_pool.h) now gives that room out first: `ac800000..bc800000` and `9fc00000..a4600000`. A buffer that finds none comes from XNU as before. Every 2 MiB block is written and read back once before use. `gpu_pool=0` turns it off. A buffer that comes back is wiped by a thread right away, since the wiping used to happen inside the frame that wanted the next buffer: about 100 ms over nine frames when App Library opened (run 154). What the thread has not reached is still wiped before a program gets it.

`a4c10000..a8800000` (60 MiB) stays free for a later DSP or radio driver. Everything else below `c0000000` belongs to firmware or the display, or is no RAM.

`phone-usb memory` lists what the kernel itself holds, from 1 MiB up.

Run 129 showed 1,485 MB wired, of which 1,024 MB were the [disk driver's cache](../drivers/coral_dsu_reserve.h) for the start and 151 MB page tables. The cache now goes back to iOS 100 s after power-on, 600 s with a new Data volume.

## The cache before the RAM

All parts of the chip reach the RAM through one more cache of 3 MiB, the system cache. A part keeps something there only while its slice is switched on. Android's kernel does that at every start, and so does this port, with the numbers of Linux's table for SM8150:

| Slice | For | At most | Switched on in |
| ---: | --- | ---: | --- |
| 1 | the processors | 3072 KiB | [`coral_cache.h`](../drivers/coral_cache.h), since run 264 |
| 11 | the GPU's walks through its page tables | 512 KiB | [`coral_gpu_core.h`](../drivers/coral_gpu_core.h) |
| 12 | the GPU | 2560 KiB | the same |

It is one cache that they share, so the sizes are limits, not shares. With its slice a processor reads a line just past its own caches in 53 ns, without it in 125. [What that brought](smoothness.md#what-helped).

## How fast the RAM runs

[`coral_ram.h`](../drivers/coral_ram.h) asks for the RAM's speed as Google's kernel for this phone does: by the traffic, by the speed of the busiest processors for programs that wait for the RAM, and at full speed while an app opens.

## Handset result

[Run 25](gallery.md#both-ram-banks--run-25) confirmed the proposed geometry on this phone. ABL described 6,092 MiB including regions reserved for other uses. The 52 MiB address gap accounts for the difference from 6,144 MiB. The loader checks exact byte boundaries, even though the screen reports whole MiB.

[Run 26](gallery.md#five-gib-with-eight-cpus--run-26) booted XNU on eight CPUs with the full 5 GiB upper bank. After the panic reservation, `hw.memsize` returned 5,119 MiB. That is about 94% of the stock Linux figure. These totals include the kernel and other occupied pages. The boot check does not exercise every page.
