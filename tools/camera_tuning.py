#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make the cameras' colours for iOS's side out of this phone's own tuning files.

The files are com.google.tuned.pixel4_imx363_wide, imx481_tele and imx520_front.bin
of the vendor partition, in the format camera_sensors.py describes. They and what
this makes of them are Google's and Qualcomm's and belong in the private lab.

Three things are taken: the colour matrices (cc13), the light the lens loses
towards the corners (lsc34) and how the sensor sees grey under known lights
(refPtV1). The layout of the records and of the result ("RWCISP02") is that of
HakiOS's and iPadOS-nabu's camtuning.py, see NOTICE.md."""
import argparse
import hashlib
import math
from pathlib import Path
import struct

import camera_sensors

SENSORS = (
    ("imx363", "wide", "016717d53c7f446a27a7aeab225e76ed6f527f92d98a344b54cb4abc25151d3f"),
    ("imx481", "tele", "5f60cc378b64c90cd30fa5e86b20f9fa059f87f338b6fc8560d919ab70c44e7b"),
    ("imx520", "front", "bf557f1428dd11d8d60b650e026a10ff7265d850965c31635bcc997c8626638f"),
)
GRID = 17 * 13
MATRIX = "<f4xf4x9f"
SHADING = "<f4xf4x" + f"{GRID}f4x" * 4
SAME = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)
# Which of the tables goes with each reference light.
KELVIN = (10000, 7500, 6500, 5000, 4150, 4000, 3800, 2850, 2300, 1900)


def trees(module, name, record):
    """Every tree of one kind: [(light from, to, [(kelvin from, to, values)])]"""
    regions = struct.Struct("<f4xf4xf4xf4x2Q")
    for number, found in module.names:
        if found != f"mod_{name}_aec_data":
            continue
        tree = []
        for least, most, _, _, count, below in regions.iter_unpack(module.value[number]):
            data = module.value[below]
            if not 1 <= count <= 6 or len(data) % count or len(data) // count < struct.calcsize(record):
                raise ValueError(f"A tree of {name} is not as expected")
            ranges = []
            for at in range(count):
                values = struct.unpack_from(record, data, len(data) // count * at)
                if not all(math.isfinite(x) for x in values) or values[0] > values[1]:
                    raise ValueError(f"A number in {name} is not one")
                ranges.append((values[0], values[1], values[2:]))
            tree.append((least, most, ranges))
        if not 1 <= len(tree) <= 6:
            raise ValueError(f"A tree of {name} is empty or too large")
        yield tree


def matrices(module):
    """The first tree that is not only ones on the diagonal, or None."""
    for tree in trees(module, "cc13", MATRIX):
        values = [v for _, _, ranges in tree for _, _, v in ranges]
        if any(v != SAME for v in values):
            for v in values:
                if any(abs(sum(v[row * 3:row * 3 + 3]) - 1) > 0.02 for row in range(3)):
                    raise ValueError("A colour matrix changes grey")
            return tree
    return None


def shading(module):
    tree = next(trees(module, "lsc34", SHADING))
    if any(not 0.5 < x < 16 for _, _, ranges in tree for _, _, v in ranges for x in v):
        raise ValueError("A lens gain is out of range")
    return tree


def lights(module):
    points = list(struct.iter_unpack("<f4xf4x", module.value[module.first("refPtV1")]))[3:]
    points = [p for p in points if all(math.isfinite(x) and x > 0 for x in p)]
    if len(points) != len(KELVIN):
        raise ValueError("Expected ten reference lights")
    return [(*p, k) for p, k in zip(points, KELVIN)]


def pack(colour, lens, refs):
    out = bytearray(b"RWCISP02")
    for tree in (colour, lens):
        out += struct.pack("<I", len(tree))
        for least, most, ranges in tree:
            out += struct.pack("<2fI", least, most, len(ranges))
            for low, high, values in ranges:
                out += struct.pack(f"<2f{len(values)}f", low, high, *values)
    out += struct.pack("<I", len(refs))
    for ref in refs:
        out += struct.pack("<3f", *ref)
    return bytes(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", type=Path)
    parser.add_argument("header", type=Path, nargs="?")
    args = parser.parse_args()
    text, colour = ["// Private: made by tools/camera_tuning.py. Not part of the repository.", "#pragma once"], None
    for name, place, digest in SENSORS:
        data = (args.folder / f"com.google.tuned.pixel4_{name}_{place}.bin").read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"{name}: not this phone's file")
        module = camera_sensors.Module(data)
        # The front camera's are all neutral: Google makes its colours elsewhere. The rear one's
        # sensor is of the same maker and generation.
        own = matrices(module)
        colour = own or colour
        packed = pack(colour, shading(module), lights(module))
        print(f"{name}: {len(packed)} bytes, matrices {'its own' if own else 'of the one before'}")
        text.append(f"static const unsigned char coral_tuning_{name}[]={{{','.join(map(str, packed))}}};")
    if args.header:
        args.header.write_text("\n".join(text) + "\n")


if __name__ == "__main__":
    main()
