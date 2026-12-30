#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check this phone's own audio DSP firmware and pack it for the kernel.

The files come from the vendor partition of the build the phone runs and belong
in the private lab. Each is packed by itself, as LZ4 without a frame: the unpacked
12.2 MiB would not fit into the boot image beside the rest."""
import argparse
import hashlib
from pathlib import Path
import struct

from firmware_pack import check, header, pack, unpack  # noqa: F401

MEMORY, MEMORY_BYTES = 0x8BE00000, 0x01E00000   # pil_adsp_region of the factory device tree
DIGEST = "3a4dbcc4c4659b61e659c5a5216522f79be304ac2eaaa72cfbfd38420ef482d6"


def files(directory):
    """The header and every loadable segment, checked against the header."""
    header = (directory / "adsp.mdt").read_bytes()
    if header[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<I", header, 28)[0] != 52:
        raise ValueError("adsp.mdt is no such header")
    count, = struct.unpack_from("<H", header, 44)
    if not 3 <= count <= 48 or 52 + 32 * count > len(header) or len(header) > 16384:
        raise ValueError("Unexpected number of segments")
    found, end = [("adsp.mdt", header)], MEMORY
    for i in range(count):
        kind, _, _, physical, size, memory, flags, _ = struct.unpack_from("<8I", header, 52 + 32 * i)
        if kind != 1 or flags >> 24 & 7 == 2 or not memory:
            continue
        if physical < end or physical % 8 or size > memory or physical + memory > MEMORY + MEMORY_BYTES:
            raise ValueError(f"Segment {i} is out of place")
        end = physical + memory
        if size:
            data = (directory / f"adsp.b{i:02}").read_bytes()
            if len(data) != size:
                raise ValueError(f"Segment {i} has {len(data)} bytes, the header says {size}")
            found.append((f"adsp.b{i:02}", data))
    return found


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    listing = files(args.firmware)
    if hashlib.sha256(b"".join(data for _, data in listing)).hexdigest() != DIGEST:
        raise SystemExit("Not the pinned audio firmware")
    table, data = pack(listing)
    args.image.write_bytes(data)
    args.header.write_text(header("adsp", "adsp_firmware.py", table, args.image.resolve()))
