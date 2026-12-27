#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the small QEMU-only root and page index for a full, read-only backing disk."""

import argparse
import os
import struct
import tempfile
from array import array
from pathlib import Path

from ios_sparse import READ, SECTORS, containers
from packed_blocks import BLOCK, HEADER, INDEX, MAGIC, check_records, write_records
from resident import STAGE, describe


def seed_page(starts, total):
    # Keep all three volume headers out of RAM so a successful mount
    # independently exercises the read-through path on each container.
    seed = next((i for i in range(total) if i not in starts), None)
    if seed is None:
        raise ValueError("Backing disk contains only headers")
    return seed


def check_backing(source, resident, image, serial, trace):
    if not source.is_file():
        raise ValueError("Use a regular APFS image")
    paths = [source, resident, image, serial, trace]
    if len({path.resolve() for path in paths}) != len(paths):
        raise ValueError("VM log and image paths must be distinct")
    if trace.exists() or serial.exists():
        raise ValueError("Use fresh trace and log paths")
    data = image.read_bytes()
    if not all(marker in data for marker in
               (b"CORAL BACKING block=", b"serial=3", b"coral_reset_after=5400 virtio_blk=1")):
        raise ValueError("Expected a QEMU read-through image")
    with source.open("rb") as disk, resident.open("rb") as f:
        starts, total = containers(disk)
        f.seek(STAGE)
        magic, unit, count, used, index, records, size = HEADER.unpack(f.read(HEADER.size))
        if (magic, unit, count, used, index, records) != (MAGIC, BLOCK, total, 1, BLOCK, BLOCK+4*total):
            raise ValueError("Backing geometry differs from the trace disk")
        seed = seed_page(starts, total)
        f.seek(STAGE)
        table = f.read(records)
        if table[BLOCK:BLOCK+4*seed].strip(b"\0") or table[BLOCK+4*seed+4:].strip(b"\0"):
            raise ValueError("Expected exactly one seed page")
        f.seek(STAGE)
        check_records(f, disk, table, [seed], size)


def prepare(source, stage, output):
    if output.resolve() in (stage.resolve(), source.resolve()):
        raise ValueError("Output aliases an input")
    if stage.stat().st_size != STAGE:
        raise ValueError("Wrong VM stage size")
    data = stage.read_bytes()
    if struct.unpack_from("<4sIQ", data, 32) != (b"NXSB", BLOCK, STAGE // BLOCK):
        raise ValueError("Invalid VM stage geometry")
    with source.open("rb") as disk, tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        starts, total = containers(disk)
        # Keep the smallest possible valid resident table. The one in-memory
        # page does not contain any of the three APFS container headers.
        seed = seed_page(starts, total)
        path = Path(tmp) / "vtrace.img"
        with path.open("wb") as f:
            f.write(data)
            table, size = write_records(f, disk, total, [seed], BLOCK + 2)
            f.write(bytes(-f.tell() % 16384))
        with path.open("rb") as f:
            f.seek(STAGE)
            check_records(f, disk, table, [seed], size)
        describe(path)
        path.replace(output)
    print(f"VM resident bytes {output.stat().st_size}, seed page {seed}, backing blocks {total}")
    return seed


def read_set(lines, starts, total):
    """Collect only full backing reads. Reject writes and ambiguous devices."""
    seen = set()
    device = None
    count = 0
    for line in lines:
        match = READ.fullmatch(line.strip())
        if not match:
            raise ValueError("Unexpected event or write in read-only trace")
        dev, sector, length = match.groups()
        if device is None:
            device = dev
        page, remainder = divmod(int(sector), SECTORS)
        if device != dev or remainder or int(length) != SECTORS or page >= total:
            raise ValueError("Invalid device, alignment or backing extent")
        count += 1
        seen.add(page)
    if not seen.issuperset(starts):
        raise ValueError("Trace did not reach all three APFS headers")
    return count, seen


def gaps(reference, total, seen):
    """Return actual requests that the independent phone image could not satisfy."""
    with reference.open("rb") as f:
        f.seek(STAGE)
        header = f.read(HEADER.size)
        if len(header) != HEADER.size:
            raise ValueError("Truncated reference disk")
        magic, unit, count, used, index, records, size = HEADER.unpack(header)
        if (magic, unit, count, index, records) != (MAGIC, BLOCK, total, BLOCK, BLOCK+INDEX.size*total):
            raise ValueError("Reference must be a packed disk of the same geometry")
        if reference.stat().st_size != (STAGE+records+size+16383) & ~16383:
            raise ValueError("Reference size differs from the header")
        f.seek(STAGE+index)
        slots = array("I")
        slots.fromfile(f, total)
        if len(slots)-slots.count(0) != used or not used:
            raise ValueError("Invalid reference page count")
    if any(i < 0 or i >= total for i in seen):
        raise ValueError("Read outside reference disk")
    return {i for i in seen if not slots[i]}


def report(source, trace, reference=None):
    with source.open("rb") as disk:
        starts, total = containers(disk)
    with trace.open(encoding="ascii") as f:
        count, seen = read_set(f, starts, total)
    print(f"{count} backing reads, {len(seen)} distinct pages, {len(seen)*BLOCK} bytes")
    print(f"One seed page ({seed_page(starts, total)}) was resident and is not counted")
    if reference is not None:
        omitted = gaps(reference, total, seen)
        print(f"{len(omitted)} distinct pages absent from reference")
        for label, start, stop in zip(("System", "OS Cryptex", "App Cryptex"), starts, starts[1:]+[total]):
            subset = sorted(i for i in omitted if start <= i < stop)
            print(f"{label}  {len(subset)} missing  first 12 {subset[:12]}")
    return seen


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="mode", required=True)
    build = commands.add_parser("prepare")
    for key in ("source", "stage", "output"):
        build.add_argument(key, type=Path)
    stats = commands.add_parser("report")
    stats.add_argument("source", type=Path)
    stats.add_argument("trace", type=Path)
    stats.add_argument("--reference", type=Path)
    a = parser.parse_args()
    if a.mode == "prepare":
        prepare(a.source, a.stage, a.output)
    else:
        report(a.source, a.trace, a.reference)
