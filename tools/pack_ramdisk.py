#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Omit zero-filled 4 KiB pages in transit. md0 still receives every byte."""

import argparse
import struct
from pathlib import Path

PAGE = 4096
MAX = 64 << 20


def pack(data):
    if not 0 < len(data) <= MAX or len(data) % 16384 or data[32:36] != b"NXSB":
        raise ValueError("Expected a 16 KiB aligned APFS RAM disk of at most 64 MiB")
    zero = bytes(PAGE)
    pages = len(data) // PAGE
    flags = bytearray((pages + 15) & ~15)
    body = bytearray()
    for i in range(pages):
        page = data[i * PAGE : (i + 1) * PAGE]
        if page != zero:
            flags[i] = 1
            body.extend(page)
    return struct.pack("<8sII", b"CORALZP1", pages, sum(flags)) + flags + body


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    if args.source.resolve() == args.destination.resolve():
        parser.error("Input and output must differ")
    data = args.source.read_bytes()
    encoded = pack(data)
    args.destination.write_bytes(encoded)
    print(f"RAM disk {len(data)} bytes, {len(encoded)} bytes in transit")
