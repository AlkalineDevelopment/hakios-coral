#!/usr/bin/env python3
"""Classify a full-disk VM result without counting the panic trigger as a boot."""

import argparse
import re
from pathlib import Path


def outcome(log):
    if any(
        word in log
        for word in (
            "CORAL STAGE ERROR",
            "coral: missing APFS block",
            "CORAL VOLUMES FAILED",
        )
    ):
        raise ValueError("Stage, transfer or disk error")
    head = log.split("panic(", 1)[0]
    tail = head
    for mark in (
        "CORAL STAGE PID 1",
        "CORAL STAGE mounted /flash",
        "CORAL STAGE mounted /private/preboot/Cryptexes/OS",
        "CORAL STAGE mounted /private/preboot/Cryptexes/App",
        "CORAL STAGE writable var in RAM",
        "CORAL STAGE OS cache readable",
    ):
        if mark not in tail:
            raise ValueError(f"Missing or out of order: {mark}")
        tail = tail.split(mark, 1)[1]
    if "CORAL STAGE exec" not in tail:
        if "panic(" in log or "CORAL VOLUMES PASS" not in tail:
            raise ValueError("Incomplete volume test")
        if not re.search(
            r"CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=[1-9]\d*",
            tail,
        ):
            raise ValueError("Missing transfer counts")
        return "volumes"
    tail = tail.split("CORAL STAGE exec /sbin/launchd", 1)
    if len(tail) != 2 or "Darwin Bootstrapper Version" not in tail[1]:
        raise ValueError("Apple launchd startup not observed")
    first = log.partition("panic(")[2].splitlines()
    if first and re.search(
        r"launchd_cache_loader\[\d+\] exited .*Unable to find AMFI", first[0]
    ):
        return "amfi"
    raise ValueError("Unclassified launchd outcome. Review the private log.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("expected", choices=["trace", "boot"])
    args = p.parse_args()
    result = outcome(args.log.read_text(errors="replace"))
    if result == "amfi":
        print(
            "STOP: Apple launchd started. launchd_cache_loader exited. Unable to find AMFI."
        )
        raise SystemExit(3 if args.expected == "boot" else 1)
    if args.expected != "trace":
        raise SystemExit("Unexpected mount-only result")
    print("PASS: three read-only APFS mounts and 15 transfers")
