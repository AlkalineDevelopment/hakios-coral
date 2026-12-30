#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check this phone's own Wi-Fi firmware and pack it for the kernel.

Google keeps the Wi-Fi part's program, its board file and the list of its service
on the vendor partition, not beside the modem's image. The files belong in the
private lab. Without a folder the header lists nothing."""
import argparse
import hashlib
from pathlib import Path

from firmware_pack import header, pack

# The Wi-Fi driver's name for a file, Google's name and its SHA-256 in TP1A.221005.002.B2.
FILES = (
    ("wlanmdsp.mbn", "wlanmdsp.mbn", "490823eaf6a294b634e0a12c7d030089ade2300104d730b6b4705621719ee6ac"),
    ("bdwlan-coral.bin", "bdwlan-coral.bin", "4d317287832633575601c3d0330688d2f769ada03e2a5637d47e3e9fdc71089a"),
    ("modemuw.jsn", "modemuw.jsn", "e75d94b61df3e86c5b3f7a976d93f726cb85f2b897a8ea80a0924b9bb9c1a3bf"),
    # Bluetooth's, on the same chip
    ("crbtfw21.tlv", "crbtfw21.tlv", "8935c62aa9d0e0e27bafa1544772ba056983e11fc279069566a9d630962fafc9"),
    ("crnv21.bin", "crnv21.bin", "36b04174032a566b9c042e4be3629c753da7693d311e5f7f387ff61da875c8fc"),
)


def files(directory):
    found = []
    for name, source, digest in FILES:
        data = (directory / source).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"{source} is not the one of the build on the phone")
        found.append((name, data))
    return found


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path)
    parser.add_argument("firmware", type=Path, nargs="?")
    parser.add_argument("image", type=Path, nargs="?")
    args = parser.parse_args()
    table = []
    if args.firmware:
        table, data = pack(files(args.firmware))
        args.image.write_bytes(data)
    args.header.write_text(header("wlan", "wlan_firmware.py", table, args.image and args.image.resolve()))
