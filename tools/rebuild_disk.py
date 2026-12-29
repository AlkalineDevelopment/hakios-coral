#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the phone's iOS disk from the verified 24B156 disk, with its changes on disk.

The originals are never written. In a private copy
* every arm64e program goes through pacstrip, in place, so owners and modes stay,
* the shared cache gets the bytes that the kernel's own table would give it,
* the 50 staged apps move to /Applications and their placeholders go.
macOS edits the System volume. The kernel's APFS reader checks the result.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import struct
import subprocess
import tempfile

import cache_rewrite
from dsu_index import PAGES, REBUILT as NEW
from ios_sparse import containers
from ipsw_inventory import KNOWN

PAGE = 4096
GROUP = 65536
ROOT_PAGES = NEW[0]         # 11 GiB. The programs are stored plain, which also makes them quicker to page in
STAGED, PLACES = "private/var/staged_system_apps", "System/Library/AppPlaceholders"
# PosterBoard takes a wallpaper app without a placeholder for a removed one.
POSTERS = {"AegirProxyApp.app", "EmojiPoster.app", "GradientPoster.app", "KaleidoscopePosterApp.app",
           "PridePosterApp.app", "UnityPosterApp.app", "WeatherPosterApp.app"}
APPLY = '''
#include <stdio.h>
#include <stdlib.h>
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#pragma clang diagnostic ignored "-Wunterminated-string-initialization"
#include "coral_rewrite.h"
#include "table.h"
int main(int argc,char **argv)
{
    static uint8_t group[CORAL_REWRITE_CHUNK];
    const struct coral_rewrite_table t={coral_code_runs,coral_patch_runs,(const uint8_t *)coral_patch_data,
        sizeof(coral_code_runs)/sizeof(coral_code_runs[0]),
        sizeof(coral_patch_runs)/sizeof(coral_patch_runs[0]),sizeof(coral_patch_data)};
    (void)coral_rewrite_index;
    if (argc!=3) return 2;
    unsigned g=(unsigned)strtoul(argv[1],NULL,10),end=g+(unsigned)strtoul(argv[2],NULL,10);
    for (;g<end;g++) {
        if (fread(group,1,sizeof(group),stdin)!=sizeof(group)) return 1;
        coral_rewrite_group(&t,g,group);
        if (fwrite(group,1,sizeof(group),stdout)!=sizeof(group)) return 1;
    }
    return fflush(stdout)!=0;
}
'''


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], check=True, **kwargs)


def output(*args):
    return run(*args, stdout=subprocess.PIPE).stdout


class Volume:
    """A private raw container, grown to its new size and mounted writable."""
    def __init__(self, image, point):
        self.image, self.point, self.disk = image, point, None

    def __enter__(self):
        text = output("hdiutil", "attach", "-nomount", "-readwrite", "-noverify", "-noautofsck",
                      "-imagekey", "diskimage-class=CRawDiskImage", self.image).decode()
        rows = [line.split()[0] for line in text.splitlines() if line.startswith("/dev/")]
        self.disk = rows[0]
        volume, = [r for r in rows if re.fullmatch(r"/dev/disk\d+s1", r)]
        run("diskutil", "apfs", "resizeContainer", volume[:-2], "0", stdout=subprocess.DEVNULL)
        self.point.mkdir()
        run("diskutil", "mount", "nobrowse", "-mountPoint", self.point, volume, stdout=subprocess.DEVNULL)
        info = plistlib.loads(output("diskutil", "info", "-plist", self.point))
        if not info["WritableVolume"] or info["BusProtocol"] != "Disk Image" or info["MountPoint"] != str(self.point):
            raise ValueError("Unexpected mount")
        return self.point

    def __exit__(self, *_):
        if self.disk:
            if self.point.is_mount():
                run("diskutil", "unmount", self.point, stdout=subprocess.DEVNULL)
                # It wants a device. For a file it only warns and reports success.
                log = output("fsck_apfs", "-n", self.disk).decode()
                if "appears to be OK" not in log or "warning" in log:
                    raise ValueError("The edited volume fails its check:\n" + log)
            run("hdiutil", "detach", self.disk, stdout=subprocess.DEVNULL)
        if self.point.exists():
            self.point.rmdir()


