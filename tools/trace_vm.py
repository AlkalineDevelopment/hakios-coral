#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Profile one Coral boot with QEMU's read-only virtio disk. Nothing is sent to a phone."""

import argparse
import os
import re
import tempfile
import time
from pathlib import Path

from handoff import Machine, FB, FRAME, capture
from inputs import require, sha
from ios_log import outcome
from startup_vm import check_guards
from trace_disk import report

CHECKPOINTS = (
    "CORAL WATCHDOG ready", "CORAL WATCHDOG client opened", "CORAL WATCHDOG beats=1\n",
    "CORAL BACKING block=0 ", "CORAL VOLUMES PASS", "Darwin Bootstrapper Version",
    "Cache sent to launchd successfully", "Early boot complete.", "MiniIOMobileFramebuffer: backboardd[",
)
ERRORS = (
    "CORAL WATCHDOG registration failed",
    "panic(cpu ", "CORAL STAGE ERROR", "CORAL BACKING ERROR", "CORAL VOLUMES FAILED",
    "coral: missing APFS block", "rebooting due to critical process crashes",
)
SURFACE = re.compile(r"MiniIOMobileFramebuffer: swap [0-9]+ layer 0: surface [1-9]\d* \(\d+x\d+ 'BGRA'\)")


def run(image, tree, disk, source, output, seconds):
    require(30 <= seconds <= 5350, "Choose 30 to 5350 seconds, below the VM reset deadline")
    output.mkdir(mode=0o700, parents=True, exist_ok=False)
    log, reads = output / "serial.log", output / "disk.trace"
    print(f"VM files {output}", flush=True)
    print(f"Image SHA-256 {sha(image.read_bytes())}", flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(Path(tmp), image, tree, log, xnu=True, cpus=8, resident=disk,
                    backing=source, reads=reads)
        try:
            drives = [b["inserted"] for b in m.cmd("query-block") if "inserted" in b]
            require(len(drives) == 1 and drives[0]["ro"] and drives[0]["drv"] == "raw"
                    and drives[0]["image"]["virtual-size"] == source.stat().st_size,
                    "Expected the complete read-only system drive")
            start = time.monotonic()
            m.cmd("cont")
            reported = set()
            previous, last_guard, last_frame = None, -60, -15
            while True:
                elapsed = time.monotonic() - start
                require(m.p.poll() is None, "QEMU exited before observation finished")
                text = log.read_text(errors="replace").replace("\r", "")
                for marker in CHECKPOINTS:
                    if marker not in reported and marker in text:
                        reported.add(marker)
                        print(f"{elapsed:.1f}s  {marker.rstrip()}", flush=True)
                if elapsed - last_guard >= 60:
                    check_guards(m)
                    last_guard = elapsed
                if SURFACE.search(text) and elapsed - last_frame >= 15:
                    raw = m.read(FB, FRAME)
                    digest = sha(raw)
                    if previous is None:
                        capture(raw, output / "first.png")
                    if previous != digest:
                        capture(raw, output / "latest.png")
                        print(f"{elapsed:.1f}s  New framebuffer {digest}", flush=True)
                    previous, last_frame = digest, elapsed
                failed = next((item for item in ERRORS if item in text), None)
                if elapsed >= seconds or failed or (output / "stop").exists():
                    check_guards(m)
                    capture(m.read(FB, FRAME), output / "final.png")
                    break
                time.sleep(2)
        finally:
            m.close()
    report(source, reads)
    require(not failed, f"Startup stopped on {failed}. Review the private log.")
    result = outcome(text, "24B156", 8, coral_trace=True)
    require(result in ("early", "framebuffer"), f"Incomplete startup ({result})")
    print(f"Observed {result}. Inspect the framebuffer separately to identify the UI.")


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("image", "tree", "disk", "source", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--seconds", type=int, default=5300)
    args = parser.parse_args()
    run(args.image, args.tree, args.disk, args.source, args.output, args.seconds)
