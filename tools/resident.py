#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bind a local sparse APFS image to its fixed, preloaded md0 slot."""

import argparse
import hashlib
import struct
from pathlib import Path

ADDRESS = 0xC8000000
MAXIMUM = 1792 << 20
STAGE = 4 << 20
META = struct.Struct("<8sQQ32s8x")


def describe(disk):
    size = disk.stat().st_size
    if not STAGE < size <= MAXIMUM or size % 16384:
        raise ValueError("Expected a 16 KiB aligned resident disk within the RAM budget")
    with disk.open("rb") as stream:
        first = stream.read(4096)
        if struct.unpack_from("<4sIQ", first, 32) != (b"NXSB", 4096, STAGE // 4096):
            raise ValueError("Unexpected stage APFS geometry")
        stream.seek(STAGE)
        sparse = stream.read(64)
        magic, unit, blocks, used, index, data = struct.unpack_from("<16sIQQQQ", sparse)
        if magic in (b"CORALSPARSE2".ljust(16, b"\0"), b"CORALSPARSE3".ljust(16, b"\0"),
                     b"CORALSPARSE4".ljust(16, b"\0"), b"CORALSPARSE5".ljust(16, b"\0")):
            payload, = struct.unpack_from("<Q", sparse, 52)
            minimum = used if magic.startswith(b"CORALSPARSE5") else 3 * used
            if not minimum <= payload <= (4096 + 2) * used:
                raise ValueError("Invalid packed payload size")
        elif magic == b"HAKIOSSPARSE1".ljust(16, b"\0"):
            payload = used * unit
        else:
            raise ValueError("Unknown sparse format")
        if (unit != 4096
                or not 0 < used <= blocks <= (32 << 30) // 4096 or index != 4096
                or data != index + blocks * 4
                or size != (STAGE + data + payload + 16383) & ~16383):
            raise ValueError("Invalid sparse table or extent")
        stream.seek(0)
        digest = hashlib.file_digest(stream, "sha256").digest()
    return META.pack(b"CORALRD1", size, ADDRESS, digest) + first + sparse


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disk", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--kernel", type=Path)
    args = parser.parse_args()
    if args.disk.resolve() == args.output.resolve():
        parser.error("output aliases disk")
    descriptor = describe(args.disk)
    if (descriptor[-64:].startswith(b"CORALSPARSE2") and args.kernel is not None
            and b"coral: LZ4 RAM disk" not in args.kernel.read_bytes()):
        parser.error("Missing XNU packed disk reader")
    if (descriptor[-64:].startswith(b"CORALSPARSE3") and args.kernel is not None
            and b"coral: grouped LZ4" not in args.kernel.read_bytes()):
        parser.error("Missing XNU grouped disk reader")
    if (descriptor[-64:].startswith(b"CORALSPARSE4") and args.kernel is not None
            and b"coral: grouped zlib" not in args.kernel.read_bytes()):
        parser.error("Missing XNU zlib group reader")
    if (descriptor[-64:].startswith(b"CORALSPARSE5") and args.kernel is not None
            and b"coral: grouped Zstd" not in args.kernel.read_bytes()):
        parser.error("Missing XNU Zstd group reader")
    args.output.write_bytes(descriptor)
    print(f"Resident disk at {ADDRESS:#x}, {args.disk.stat().st_size} bytes")