def programs(top):
    """Each thin arm64e file once, whatever its name or mode."""
    seen = set()

    def look(folder):
        files, folders = [], []
        for e in os.scandir(folder):
            s = e.stat(follow_symlinks=False)
            if stat.S_ISDIR(s.st_mode):
                folders.append(e.path)
            elif stat.S_ISREG(s.st_mode) and s.st_size >= 4096:
                with open(e.path, "rb") as f:
                    head = f.read(12)
                if head[:8] == b"\xcf\xfa\xed\xfe\x0c\0\0\x01" and head[8] == 2:
                    files.append((e.path, s))
        return files, folders
    with ThreadPoolExecutor(8) as pool:
        todo = [top]
        while todo:
            following = []
            for files, folders in pool.map(look, todo):
                following += folders
                for path, s in files:
                    if s.st_ino not in seen:
                        seen.add(s.st_ino)
                        yield Path(path), s
            todo = following


def strip(tool, path, before, scratch):
    """One program in place. Opening it for writing stores it plain."""
    old = path.read_bytes()
    out = scratch / str(before.st_ino)
    log = run(tool, "macho", path, out, stdout=subprocess.PIPE, stderr=subprocess.STDOUT).stdout
    new = out.read_bytes()
    out.unlink()
    if len(new) != len(old) or b"warning:" in log:
        raise ValueError(f"{path}: pacstrip left it in an unexpected state")
    if new == old:
        return 0
    os.chmod(path, stat.S_IMODE(before.st_mode) | stat.S_IWUSR)
    with path.open("r+b") as f:
        f.write(new)
    os.chmod(path, stat.S_IMODE(before.st_mode))    # A write drops set-user-ID, as of ps
    os.utime(path, ns=(before.st_atime_ns, before.st_mtime_ns))
    after = path.stat()
    if (after.st_ino, after.st_size, after.st_mode, after.st_nlink) != (
            before.st_ino, before.st_size, before.st_mode, before.st_nlink) or path.read_bytes() != new:
        raise ValueError(f"{path}: changed more than its contents")
    return sum(a != b for a, b in zip(struct.iter_unpack("<I", old[:len(old) & -4]),
                                      struct.iter_unpack("<I", new[:len(new) & -4])))


def move_apps(top):
    staged, apps, places = top / STAGED, top / "Applications", top / PLACES
    names = sorted(p.name for p in staged.iterdir())
    if len(names) != 50 or names != sorted(p.name for p in places.iterdir()) or \
            any(not (staged / n / "Info.plist").is_file() or (apps / n).exists() for n in names):
        raise ValueError("Expected the 50 staged apps of 24B156 and their placeholders")
    for name in names:
        (staged / name).rename(apps / name)
        if name not in POSTERS:
            shutil.rmtree(places / name)
    return names


def copy(source, target, start, count):
    source.seek(start * PAGE)
    left = count * PAGE
    while left:
        data = source.read(min(left, 1 << 24))
        if not data:
            raise ValueError("Short disk")
        target.write(data)
        left -= len(data)


