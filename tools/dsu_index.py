#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a private, fixed-size digest index for the 24B156 system disk."""
import argparse
import hashlib
import json
import os
from pathlib import Path

from ios_sparse import containers
from ipsw_inventory import KNOWN

CHUNK = 65536
PAGES = (2263552, 1508352, 4096)
REBUILT = (11 << 18, *PAGES[1:])     # tools/rebuild_disk.py


def generate(root, header):
    receipt = json.loads((root / "inputs.json").read_text())
    if receipt["archive"] != KNOWN["24B156"][2]:
        raise ValueError("Expected 24B156 restore receipt")
    disk = root / "test/system.apfs"
    if not disk.is_file() or disk.is_symlink() or header.exists():
        raise ValueError("Expected a regular disk file and a new private header")
    pages = tuple(receipt.get("pages", PAGES))
    if pages not in (PAGES, REBUILT):
        raise ValueError("Unexpected disk layout")
    digest = hashlib.sha256()
    with disk.open("rb") as f:
        starts, total = containers(f)
        if tuple(b - a for a, b in zip(starts, starts[1:] + [total])) != pages:
            raise ValueError("Unexpected 24B156 APFS geometry")
        f.seek(0)
        with header.open("x") as out:
            out.write("static const unsigned char coral_hashes[][32]={\n")
            for _ in range(total // 16):
                buf = f.read(CHUNK)
                if len(buf) != CHUNK:
                    raise ValueError("Short APFS source")
                digest.update(buf)
                h = hashlib.sha256(buf).hexdigest()
                out.write('"' + ''.join('\\x' + h[i:i+2] for i in range(0, 64, 2)) + '",\n')
            out.write("};\n")
            if f.read(1) or digest.hexdigest() != receipt["disk"]:
                raise ValueError("Source differs from verified disk")
    print(f"Verified all {total*4096} bytes, {total//16} independent 64 KiB digests")


if __name__ == "__main__":
    os.umask(0o077)
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("root", type=Path)
    cli.add_argument("header", type=Path)
    args = cli.parse_args()
    generate(args.root, args.header)
