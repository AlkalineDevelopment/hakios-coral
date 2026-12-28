#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Replay existing reads in order, cold, with no guest or device contact.

Count 64 KiB demand fills independently of controller batching. By default
only tags are stored. --materialize also fills a real host cache from the
read-only disk, validates every fill and compares the returned byte stream.
No request addresses, payload, identifiers or hashes are printed.
"""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import sys

from dsu_index import CHUNK, PAGES
from ios_sparse import BLOCK, SECTORS, containers, trace_requests
from ipsw_inventory import KNOWN

SIZES = (4, 16, 32, 64, 128, 256, 512, 1024)
SECTOR = BLOCK // SECTORS


def workload(lines, starts, total):
    """Require reads covering each container header on exactly one device."""
    requests, covered = {}, {}
    for device, start, end in trace_requests(lines, total):
        requests.setdefault(device, []).append((start * SECTOR, end * SECTOR))
        seen = covered.setdefault(device, set())
        for block in starts:
            if start <= block * SECTORS < end:
                seen.add(block)
    candidates = [dev for dev, blocks in covered.items() if len(blocks) == len(starts)]
    if len(candidates) != 1:
        raise ValueError("Expected one system disk in trace")
    return requests[candidates[0]]


def digest_index(disk, total, expected):
    """Pin per-group digests to the same disk receipt as the phone build."""
    index = []
    disk.seek(0)
    digest = hashlib.sha256()
    for _ in range(total * BLOCK // CHUNK):
        data = disk.read(CHUNK)
        if len(data) != CHUNK:
            raise ValueError("Short source disk")
        digest.update(data)
        index.append(hashlib.sha256(data).digest())
    if disk.read(1) or digest.hexdigest() != expected:
        raise ValueError("Unexpected source disk")
    return index


def replay(requests, lines, ways, disk=None, index=None):
    """Set-local LRU. Slot numbers index the payload only in materialized mode."""
    if ways < 1 or lines < ways or lines % ways or (disk is None) != (index is None):
        raise ValueError("Invalid cache or backing")
    sets = [dict() for _ in range(lines // ways)]
    payload = memoryview(bytearray(lines * CHUNK)) if disk is not None else None
    returned = hashlib.sha256() if disk is not None else None
    unique = set()
    fills = accesses = requested = 0
    for start, end in requests:
        if not 0 <= start < end:
            raise ValueError("Invalid read")
        requested += end - start
        while start < end:
            group, offset = divmod(start, CHUNK)
            take = min(end - start, CHUNK - offset)
            accesses += 1
            number = group % len(sets)
            bucket = sets[number]
            slot = bucket.pop(group, None)
            if slot is None:
                fills += 1
                unique.add(group)
                if len(bucket) < ways:
                    slot = number * ways + len(bucket)
                else:
                    slot = bucket.pop(next(iter(bucket)))
                if payload is not None:
                    target = payload[slot * CHUNK:(slot + 1) * CHUNK]
                    disk.seek(group * CHUNK)
                    if (group >= len(index) or disk.readinto(target) != CHUNK or
                            hashlib.sha256(target).digest() != index[group]):
                        raise ValueError("Unverified fill")
            bucket[group] = slot
            if payload is not None:
                at = slot * CHUNK + offset
                returned.update(payload[at:at + take])
            start += take
    return (requested, accesses, len(unique), fills, fills - len(unique)), (
        returned.digest() if returned is not None else None)


def sweep(root, traces, limit, materialize, layouts):
    source = root / "test/system.apfs"
    if source.is_symlink() or not source.is_file():
        raise ValueError("Expected a regular local disk")
    with source.open("rb") as disk:
        starts, total = containers(disk)
        receipt = json.loads((root / "inputs.json").read_text())
        if (tuple(b - a for a, b in zip(starts, starts[1:] + [total])) != PAGES or
                receipt["archive"] != KNOWN["24B156"][2]):
            raise ValueError("Expected the 24B156 system disk")
        backing = (disk, digest_index(disk, total, receipt["disk"])) if materialize else ()
        out = csv.writer(sys.stdout, lineterminator="\n")
        out.writerow(("trace", "mode", "MiB", "ways", "requests", "bytes", "lookups",
                      "unique", "fills", "repeats"))
        for trace_no, trace in enumerate(traces, 1):
            with trace.open() as source_trace:
                requests = workload(source_trace, starts, total)
            expected = None
            for mib in SIZES:
                if mib > limit:
                    break
                for ways in layouts:
                    counts, result = replay(requests, mib * 1024**2 // CHUNK, ways, *backing)
                    if expected is not None and result != expected:
                        raise ValueError("Returned byte stream changed between trials")
                    expected = result
                    out.writerow((trace_no, "data" if materialize else "tags", mib,
                                  ways, len(requests), *counts))
                    sys.stdout.flush()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="private 24B156 directory")
    parser.add_argument("traces", type=Path, nargs="+")
    parser.add_argument("--max-mib", type=int, choices=SIZES, default=512)
    parser.add_argument("--ways", type=int, nargs="+", choices=(1, 4, 8), default=(1, 4, 8))
    parser.add_argument("--materialize", action="store_true",
                        help="allocate each cache in turn and check data on the Mac")
    args = parser.parse_args()
    sweep(args.root, args.traces, args.max_mib, args.materialize, args.ways)
