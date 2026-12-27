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


def outcome(log, build, cpus):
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
    tail = head
    for mark in (
        "CORAL STAGE PID 1",
        "CORAL STAGE mounted /flash",
        "CORAL STAGE mounted /private/preboot/Cryptexes/OS",
        "CORAL STAGE mounted /private/preboot/Cryptexes/App",
        "CORAL STAGE writable var in RAM",
        "CORAL STAGE OS cache readable",
        f"CORAL PROFILE board=qemu-virt soc=qemu-virt active={cpus}",
        "CORAL PROFILE PASS",
        f"CORAL RELEASE {KNOWN[build][0]} / {build}",
        f"CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes={SIZE[build]}",
        "CORAL VOLUMES PASS",
    ):
        _, found, tail = tail.partition(mark + "\n")
        if not found:
            raise ValueError(f"Missing or out of order: {mark}")
    if re.findall(r"^CORAL CHECK (/.+)$", head, re.MULTILINE) != CHECKED:
        raise ValueError("Missing, duplicate or unexpected file checks")
    if "CORAL STAGE exec" not in head:
        if panic or "Darwin Bootstrapper Version" in head:
            raise ValueError("Unexpected result in volume-only test")
        return "volumes"
    _, requested, startup = tail.partition("CORAL STAGE exec /sbin/launchd\n")
    if not requested or "Darwin Bootstrapper Version" not in startup:
        raise ValueError("Apple launchd startup not observed")
    first = dump.partition("\n")[0]
    if panic and re.search(
        r"launchd_cache_loader\[\d+\] exited .*Unable to find AMFI", first
    ):
        return "amfi"
    raise ValueError("Unclassified launchd outcome. Review the private log.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("expected", choices=["trace", "boot"])
    p.add_argument("build", choices=KNOWN)
    p.add_argument("cpus", type=int, choices=(4, 8))
    args = p.parse_args()
    result = outcome(args.log.read_text(errors="replace"), args.build, args.cpus)
    if result == "amfi":
        print(
            "STOP: Apple launchd started. launchd_cache_loader exited. Unable to find AMFI."
        )
        raise SystemExit(3 if args.expected == "boot" else 1)
    if args.expected != "trace":
        raise SystemExit("Unexpected mount-only result")
    print(
        "PASS: expected board, CPU count, build, three read-only APFS mounts and 15 transfers"
    )
