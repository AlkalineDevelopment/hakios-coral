#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check this phone's own sensor processor firmware and pack it for the kernel.

The files come from the vendor partition of the build the phone runs and belong
in the private lab. The header lists them, the image holds one after the other, each packed."""
import argparse
import hashlib
from pathlib import Path
import struct

from firmware_pack import header, pack

MEMORY, MEMORY_BYTES = 0x9AB00000, 0x01800000   # pil_slpi_region of the factory device tree
DIGEST = "3609ab1c4488970ec9986bc2ccf29610090881455fe45afa6abd6cfdcb4a4ed3"


def files(directory):
    """The header and every loadable segment, checked against the header."""
    header = (directory / "slpi.mdt").read_bytes()
    if header[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<I", header, 28)[0] != 52:
        raise ValueError("slpi.mdt is no such header")
    count, = struct.unpack_from("<H", header, 44)
    if not 3 <= count <= 48 or 52 + 32 * count > len(header) or len(header) > 16384:
        raise ValueError("Unexpected number of segments")
    found, end = [("slpi.mdt", header)], MEMORY
    for i in range(count):
        kind, _, _, physical, size, memory, flags, _ = struct.unpack_from("<8I", header, 52 + 32 * i)
        if kind != 1 or flags >> 24 & 7 == 2 or not memory:
            continue
        if physical < end or size > memory or physical + memory > MEMORY + MEMORY_BYTES:
            raise ValueError(f"Segment {i} is out of place")
        end = physical + memory
        if size:
            data = (directory / f"slpi.b{i:02}").read_bytes()
            if len(data) != size:
                raise ValueError(f"Segment {i} has {len(data)} bytes, the header says {size}")
            found.append((f"slpi.b{i:02}", data))
    return found


# /sys/devices/soc0 as Android shows it on a Pixel 4 XL from the shop. The
# processor picks the chips' settings by it.
IDENTITY = {"soc_id": "339", "hw_platform": "OEM", "platform_subtype": "Unknown", "platform_subtype_id": "0",
            "platform_version": "327720", "revision": "2.2", "machine": "SM8150", "family": "Snapdragon", "vendor": "Qualcomm"}


def settings(directory):
    """What it asks for as files: the vendor partition's configuration, and who it is."""
    found = {f"sys/devices/soc0/{name}": (value + "\n").encode() for name, value in IDENTITY.items()}
    for path in sorted((directory / "config").glob("*.json")):
        found[f"vendor/etc/sensors/config/{path.name}"] = path.read_bytes()
    if len(found) < 60 or any(len(name) > 120 or len(data) > 65536 for name, data in found.items()):
        raise ValueError("Unexpected sensor settings")
    names = sorted(found)
    return ([("sensors/manifest", "".join(name + "\n" for name in names).encode())] +
            [("sensors/" + name, found[name]) for name in names])


def digest(found):
    """The sum of all files one after the other, each from a multiple of 16 bytes on."""
    image = bytearray()
    for _, data in found:
        image += bytes(-len(image) % 16) + data
    return hashlib.sha256(image).hexdigest()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("settings", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    found = files(args.firmware) + settings(args.settings)
    if digest(found) != DIGEST:
        raise SystemExit("Not the pinned sensor firmware")
    listing, data = pack(found)
    args.image.write_bytes(data)
    args.header.write_text(header("slpi", "slpi_firmware.py", listing, args.image.resolve()))
