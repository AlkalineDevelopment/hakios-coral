# Which parts of iOS does the Coral guest read?

Run the eight-core Cortex-A76 guest with the **complete, read-only iOS 27.2.1 (24B156) disk**. Use the read trace to measure how much of a particular boot the Pixel RAM disk could cover. No phone is connected to this guest.

## Why trace the boot?

[HakiOS mksparse](https://github.com/oosexgang/hakios-xnu-kernel/blob/common/tools/apfs/mksparse.py) records the blocks needed for a chosen filesystem walk. A launchd startup can vary across runs. In [run 54](hardware.md#2026-12-27--run-54--lz4-hc-and-panic-location) the Pixel had all four blocks missing in run 53, then requested six other blocks that were absent. Stopping at the first I/O failure hides later requests.

The VM uses the [HakiOS virtio block driver](https://github.com/oosexgang/hakios-xnu-kernel/blob/common/drivers/board/virtio_blk.c) to fetch missing pages from the Mac. Its resident disk contains the four MiB test root, the packed index and one source page. The page is outside the three container headers. This forces the guest to read all three headers through virtio. The trace records each backing read in 512-byte sectors, eight sectors per 4 KiB page. The single resident page is absent from the trace, so include it separately when packing the result.

### Files behind the missing pages

The host walked the APFS directory, inode, external attribute and extent records in the original 24B156 image. It then looked up each path in the reverse direction and confirmed the physical page number. For regular data in the shared cache, the host also matched the 4 KiB page against the same offset in the mounted file. The System entries below were in compressed files' resource forks.

| Observation | System | OS Cryptex shared cache files |
| --- | --- | --- |
| Pixel run 53 | `assistantd`, `locationd` | `.03`, `.48` |
| Pixel run 54, six distinct numbers visible | `SystemConfiguration.framework/Localizable.loctable`, `wirelessinsightsd`, `langid.inv` | `.01`, `.07`, `.25.dylddata` |
| Pixel run 55, six distinct numbers visible | | `.19`, `.46` (two), `.73`, `.77.dylddata` (two) |
| Pixel run 58, six distinct numbers visible | `analyticsd`, `icudt78l.dat` | `.01`, `.54.dylddata`, `.77.dylddata`, `.79.dyldlinkedit` |
| Pixel run 60, examples from 60 distinct numbers | `deviceaccessd`, `audioaccessoryd`, `linkd`, `profiled` | `.01`, `.03`, `.11`, `.54.dylddata`, `.77.dylddata` |
| Pixel run 61, examples from 53 distinct numbers | `SpringBoard.loctable`, `CommCenter`, `sharingd` | `.01`, `.03`, `.19`, `.54.dylddata`, `.77.dylddata` |
| Longer A76 test with the run 52 disk | | `.11`, `.59` |
| Longer A76 test with the run 54 disk, through the first eight swaps | | `.11` |

Cache suffixes refer to `dyld_shared_cache_arm64e`. Mapping a block to its file does not identify which process requested it. In particular, many processes share cache pages. These observations cannot establish what caused a kernel panic.

In [run 55](hardware.md#2026-12-27--run-55--measuring-the-startup-disk) we replaced the margin around the VM traces with the complete file streams behind 15 earlier misses. The Pixel lost SpringBoard within 82 seconds. We checked its six displayed block numbers against both disk indexes. All six had been present in the run 54 disk. Preserve that coverage when adding new observations.

## Reproduce locally

Follow the [local 24B156 preparation](userspace.md) and the [timed startup prerequisites](relay.md#timed-launchd-trial). Keep the restore and all generated files outside this checkout. Set `CORAL_LAB` as in the other lab recipes. Use a new output directory for each run.

```sh
bash lab/trace-vm.sh build
run="$CORAL_LAB/logs/vtrace-$(date -u +%Y%m%d-%H%M%S)"
bash lab/trace-vm.sh run "$run"
bash lab/trace-vm.sh report "$run" "$CORAL_LAB/artifacts/startup.img"
```

The last command compares the trace with an existing packed phone disk made from the **same three source containers in the same order**. Matching geometry alone cannot establish that the build and contents agree. Reported gaps are distinct requested pages missing from that disk. Repeated reads count once toward the space requirement.

The default observation lasts up to 5,300 seconds of host time. Pass a shorter limit after the output directory, or create a file named `stop` there to finish early. The monitor checks the memory guards and saves the private serial log, disk trace and final display. When it observes a BGRA swap it also saves the first and latest sampled frames. Inspect those images before claiming any visible UI. A successful early boot or a running SpringBoard process alone cannot establish that a home screen appeared.

## Measure a candidate

Use the original **phone** stage from `bash lab/ios-stage.sh startup 24B156 8` for the following size check. The command creates a separate candidate. It leaves the tested phone disk in place.

```sh
dir="$CORAL_LAB/private/apple/24B156/test"
python3 -B tools/ios_sparse.py "$dir/system.apfs" "$dir/startup-stage.apfs" \
    "$run/candidate.img" "$run/disk.trace" --resident --lz4-hc --include-block 1
```

For this restore page 1 is the resident seed. For a combined estimate, pass other traces from the same disk after `disk.trace` and include additional known phone reads with `--include-block` or `--include-range`. The printed size includes the stage, index, compressed records and alignment. This is a lower bound for a different run. Use the [hardware log](hardware.md) to compare it with actual transfers and keep room for variation.

### Keep pages from an earlier phone disk

Use `--base` with a packed disk from the same restore to retain all of its pages and add newly observed reads. For example, if the last tested disk is still in `artifacts/startup.img`, add the trace and the 16 KiB shared cache page starting at block 2,559,175 with this command.

```sh
python3 -B tools/ios_sparse.py "$dir/system.apfs" "$dir/startup-stage.apfs" \
    "$run/expanded.img" "$run/disk.trace" --resident --lz4-hc \
    --base "$CORAL_LAB/artifacts/startup.img" --include-block 1 \
    --include-range 2559175 4
```

The output gets the supplied stage and a fresh index. The packer copies existing compressed or raw records in block order and compresses only new pages. It decodes every output record and compares it with the source before replacing the destination. A mismatch, malformed record or size overrun leaves the previous output in place. Keep the input disk separate from the output.

### Recheck the finished disk before a phone boot

Pass the serial logs of the packed guests with `--serial` as well as the read traces from full-disk guests. Keep each trace separate. Include physical block numbers recorded on the phone. For example, with `packed_log` pointing to a packed A76 serial log, the following Bash commands use the same inputs to build a new disk and check its coverage.

```bash
inputs=("$dir/system.apfs" "$dir/startup-stage.apfs" "$run/next.img"
        "$run/disk.trace" --resident --lz4-hc
        --base "$CORAL_LAB/artifacts/startup.img" --serial "$packed_log"
        --include-block 1 --include-range 2559175 4)
python3 -B tools/ios_sparse.py "${inputs[@]}"
python3 -B tools/ios_sparse.py "${inputs[@]}" --check-coverage
```

The second command rereads the logs and checks the stage and packed index without writing anything. Repeat it just before handing the disk to the relay. If a running VM requested another page, rebuild the disk and the relay that carries its digest. Use complete trace records. A partial record or missing input is a reason to take a fresh snapshot.

The serial path records up to 16 failed reads including repeats. The panel prints the first six distinct blocks. The [camera-readable grid](relay.md#reading-the-startup-console) holds 60 distinct blocks from run 59. The final report can expand to 120 from run 64. The full read-through guest records each backing read without these limits. Coverage only applies to observed requests. Keep the independent byte checks and the relay's digest check.

## Full-disk service failure

The A76 guest running alongside [run 61](hardware.md#2026-12-27--run-61--grouped-startup-disk) passed all 15 checks and completed launchd early boot. At 305 seconds it showed SpringBoard PID 32 and backboardd PID 65. At 1,454 seconds the backboardd PID was gone. The process reappeared as PID 238 at 1,507 seconds and was absent again at 1,515 seconds. Both exits recorded signal 9 and reason namespace 20 (watchdog). After 20 accepted check-ins, watchdogd named backboardd in its panic report. The guest had not presented an iOS frame.

All 275,420 backing reads succeeded. The run 61 phone disk contained all 269,720 distinct pages they addressed. The Pixel drew the startup bar and later reported 53 other page numbers. This guest can reveal service failures even with the entire disk available, but it cannot predict every phone read.

## Isolation

The [VM patch](../patches/vtrace/0001-read-through.patch) applies in a separate HakiOS worktree. It adds a virtual disk to a temporary copy of the board description. Only `vtrace` uses this kernel, the HVC serial path, a 5,400-second reset and storage profile mask 95. QEMU opens a regular file read-only. The guest checks the read-only device feature, disk capacity and page bounds. It fetches only absent pages. Corrupt records and failed reads still return errors.

The phone profile keeps UFS and virtio disabled, mask 63 and the 420-second reset. The Pixel has a mixed CPU cluster and the packed disk occupies more of its RAM. A virtual read trace can identify gaps and measure space. It cannot guarantee identical scheduling, storage requests or graphics on hardware.
