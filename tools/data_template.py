#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Validate the private mkvarapfs sparse image and emit only allocated pages."""
import argparse
import hashlib
from pathlib import Path
import struct

BLOCK = 4096
COUNTS = (524287, 4194303)     # The first 2 GiB volume and the 16 GiB one


def compile_data(template, output):
    raw = template.read_bytes()
    magic, version, block, count, nruns, reserved, check = struct.unpack_from("<8sIIQIIQ", raw)
    if (magic, version, block, reserved) != (b"HKVAPFS1", 1, BLOCK, 0) or count not in COUNTS:
        raise ValueError("unexpected APFS geometry")
    if not 0 < nruns <= 128 or len(raw) > 1024 * 1024:
        raise ValueError("unexpected APFS template size")
    h = 0xcbf29ce484222325
    for b in raw[40:]:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    if h != check:
        raise ValueError("APFS template checksum")
    payload = raw[40 + 16 * nruns:]
    runs = []
    end = pos = 0
    for i in range(nruns):
        first, n = struct.unpack_from("<QQ", raw, 40 + i * 16)
        if not n or first < end or first + n > count or (not i and first):
            raise ValueError("invalid APFS extent")
        runs.append((first, n, pos))
        end = first + n
        pos += n
    if len(payload) != pos * BLOCK or struct.unpack_from("<4sIQ", payload, 32) != (b"NXSB", BLOCK, count):
        raise ValueError("invalid APFS container")
    with output.open("x") as f:
        print("static const struct { unsigned page,count,offset; } coral_var_seed[]={", file=f)
        for first, n, at in runs:
            print(f"{{{first},{n},{at}}},", file=f)
        print("};\nstatic const uint8_t coral_var_image[]={", file=f)
        for i in range(0, len(payload), 64):
            print(",".join(map(str, payload[i:i+64])) + ",", file=f)
        print("};", file=f)
    print(f"APFS Data {count} pages, {nruns} runs, {pos} initialized pages, {hashlib.sha256(raw).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("template", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    compile_data(args.template, args.header)
