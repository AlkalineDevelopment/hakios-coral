#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a RAM-only Linux initramfs with the selected Coral image."""
import argparse
import gzip
import hashlib
import os
import struct
from pathlib import Path


def archive(init, image, *, usb_image=False, disk=None):
    data = bytearray()

    def add(name, mode, content=b"", major=0, minor=0):
        fields = (len(data) + 1, mode, 0, 0, 1, 0, len(content), 0, 0, major, minor, len(name) + 1, 0)
        data.extend(b"070701" + b"".join(b"%08x" % f for f in fields))
        data.extend(name.encode() + b"\0")
        data.extend(bytes(-len(data) % 4))
        data.extend(content)
        data.extend(bytes(-len(data) % 4))

    if init[:6] != b"\x7fELF\x02\x01" or init[18:20] != b"\xb7\x00":
        raise ValueError("expected arm64 init")
    if (len(image) < 64 or len(image) > 64 << 20 or image[56:60] != b"ARM\x64"
            or struct.unpack_from("<QQQ", image, 8) != (0x80000, len(image), 10)):
        raise ValueError("unexpected Image")
    for directory in ("sys", "dev", "proc", "config", "usb"):
        add(directory, 0o40755)
    add("dev/console", 0o20600, major=5, minor=1)
    add("init", 0o100700, init)
    if disk is not None:
        from resident import META, describe
        meta = describe(disk)
        if usb_image or image.count(meta) != 1:
            raise ValueError("Image and resident disk do not match")
        _, length, address, digest = META.unpack_from(meta)
        add("Image", 0o100400, image)
        add("ram.usb", 0o100400, struct.pack("<8sQQ32s", b"CORALUSB", length, address, digest))
    elif usb_image:
        # The receiver only accepts the exact local image reviewed at build time.
        add("ram.usb", 0o100400, struct.pack(
            "<8sQQ32s", b"CORALUSB", len(image), 0, hashlib.sha256(image).digest()
        ))
    else:
        add("Image", 0o100400, image)
    add("TRAILER!!!", 0)
    data.extend(bytes(-len(data) % 512))
    return gzip.compress(data, compresslevel=2, mtime=0)


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("init", "image", "output"):
        parser.add_argument(name, type=Path)
    transport = parser.add_mutually_exclusive_group()
    transport.add_argument("--usb-image", action="store_true")
    transport.add_argument("--disk", type=Path)
    args = parser.parse_args()
    if any(args.output.resolve() == f.resolve() for f in (args.init, args.image, args.disk) if f):
        parser.error("output would overwrite an input")
    args.output.write_bytes(archive(args.init.read_bytes(), args.image.read_bytes(),
                                    usb_image=args.usb_image, disk=args.disk))
