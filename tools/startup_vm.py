#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the timed Coral iOS startup in QEMU. All inputs and logs stay local."""
import argparse
import os
import tempfile
import time
from pathlib import Path

from handoff import FB, FRAME, GUARD, Machine
from inputs import require, sha
from pixel_vm import check_absent_cpu, verify_conflict


def check_log(text):
    text = text.replace("\r", "")
    for failure in ("panic(", "CORAL STAGE ERROR", "CORAL VOLUMES FAILED",
                    "coral: missing APFS block", "CORAL RESET REQUEST"):
        require(failure not in text, f"Startup error ({failure})")
    for event in (
            "CORAL STARTUP RESET ARMED 180",
            "CORAL STAGE PID 1",
            "CORAL KERNEL mask=63",
            "CORAL PROFILE PASS",
            "CORAL RELEASE 27.2.1 / 24B156",
            "CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=9160110",
            "CORAL VOLUMES PASS",
            "CORAL STAGE exec /sbin/launchd",
            "Darwin Bootstrapper Version",
            "CORAL STARTUP DEADLINE"):
        _, present, text = text.partition(event)
        require(present, f"Missing or out-of-order checkpoint {event}")


def test(image, tree, disk, log, frame, pixel):
    if pixel:
        os.environ["CORAL_TEST_AFF1"] = "1"
        check_absent_cpu(image, tree, 8)
        for where in ("first", "DMA", "final"):
            verify_conflict(image, tree, where)
    else:
        log.write_bytes(b"")
    print(f"ARM64 Image {sha(image.read_bytes())}", flush=True)
    with tempfile.TemporaryDirectory() as temp:
        m = Machine(Path(temp), image, tree, None if pixel else log, pixel=pixel,
                    xnu=True, cpus=8, resident=disk)
        try:
            m.cmd("cont")
            start = time.monotonic()
            prior = None
            for at in (10, 65, 165):
                while m.p.poll() is None and time.monotonic() - start < at:
                    time.sleep(0.25)
                require(m.p.poll() is None, "VM exited before scheduled reset")
                for address in (FB - GUARD, FB + FRAME, m.arena_start - GUARD, m.arena_end):
                    require(m.read(address, GUARD) == b"\xa5" * GUARD, "memory guard changed")
                raw = m.read(FB, FRAME)
                require(any(raw), "blank display")
                frame.write_bytes(raw)
                digest = sha(raw)
                if at == 65:
                    require(prior != digest, "display did not advance beyond early boot")
                prior = digest
                print(f"{at} s, guards intact, frame {digest}", flush=True)
            code = m.p.wait(timeout=65)
            elapsed = time.monotonic() - start
            require(code == 0 and 176 < elapsed < 215, f"Unexpected exit {code} at {elapsed:.2f}s")
            if not pixel:
                check_log(log.read_text(errors="replace"))
                print("PASS: iOS 27.2.1, read-only volumes, Apple launchd and timed return")
            print(f"PASS: {'SMC' if pixel else 'HVC'} reset after {elapsed:.2f}s")
        finally:
            m.close()


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("image", "tree", "disk", "log", "frame"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--pixel", action="store_true")
    args = parser.parse_args()
    test(args.image, args.tree, args.disk, args.log, args.frame, args.pixel)
