#!/usr/bin/env python3
"""Build the private, fresh RAM volume template from the 24B156 restore."""
import argparse
import os
import re
import stat
import subprocess
from pathlib import Path, PurePosixPath


ROOT = PurePosixPath("/private/var")
LOCALTIME = ROOT / "db/timezone/localtime"
ZONE = "/var/db/timezone/zoneinfo/US/Pacific"
DIR = 4
FILE = 8
LINK = 10


def inventory(lines):
    """Use APFS inode ownership. A Mac mount can show the local user on every file."""
    entries = {}
    for line in lines:
        name, kind, mode, user, group, size, _ = line.rstrip("\n").split("\t")
        path = PurePosixPath(name)
        if (not path.is_relative_to(ROOT) or path == ROOT or ".." in path.parts
                or str(path) != name or path in entries):
            raise ValueError("Invalid restore path")
        relative = path.relative_to(ROOT)
        if relative.parts[0] == "staged_system_apps" or (
                relative.parts[0] == "MobileAsset" and len(relative.parts) > 1):
            continue
        if len(name) >= 128 or not re.fullmatch(r"[A-Za-z0-9 ./_-]+", name):
            raise ValueError("Unsupported template name")
        kind, mode, uid, gid, size = int(kind), int(mode, 8), int(user), int(group), int(size)
        types = {DIR: stat.S_IFDIR, FILE: stat.S_IFREG, LINK: stat.S_IFLNK}
        if (stat.S_IFMT(mode) != types.get(kind) or mode & 0o6000 or
                min(uid, gid, size) < 0 or max(uid, gid) > 65535 or size > 65536):
            raise ValueError("Invalid template inode")
        if kind == LINK and path != LOCALTIME:
            raise ValueError("Unexpected template link")
        if kind == FILE and mode & 0o111:
            raise ValueError("Unexpected executable in data volume")
        entries[path] = (kind, stat.S_IMODE(mode), uid, gid, size)
    for path in entries:
        if path.parent != ROOT and entries.get(path.parent, (None,))[0] != DIR:
            raise ValueError("Missing template directory or link traversal")
    return entries


def render(entries, read):
    """No runtime pointers or Mach-O fixups in the freestanding stage."""
    rows = []
    data = bytearray()
    for path, (kind, mode, uid, gid, size) in sorted(entries.items()):
        if kind == LINK:
            continue  # The stage creates the two timezone links itself.
        offset = len(data)
        if kind == FILE:
            content = read(path)
            if len(content) != size or offset + size > 65536:
                raise ValueError("Template file length mismatch")
            data += content
        rows.append(f'    {{"{path}", 0{mode:o}, {uid}, {gid}, {int(kind == FILE)}, {offset}, {size}}},')
    values = [",".join(map(str, data[i:i + 32])) + "," for i in range(0, len(data), 32)]
    return "\n".join(["static const struct var_entry var_entries[]={", *rows, "};",
                      "static const unsigned char var_bytes[]={", *values, "};", ""])


def generate(tool, disk, mount):
    def apfs(op, name, *options):
        return subprocess.run([tool, op, disk, str(name), *options], check=True,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE).stdout

    entries = inventory(apfs("census", ROOT, "--meta").decode().splitlines())
    # This stage only supports the verified 24B156 input. Missing directories
    # must not silently turn it back into the minimal mount-test volume.
    if [sum(row[0] == k for row in entries.values()) for k in (DIR, FILE, LINK)] != [117, 10, 1]:
        raise ValueError("Unexpected 24B156 data template inventory")
    for leaf in ("datamigrator", "buddy"):
        if entries[ROOT / leaf][0:4] != (DIR, 0o755 if leaf == "datamigrator" else 0o700, 501, 501):
            raise ValueError("Unexpected first-start directory ownership")
    base = mount.resolve(strict=True)
    for path, (kind, mode, _, _, _) in entries.items():
        target = base / path.relative_to("/")
        if kind == LINK:
            if os.readlink(target) != ZONE:
                raise ValueError("Unexpected restore timezone link")
            continue
        if (target.resolve(strict=True) != target or target.is_dir() != (kind == DIR)
                or stat.S_IMODE(target.stat().st_mode) != mode):
            raise ValueError(f"Mounted template differs at {path}")

    def read(path):
        data = apfs("cat", path)
        if data != (base / path.relative_to("/")).read_bytes():
            raise ValueError(f"Mounted template bytes differ at {path}")
        return data

    return render(entries, read)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("tool", "disk", "mount", "output"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    text = generate(args.tool, args.disk, args.mount)
    with args.output.open("x", encoding="ascii") as f:
        f.write(text)
    print("Checked 117 directories, 10 data files and the timezone link against the 24B156 restore")
