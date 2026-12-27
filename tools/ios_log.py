#!/usr/bin/env python3
"""Check the observed VM profile and keep a startup panic distinct from success."""

import argparse
import re
from pathlib import Path

from ios_checks import CACHE, PREFIXES, READS
from ipsw_inventory import KNOWN

SIZE = {"24B119": 9160102, "24B156": 9160110}
CHECKED = [
    *("/" + path for path in READS),
    PREFIXES["os"] + CACHE,
    PREFIXES["app"] + "usr/libexec/webinspectord",
]


def check_vmstat(log):
    request = "CORAL REQUEST /usr/bin/vm_stat"
    results = re.findall(
        r"CORAL VMSTAT pid=2 reaped=1 status=0 page=16384 fields=3 bytes=([1-9][0-9]*)$", log, re.MULTILINE
    )
    if (log.count(request) != 1 or log.count("CORAL VMSTAT") != 1 or len(results) != 1
            or int(results[0]) > 4096 or log.index(request) > log.index("CORAL VMSTAT")):
        raise ValueError("Missing or invalid vm_stat child result")


def outcome(log, build, cpus, vmstat=False, *, coral_trace=False):
    """Only use the original boot, never a repeat in the panic dump."""
    head, panic, dump = log.replace("\r", "").partition("panic(")
    for error in (
        "CORAL STAGE ERROR",
        "coral: missing APFS block",
        "CORAL VOLUMES FAILED",
    ):
        if error in head:
            raise ValueError("Stage, transfer or disk error")
    if cpus not in (4, 8) or build not in KNOWN:
        raise ValueError("Unknown VM profile")
    checked = CHECKED.copy()
    size = SIZE[build]
    if vmstat:
        checked.insert(-2, "/usr/bin/vm_stat")
        size += 52704
        check_vmstat(head.partition("CORAL VOLUMES stage=")[0])
        if panic or "CORAL STAGE exec" in head:
            raise ValueError("Unexpected end of utility test")
    tail = head
    board = "coral soc=sm8150" if coral_trace else "qemu-virt soc=qemu-virt"
    if coral_trace:
        if build != "24B156" or cpus != 8 or vmstat or "CORAL BACKING ERROR" in head:
            raise ValueError("Invalid Coral read-through test")
        for mark in ("CORAL STARTUP RESET ARMED 5400", "virtio-blk: /dev/rvblk0",
                     "CORAL BACKING block=0 ", "CORAL KERNEL mask=95\n"):
            if mark not in head:
                raise ValueError(f"Missing VM backing evidence {mark}")
    for mark in (
        "CORAL STAGE PID 1",
        "CORAL STAGE mounted /flash",
        "CORAL STAGE mounted /private/preboot/Cryptexes/OS",
        "CORAL STAGE mounted /private/preboot/Cryptexes/App",
        *(("CORAL STAGE data template ready",) if coral_trace else ()),
        "CORAL STAGE writable var in RAM",
        *(("CORAL STAGE fresh var version ready",) if coral_trace else ()),
        "CORAL STAGE OS cache readable",
        f"CORAL PROFILE board={board} active={cpus}",
        "CORAL PROFILE PASS",
        f"CORAL RELEASE {KNOWN[build][0]} / {build}",
        f"CORAL VOLUMES stage=7 error=0 readonly=3 matched={len(checked)} total={len(checked)} bytes={size}",
        "CORAL VOLUMES PASS",
    ):
        _, found, tail = tail.partition(mark + "\n")
        if not found:
            raise ValueError(f"Missing or out of order: {mark}")
    if re.findall(r"^CORAL CHECK (/.+)$", head, re.MULTILINE) != checked:
        raise ValueError("Missing, duplicate or unexpected file checks")
    if "CORAL STAGE exec" not in head:
        if panic or "Darwin Bootstrapper Version" in head:
            raise ValueError("Unexpected result in volume-only test")
        return "vmstat" if vmstat else "volumes"
    _, requested, startup = tail.partition("CORAL STAGE exec /sbin/launchd\n")
    if not requested or "Darwin Bootstrapper Version" not in startup:
        raise ValueError("Apple launchd startup not observed")
    first = dump.partition("\n")[0]
    if panic and re.search(
        r"launchd_cache_loader\[\d+\] exited .*Unable to find AMFI", first
    ):
        return "amfi"
    if not panic:
        # Limit the claim to events present in the original serial stream.
        # A process name alone doesn't establish that the UI is interactive.
        startup = startup.partition("Darwin Bootstrapper Version")[2]
        cache = startup.partition("Cache sent to launchd successfully")[2]
        after = cache.partition("Early boot complete. Continuing system boot.")[2]
        if after:
            display = re.search(r"MiniIOMobileFramebuffer: backboardd\[\d+\] selector ", after)
            if display and re.search(
                r"MiniIOMobileFramebuffer: swap \d+ layer 0: surface [1-9]\d* \(\d+x\d+ 'BGRA'\)",
                after[display.end():],
            ):
                return "framebuffer"
            return "early"
    raise ValueError("Unclassified launchd outcome. Review the private log.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("expected", choices=["trace", "vmstat", "boot"])
    p.add_argument("build", choices=KNOWN)
    p.add_argument("cpus", type=int, choices=(4, 8))
    args = p.parse_args()
    result = outcome(args.log.read_text(errors="replace"), args.build, args.cpus, args.expected == "vmstat")
    if result == "amfi":
        print(
            "STOP: Apple launchd started. launchd_cache_loader exited. Unable to find AMFI."
        )
        raise SystemExit(3 if args.expected == "boot" else 1)
    if result == "vmstat":
        print("PASS: 16 transfers and arm64e vm_stat output, child exited 0")
        raise SystemExit(0)
    if args.expected == "boot" and result in ("early", "framebuffer"):
        print("Observed launchd early boot completion")
        if result == "framebuffer":
            print("Observed backboardd and a framebuffer swap. Inspect the screen capture.")
            raise SystemExit(0)
        raise SystemExit("No confirmed backboardd framebuffer swap")
    if args.expected != "trace":
        raise SystemExit("Unexpected mount-only result")
    print(
        "PASS: expected board, CPU count, build, three read-only APFS mounts and 15 transfers"
    )
