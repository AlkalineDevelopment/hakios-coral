#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare the in-memory rewrite of the 24B156 shared cache for the phone kernel.

pacstrip from the pinned HakiOS checkout rewrites a temporary copy of the
mounted cache. The C tool compares that copy with the installed System disk,
writes a table bound to the digest index and reads the cache back through the
kernel's own function. The disk, its index and the mount stay as they are.
"""
import argparse
import filecmp
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import tempfile

from dsu_index import PAGES
from ios_sparse import containers
from ipsw_inventory import KNOWN

TOOLS = Path(__file__).resolve().parent
CACHE = "System/Library/Caches/com.apple.dyld"
PREFIX = "dyld_shared_cache_arm64e"
# launchd stops the boot if corecrypto's hash of its own code differs. The
# two values fips26.py needs are not known for 24B156, so this code stays.
KEEP = ("/usr/lib/system/libcorecrypto.dylib",)
SKIP = (".symbols", ".atlas", ".map")


def flags():
    if os.uname().sysname != "Darwin":
        return []
    ssl = subprocess.check_output(["brew", "--prefix", "openssl@3"], text=True).strip()
    return ["-D_DARWIN_C_SOURCE", f"-I{ssl}/include", f"-L{ssl}/lib"]


def build(common, index, out):
    """The pinned pacstrip, and the table tool with the kernel's APFS reader."""
    extra = flags()
    fs = common / "fs/apfs"
    pacstrip, table = out / "pacstrip", out / "cache_rewrite"
    base = ["clang", "-std=gnu11", "-O2", "-D_DEFAULT_SOURCE", *extra]
    subprocess.run([*base, common / "arch/arm64/tools/pacstrip.c", "-lcrypto", "-o", pacstrip], check=True)
    # As in the pinned tools/apfs/build-tool.sh, with our own main program.
    inflate = out / "apfs_deflate.o"
    subprocess.run([*[f for f in base if not f.startswith("-L")], "-Wno-sign-compare",
                    f"-I{common / 'tools/apfs/host-shim'}", "-c", fs / "apfs_deflate.c", "-o", inflate], check=True)
    libs = []
    for name in ("apfs_lib", "apfs_zbitmap"):
        libs.append(out / f"{name}.o")
        subprocess.run([*[f for f in base if not f.startswith("-L")], f"-I{fs}", "-c", fs / f"{name}.c",
                        "-o", libs[-1]], check=True)
    subprocess.run([*base, "-Wall", "-Wextra", "-Werror", f"-I{fs}", f"-I{index.parent}",
                    TOOLS / "cache_rewrite.c", inflate, *libs, "-lz", "-lcrypto", "-o", table], check=True)
    return pacstrip, table


def executable(path):
    """Does this cache file map code? The page with its own header is always r-x."""
    with path.open("rb") as f:
        head = f.read(24)
        if len(head) != 24 or head[:16] != b"dyld_v1  arm64e\0":
            raise ValueError(f"{path.name}: unexpected header")
        at, count = struct.unpack_from("<II", head, 16)
        if not 0 < count <= 64:
            raise ValueError(f"{path.name}: unexpected mappings")
        f.seek(at)
        maps = f.read(32 * count)
    if len(maps) != 32 * count:
        raise ValueError(f"{path.name}: short mapping table")
    return any((m[3] | m[4]) & 4 and (i or m[1] != 16384 or m[2])
               for i, m in enumerate(struct.iter_unpack("<QQQII", maps)))


def unchanged(names, derived):
    """Files that iOS stores compressed have no blocks for the table to name.

    That is safe only for a file without code which pacstrip left alone.
    24B156 stores its shared link-edit data this way.
    """
    out = []
    for path in names:
        if not path.stat().st_flags & stat.UF_COMPRESSED:
            continue
        if executable(path) or not filecmp.cmp(path, Path(derived) / path.name, shallow=False):
            raise ValueError(f"{path.name} is compressed and would have to change")
        out.append(path.name)
    return out


def rewrite(programs, disk, part, mount, scratch, header, receipt, keep):
    """PART is the first page and the page count of the container that holds the cache."""
    pacstrip, table = programs
    source = (mount / CACHE).resolve(strict=True)
    names = sorted(p for p in source.iterdir()
                   if p.name.startswith(PREFIX) and not p.name.endswith(SKIP))
    if not names or names[0].name != PREFIX or any(p.is_symlink() or not p.is_file() for p in names):
        raise ValueError("Expected the mounted arm64e shared cache")
    need = sum(p.stat().st_size for p in names)
    if shutil.disk_usage(scratch).free < need + (2 << 30):
        raise ValueError(f"The temporary cache copy needs {need} bytes and a 2 GiB margin")
    with tempfile.TemporaryDirectory(dir=scratch, prefix="cache-") as derived:
        log = subprocess.run([pacstrip, "cache", derived, *names], check=True, text=True,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
        # pacstrip only warns about code it cannot place. Stop on it here.
        if "warning:" in log or "bad mapping table" in log:
            raise ValueError("pacstrip could not place all code sections")
        subprocess.run([table, disk, str(part[0]), str(part[1]), "/" + CACHE, derived,
                        header, receipt, *keep,
                        *("=" + n for n in unchanged(names, derived))], check=True)


def generate(root, common, index, header, receipt):
    inputs = json.loads((root / "inputs.json").read_text())
    disk = root / "test/system.apfs"
    if inputs["archive"] != KNOWN["24B156"][2] or disk.is_symlink() or not disk.is_file():
        raise ValueError("Expected the 24B156 restore receipt and its System disk")
    with disk.open("rb") as f:
        starts, total = containers(f)
    if tuple(b - a for a, b in zip(starts, starts[1:] + [total])) != PAGES:
        raise ValueError("Unexpected 24B156 APFS geometry")
    # The first stage must never find the receipt of an earlier table.
    receipt.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(dir=root / "test", prefix="rewrite-") as tmp:
        work = Path(tmp)
        programs = build(common, index, work)
        rewrite(programs, disk, (starts[1], PAGES[1]), root / "mounted/os", work,
                work / "table.h", work / "receipt.json", KEEP)
        shutil.move(work / "table.h", header)
        shutil.move(work / "receipt.json", receipt)


if __name__ == "__main__":
    os.umask(0o077)
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("root", type=Path, help="private 24B156 directory")
    cli.add_argument("common", type=Path, help="pinned HakiOS checkout")
    cli.add_argument("index", type=Path, help="coral_index.h from the same build")
    cli.add_argument("header", type=Path)
    cli.add_argument("receipt", type=Path)
    args = cli.parse_args()
    if args.header.exists():
        raise SystemExit("Refusing to replace an existing table")
    generate(args.root, args.common, args.index.resolve(strict=True), args.header, args.receipt)
