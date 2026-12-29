#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Index read-only 24B156 migrator and app directories for local diagnostics."""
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


def _bundles(parent, suffix):
    if parent.is_symlink() or not parent.is_dir():
        return
    for folder in parent.iterdir():
        if folder.suffix != suffix or folder.is_symlink() or not folder.is_dir():
            continue
        manifest = folder / "Info.plist"
        if manifest.is_symlink() or not manifest.is_file():
            continue
        with manifest.open("rb") as f:
            info = plistlib.load(f)
        exe = info.get("CFBundleExecutable")
        if not info.get("CFBundleIdentifier") or not isinstance(exe, str) or not exe or "/" in exe:
            continue
        binary = folder / exe
        if not binary.is_symlink() and binary.is_file():
            yield folder


def manifest_directories(root):
    """Sample fixed System-volume roots without rewalking the entire restore."""
    folders = list(_bundles(root / "System/Library/ExtensionKit/Extensions", ".appex"))
    for parent in ("Applications", "private/var/staged_system_apps"):
        for app in _bundles(root / parent, ".app"):
            folders.append(app)
            folders.extend(_bundles(app / "PlugIns", ".appex"))
    entries = {}
    for folder in folders:
        inode = folder.stat().st_ino
        if not inode or inode in entries:
            raise ValueError("Ambiguous system bundle directory")
        entries[inode] = int(folder.suffix == ".appex")
    return sorted(entries.items())


def write_manifests(mounted, output):
    entries = manifest_directories(mounted / "root")
    extensions = sum(kind for _, kind in entries)
    if not 0 < extensions < len(entries) <= 4096:
        raise ValueError("Missing or oversized System manifest inventory")
    # Do not embed any app names, paths or identifiers.
    with output.open("x") as f:
        for inode, kind in entries:
            print(f"{{{inode}ULL,{kind}}},", file=f)
    print(f"System manifest directories: {len(entries)-extensions} apps, {extensions} extensions")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("mounted", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--manifests", type=Path)
    args = p.parse_args()
    rows = table(args.mounted)
    with args.output.open("x") as f:
        for index, (inode, exe, text, identifier) in enumerate(rows, 1):
            print(f'{{{inode}ULL,"{exe}","{index:02d} {text}"}},', file=f)
            print(index, identifier)
    if args.manifests:
        write_manifests(args.mounted, args.manifests)
