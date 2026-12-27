#!/usr/bin/env python3
"""Boot XNU directly from the Coral shim on QEMU. No bootloader, disk, network or USB."""

import argparse
import os
import re
import shutil
import tempfile
import time
from pathlib import Path

from handoff import FB, FRAME, GUARD, Machine, capture
from inputs import GOOGLE, LAB, require, sha

CHECKS = (
    "Darwin Kernel Version 12377.121.6",
    "BSD root: md0, major 1, minor 0",
    "display 1440x3040 on a panel of 1440x3040 (5760 bytes per row)",
    "board: coral (Google Pixel 4 XL, sm8150): buttons-pmic",
    "CORAL PID 1",
    "kern.osrelease=12377.121.6",
    "hw.board.name=coral",
    "hw.board.soc=sm8150",
    "CORAL ROOT apfs root_device major=1 minor=0",
    "CORAL RAM TEST PASS",
    "(1440x3040 'BGRA')",
    "CORAL IOSURFACE SWAP PASS",
)


def verify_serial(log, mib, cpus=1, load=False):
    joined = (1 << cpus) - 1
    smp = f"CORAL SMP target={cpus} joined={joined} aff1=1 active={cpus} mismatch=0"
    for message in (*CHECKS, smp, f"CORAL CPU={cpus} MiB={mib - 1}\n"):
        require(message in log, f"missing {message}")
    require("panic(" not in log and "FAILED" not in log, "kernel or test failed")
    if load:
        require(cpus == 8 and "CORAL LOAD workers=8 observed=255 pages=131072 bad=0 error=0 PASS" in log,
                "incomplete 2 GiB workload")
        records = re.findall(r"^CORAL worker=(\d+) cpus=(\d+)$", log, re.MULTILINE)
        require(len(records) == 8 and sorted(int(i) for i, _ in records) == list(range(8)),
                "missing worker masks")
        observed = 0
        for _, mask in records:
            require(0 < int(mask) <= 255, "out-of-range CPU mask")
            observed |= int(mask)
        require(observed == 255, "some CPUs were never sampled")
        print("PASS: 8 workers, all 8 CPUs observed, 131072 pages checked")
    child = re.search(r"^CORAL CHILD EXEC pid=([0-9]+) parent=1$", log, re.MULTILINE)
    require(
        child and int(child[1]) > 1 and f"CORAL WAIT pid={child[1]} exit=0" in log,
        "child exec or successful wait missing",
    )
    print(
        f"PASS: XNU 12377.121.6, Coral / SM8150, md0 APFS, PID 1, child {child[1]} exited 0",
        flush=True,
    )


def screenshot(m, out):
    m.cmd("stop")
    try:
        frame = m.read(FB, FRAME)
        if shutil.which("ffmpeg"):
            capture(frame, out)
        for address in (FB - GUARD, FB + FRAME, m.arena_start - GUARD, m.arena_end):
            require(
                m.read(address, GUARD) == b"\xa5" * GUARD,
                f"guard changed at {address:#x}",
            )
        mint = bytes.fromhex("b8e657ff")
        require(
            frame[:4] == frame[-4:] == mint and frame.count(mint) > 225000,
            "no full-size IOSurface result",
        )
        print(
            "PASS: IOSurface, viewport and RAM guards. Frame SHA-256",
            sha(frame),
            flush=True,
        )
        return frame
    finally:
        m.cmd("cont")


