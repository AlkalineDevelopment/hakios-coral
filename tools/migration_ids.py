#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Index read-only 24B156 migrator directories for the local diagnostic."""
import argparse
from pathlib import Path
import plistlib
import re


def table(mounted):
    rel = Path("System/Library/DataClassMigrators")
    entries = []
    for source in sorted((mounted / "root" / rel).glob("*.migrator")):
        folder = source
        if source.is_symlink():
            if source.readlink() != Path("../../../System/Cryptexes/App") / rel / source.name:
                raise ValueError("Unexpected migrator link")
            folder = mounted / "app" / rel / source.name
        if folder.is_symlink() or not folder.is_dir():
            raise ValueError("Missing bundle directory")
        with (folder / "Info.plist").open("rb") as fp:
            info = plistlib.load(fp)
        name = info["CFBundleExecutable"]
        if not re.fullmatch(r"[A-Za-z0-9_.+-]{1,128}", name):
            raise ValueError("Unexpected executable name")
        label = re.sub("[^A-Z0-9]", "", name.upper())[:14]
        entries.append((folder.stat().st_ino, name, label, info["CFBundleIdentifier"]))
    if len(entries) != 57 or any(len({t[i] for t in entries}) != len(entries) for i in (0, 1)):
        raise ValueError("Expected 57 distinct migrators on 24B156")
    return entries


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mounted", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    rows = table(args.mounted)
    with args.output.open("x") as f:
        for index, (inode, exe, text, identifier) in enumerate(rows, 1):
            print(f'{{{inode}ULL,"{exe}","{index:02d} {text}"}},', file=f)
            print(index, identifier)
