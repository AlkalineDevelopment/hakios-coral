#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check this phone's own video firmware and pack it for the kernel (drivers/venus.c).

The files come from the vendor partition of the build the phone runs and belong in the private lab."""
import argparse
import hashlib
from pathlib import Path
import struct

from firmware_pack import header, pack

MEMORY_BYTES = 0x500000     # pil_video_region of the factory device tree
DIGEST = "bbf4840f8b6b366532c3c005f5673ab495676455afef12ba4d1fc86bc947e281"


def files(directory):
    """The header and every loadable segment, checked against the header."""
    head = (directory / "venus.mdt").read_bytes()
    if head[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<I", head, 28)[0] != 52 or len(head) > 16384:
        raise ValueError("venus.mdt is no such header")
    count, = struct.unpack_from("<H", head, 44)
    if not 3 <= count <= 32 or 52 + 32 * count > len(head):
        raise ValueError("Unexpected number of segments")
    found, low, high = [("venus.mdt", head)], 1 << 32, 0
    for i in range(count):
        kind, _, _, physical, size, memory, flags, _ = struct.unpack_from("<8I", head, 52 + 32 * i)
        if kind != 1 or flags >> 24 & 7 == 2 or not memory:
            continue
        if physical < high or size > memory:
            raise ValueError(f"Segment {i} is out of place")
        low, high = min(low, physical), physical + memory
        if size:
            data = (directory / f"venus.b{i:02}").read_bytes()
            if len(data) != size:
                raise ValueError(f"Segment {i} has {len(data)} bytes, the header says {size}")
            found.append((f"venus.b{i:02}", data))
    if high - low > MEMORY_BYTES:
        raise ValueError("More than the phone has set aside")
    return found


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    listing = files(args.firmware)
    if hashlib.sha256(b"".join(data for _, data in listing)).hexdigest() != DIGEST:
        raise SystemExit("Not the pinned video firmware")
    table, data = pack(listing)
    args.image.write_bytes(data)
    args.header.write_text(header("venus", "venus_firmware.py", table, args.image.resolve()))