def verify_mount(log, vmstat=False):
    count = 16 if vmstat else 15
    if vmstat:
        from ios_log import check_vmstat
        check_vmstat(log.partition("CORAL VOLUMES stage=")[0])
        require("CORAL CHECK /usr/bin/vm_stat\n" in log, "missing utility transfer")
    else:
        require("CORAL VMSTAT" not in log and "CORAL REQUEST" not in log, "unexpected child")

    for message in (
        *CHECKS[:4], *CHECKS[-2:],
        "CORAL STAGE PID 1",
        "CORAL STAGE OS cache readable",
        "CORAL PROFILE board=coral soc=sm8150 active=8",
        "CORAL KERNEL mask=63",
        "CORAL PROFILE PASS",
        "CORAL ISAR1 sampled=255 address=0 generic=0 first=7 active=8",
        f"CORAL VOLUMES stage=7 error=0 readonly=3 matched={count} total={count} bytes=",
        "CORAL VOLUMES PASS",
    ):
        require(message in log, f"missing {message}")
    for message in ("panic(", "FAILED", "CORAL STAGE ERROR", "coral: missing APFS block",
                    "CORAL STAGE exec", "Darwin Bootstrapper Version"):
        require(message not in log, f"unexpected {message}")
    require(re.search(r"^CORAL RELEASE (27\.2 / 24B119|27\.2\.1 / 24B156)$", log, re.MULTILINE),
            "incorrect system version")
    require(len(set(re.findall(r"^CORAL CHECK (/.+)$", log, re.MULTILINE))) == count,
            "incorrect set of check records")
    hold = re.findall(r"^CORAL HOLD seconds=(25|45)$", log, re.MULTILINE)
    require(len(hold) == 1, "missing or ambiguous success hold")
    print(f"PASS: kernel mask 63, System, OS and App read-only, {count} transfers, eight ISAR1 samples")
    return int(hold[0])


def run(quick, cpus=1, load=False, prime=False, system=False, vmstat=False, resident=False):
    profile = "vprime" if prime else "virt" if cpus == 1 else f"virt{cpus}"
    root = LAB / "artifacts" / ("vsystem" if system else profile)
    disk = None
    if resident:
        root = LAB / "artifacts/vresident"
        disk = LAB / "artifacts/resident.img"
    log = LAB / "logs/direct-virt.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_bytes(b"")
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(
            Path(tmp), root / "Image", GOOGLE / "coral10-fixture.dtb", log, xnu=True, cpus=cpus,
            resident=disk,
        )
        try:
            m.cmd("cont")
            deadline = time.monotonic() + 45
            while True:
                lines = log.read_text(errors="replace").replace("\r", "")
                if "CORAL IOSURFACE SWAP PASS" in lines and (
                    not system or "CORAL VOLUMES PASS" in lines
                ):
                    break
                require(
                    m.p.poll() is None
                    and time.monotonic() < deadline
                    and "panic(" not in lines
                    and "FAILED" not in lines,
                    f"boot failed: {log}\n{lines[-500:]}",
                )
                time.sleep(0.20)
            if system:
                hold = verify_mount(lines, vmstat)
            else:
                verify_serial(lines, m.mib, cpus, load)
                require(f"CORAL BOOT CORE={7 if prime else 0}\n" in lines, "wrong physical boot CPU")
            time.sleep(0.5)
            screenshot(m, root / "xnu.png")
            if not quick:
                start = time.monotonic()
                require(m.p.wait(timeout=85) == 0, "QEMU exit status")
                seconds = time.monotonic() - start
                if system:
                    require(hold - 4 <= seconds <= hold + 8, "wrong restart interval")
                result = log.read_text(errors="replace")
                require(
                    "CORAL RESET REQUEST" in result
                    and "FAILED" not in result
                    and "panic(" not in result,
                    "missing clean PSCI reset",
                )
                print(f"PASS: PSCI reset exited QEMU after {seconds:.1f} host seconds")
        finally:
            m.close()


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--quick",
        action="store_true",
        help="stop at the first frame without testing reset",
    )
    parser.add_argument("--cpus", type=int, choices=(1, 2, 4, 8), default=1)
    parser.add_argument("--load", action="store_true", help="check the 2 GiB eight-worker RAM root")
    parser.add_argument("--prime", action="store_true", help="expect a handoff to physical CPU 7")
    parser.add_argument("--system", action="store_true", help="read-only iOS volume test on CPU 7")
    parser.add_argument("--resident", action="store_true", help="preload md0 in the relay slot")
    parser.add_argument("--vmstat", action="store_true", help="require arm64e vm_stat output and exit 0")
    args = parser.parse_args()
    if args.vmstat and not args.system:
        parser.error("--vmstat requires --system")
    if args.resident and not args.system:
        parser.error("--resident requires --system")
    if args.system and (args.cpus != 8 or args.load or args.prime):
        parser.error("--system requires --cpus 8 without --prime or --load")
    if args.prime and args.cpus != 8:
        parser.error("--prime requires --cpus 8")
    if args.load and args.cpus != 8:
        parser.error("--load requires --cpus 8")
    run(args.quick, args.cpus, args.load, args.prime, args.system, args.vmstat, args.resident)
