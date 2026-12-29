#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check this phone's own GPU firmware and write the private header the kernel embeds.

The four files come from the vendor image of the same build the phone runs. Sizes
and SHA-256 are fixed here. The output belongs in the private build directory."""
import argparse
import hashlib
from pathlib import Path
import struct

FILES = {
    "a640_gmu.bin": (37680, "3ff0c02708bbe78641db887fa62f3a7f9337934d0c2ce0b961ef7c43172591d2"),
    "a630_sqe.fw": (32136, "36298bd53ea3666413d288a3a3f5266f67fcb6db038a0a481af5869d1c17859c"),
    "a640_zap.mdt": (6860, "42d7df99b53b91f52995a59bb896cfd5decd5a52f798a77301f1a44c853ef20b"),
    "a640_zap.b02": (1968, "e24a4f483b71ea19715910f01e1abf94280756df731cad05df48fd7714e34198"),
}
ZAP_BYTES = 0x2000


def gmu_blocks(raw):
    """Address and length of every block. All have to land in a place the core maps."""
    at, blocks = 0, []
    while at < len(raw):
        address, size = struct.unpack_from("<II", raw, at)
        at += 16
        homes = ((0, 0x4000), (0x40000, 0x44000), (0x4000, 0x40000), (0x44000, 0x80000))
        if not size or size % 4 or address % 4 or size > len(raw) - at:
            raise ValueError(f"GMU block at {at - 16:#x}")
        if not any(a <= address and address + size <= b for a, b in homes):
            raise ValueError(f"GMU block for {address:#x}")
        blocks.append((address, size))
        at += size
    if not blocks or blocks[0][0] != 0:
        raise ValueError("no GMU boot block")
    return blocks


def zap_segment(meta, segment):
    """One relocatable segment at the start of the reserved region, nothing else."""
    if meta[:5] != b"\x7fELF\x01" or struct.unpack_from("<HH", meta, 0x2A) != (32, 3):
        raise ValueError("zap metadata")
    offset, = struct.unpack_from("<I", meta, 0x1C)
    load = []
    for i in range(3):
        kind, _, _, physical, size, memory, flags, _ = struct.unpack_from("<8I", meta, offset + 32 * i)
        if kind == 1:
            load.append((physical, size, memory, flags >> 27 & 1, flags >> 24 & 7))
    if len(load) != 1:
        raise ValueError("zap segments")
    physical, size, memory, relocatable, hashed = load[0]
    if not relocatable or hashed == 2 or size != len(segment) or not size <= memory <= ZAP_BYTES:
        raise ValueError("zap segment layout")


def load(directory):
    raw = {}
    for name, (size, digest) in FILES.items():
        data = (directory / name).read_bytes()
        if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"{name} is not the pinned file")
        raw[name] = data
    gmu_blocks(raw["a640_gmu.bin"])
    zap_segment(raw["a640_zap.mdt"], raw["a640_zap.b02"])
    # The word after the file's own first one carries the microcode version.
    if struct.unpack_from("<I", raw["a630_sqe.fw"], 4)[0] & 0xFFF < 0x190:
        raise ValueError("SQE microcode is too old")
    return raw


def write(raw, output):
    fields = (("gmu", "a640_gmu.bin"), ("sqe", "a630_sqe.fw"), ("zap_meta", "a640_zap.mdt"), ("zap", "a640_zap.b02"))
    with output.open("x") as f:
        print("// Private build input. Never commit or publish.\n#pragma once", file=f)
        for field, name in fields:
            words = struct.unpack(f"<{len(raw[name]) // 4}I", raw[name])
            print(f"static const uint32_t coral_gpu_{field}[]={{", file=f)
            for i in range(0, len(words), 16):
                print(",".join(f"{w:#x}" for w in words[i:i + 16]) + ",", file=f)
            print("};", file=f)
        print("static const struct coral_gpu_image coral_gpu_files={", file=f)
        for field, _ in fields:
            print(f"    .{field}=coral_gpu_{field},.{field}_bytes=sizeof(coral_gpu_{field}),", file=f)
        print("};", file=f)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("header", type=Path, nargs="?", help="omit to check only")
    args = parser.parse_args()
    files = load(args.firmware)
    if args.header:
        write(files, args.header)
    print("GPU firmware", len(gmu_blocks(files["a640_gmu.bin"])), "GMU blocks,",
          sum(map(len, files.values())), "bytes, 4 files match")