def build(root, common, index, out):
    receipt = json.loads((root / "inputs.json").read_text())
    disk = root / "test/system.apfs"
    if receipt["archive"] != KNOWN["24B156"][2] or disk.is_symlink() or not disk.is_file():
        raise ValueError("Expected the 24B156 restore receipt and its System disk")
    with disk.open("rb") as f:
        starts, total = containers(f)
    if tuple(b - a for a, b in zip(starts, starts[1:] + [total])) != PAGES:
        raise ValueError("Unexpected 24B156 APFS geometry")
    if shutil.disk_usage(root).free < 60 << 30:
        raise ValueError("Needs 60 GiB of lab space")
    with tempfile.TemporaryDirectory(dir=root, prefix="rebuild-") as tmp:
        work = Path(tmp)
        tool, table = cache_rewrite.build(common, index, work)
        # 1. System. A clone, cut to its container and then grown.
        image = work / "root.apfs"
        run("cp", "-c", disk, image)
        image.chmod(0o600)
        os.truncate(image, PAGES[0] * PAGE)
        os.truncate(image, ROOT_PAGES * PAGE)
        scratch = work / "programs"
        scratch.mkdir()
        with Volume(image, work / "mount") as top:
            with ThreadPoolExecutor(8) as pool:
                done = list(pool.map(lambda p: strip(tool, *p, scratch), programs(top)))
            left = sum(1 for n in done if not n)
            print(f"System: {len(done)} programs, {sum(done)} words changed, {left} without any")
            names = move_apps(top)
            print(f"System: {len(names)} apps in /Applications")
        # 2. The cache, with the table and the function of the kernel.
        header = work / "table.h"
        cache_rewrite.rewrite((tool, table), disk, (starts[1], PAGES[1]), root / "mounted/os", work,
                              header, work / "receipt.json", cache_rewrite.KEEP)
        (work / "apply.c").write_text(APPLY)
        run("clang", "-O2", "-std=gnu11", f"-I{cache_rewrite.TOOLS.parent / 'drivers'}", f"-I{work}",
            work / "apply.c", "-o", work / "apply")
        # 3. One disk.
        made = work / "system.apfs"
        with disk.open("rb") as old, image.open("rb") as first, made.open("xb") as new:
            copy(first, new, 0, ROOT_PAGES)
            new.flush()
            os.lseek(old.fileno(), starts[1] * PAGE, os.SEEK_SET)
            run(work / "apply", starts[1] * PAGE // GROUP, PAGES[1] * PAGE // GROUP, stdin=old, stdout=new)
            new.seek(0, os.SEEK_END)
            copy(old, new, starts[2], PAGES[2])
        with made.open("rb") as f:
            starts, total = containers(f)
            if tuple(b - a for a, b in zip(starts, starts[1:] + [total])) != NEW:
                raise ValueError("Unexpected new geometry")
            f.seek(0)
            digest = hashlib.file_digest(f, "sha256").hexdigest()
        (work / "rebuilt.json").write_text(json.dumps(dict(
            archive=receipt["archive"], source=receipt["disk"], disk=digest, pages=NEW, programs=len(done),
            words=sum(done), apps=names, cache=json.loads((work / "receipt.json").read_text())), indent=2) + "\n")
        publish(root, work, out)
    print(f"{out / 'test/system.apfs'}: {total} pages, SHA-256 {digest}")


def publish(root, made, out):
    """The layout of the private 24B156 directory, for the same build scripts."""
    out.mkdir(mode=0o700, exist_ok=True)
    (out / "test").mkdir(mode=0o700)
    (made / "system.apfs").replace(out / "test/system.apfs")
    (made / "rebuilt.json").replace(out / "inputs.json")
    for name in ("identity.bin", "DeviceTree.bin"):
        shutil.copy2(root / "test" / name, out / "test" / name)
    archive, = root.glob("*_24B156_Restore.ipsw")
    os.link(archive, out / archive.name)
    shutil.copy2(root / "verified.sha256", out / "verified.sha256")


def mount(root, out):
    """Show the build the System volume of the new disk, read only. The Cryptexes are Apple's."""
    folder = out / "mounted"
    folder.mkdir(mode=0o700, exist_ok=True)
    for name in ("os", "app"):
        if not (folder / name).is_symlink():
            (folder / name).symlink_to(root / "mounted" / name)
    point, image = folder / "root", out / "test/root.apfs"
    if point.is_mount():
        return
    image.unlink(missing_ok=True)
    run("cp", "-c", out / "test/system.apfs", image)
    image.chmod(0o600)
    os.truncate(image, ROOT_PAGES * PAGE)
    text = output("hdiutil", "attach", "-nomount", "-readonly", "-noverify", "-noautofsck",
                  "-imagekey", "diskimage-class=CRawDiskImage", image).decode()
    volume, = re.findall(r"^/dev/disk\d+s1", text, re.M)
    point.mkdir(exist_ok=True)
    run("diskutil", "mount", "readOnly", "nobrowse", "-mountPoint", point, volume)


if __name__ == "__main__":
    os.umask(0o077)
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("root", type=Path, help="private 24B156 directory")
    cli.add_argument("common", type=Path, help="pinned HakiOS checkout")
    cli.add_argument("index", type=Path, nargs="?", help="coral_index.h of the original disk. Without it only mount")
    args = cli.parse_args()
    base = args.root.resolve()
    if args.index:
        if (base / "rebuilt/test/system.apfs").exists():
            raise SystemExit("Refusing to replace a rebuilt disk")
        build(base, args.common, args.index.resolve(strict=True), base / "rebuilt")
    mount(base, base / "rebuilt")
