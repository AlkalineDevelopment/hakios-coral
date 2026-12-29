#!/usr/bin/env python3
"""Inventory an authorized read-only Mac mount. Generate a private test header."""

import argparse
import json
import plistlib
import re
import subprocess
import zlib
from pathlib import Path

from ipsw_inventory import KNOWN

CACHE = "System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64e"
VERSION = "System/Library/CoreServices/SystemVersion.plist"
PLISTS = ("System/Library/xpc/launchd.plist", "System/Library/xpc/extensions.plist")
PROGRAMS = (
    "sbin/launchd",
    "usr/lib/dyld",
    "usr/libexec/launchd_cache_loader",
    "usr/libexec/cc_fips_test",
    "usr/libexec/amfid",
)
READS = (
    VERSION,
    *PROGRAMS,
    *PLISTS,
    *(path + ".sig" for path in PLISTS),
    "System/Library/CoreServices/SpringBoard.app/SpringBoard",
    "usr/libexec/backboardd",
    "Applications/Preferences.app/Preferences",
)
PREFIXES = {"root": "/", "os": "/System/Cryptexes/OS/", "app": "/System/Cryptexes/App/"}


def verify(root, build):
    version = KNOWN[build][0]
    info = plistlib.loads((root / VERSION).read_bytes())
    if (info["ProductName"], info["ProductVersion"], info["ProductBuildVersion"]) != (
        "iPhone OS",
        version,
        build,
    ):
        raise ValueError("SystemVersion.plist differs from expected build")
    verify_cmd = ["/usr/bin/codesign", "--verify", "--strict"]
    for path in PROGRAMS:
        subprocess.run([*verify_cmd, root / path], check=True)
    for path in PLISTS:
        subprocess.run(
            [*verify_cmd, "--detached", root / (path + ".sig"), root / path], check=True
        )
    daemons = plistlib.loads((root / PLISTS[0]).read_bytes())["LaunchDaemons"]
    if (
        "/System/Library/LaunchDaemons/com.apple.MobileFileIntegrity.plist"
        not in daemons
    ):
        raise ValueError("Missing MobileFileIntegrity job")
    print(
        f"Mac checked {len(PROGRAMS)} executables and two lists. {len(daemons)} launch daemons."
    )


def rewrite_checks(receipt, size, crc):
    """What the first stage must read with the in-memory rewrite switched on.

    The main cache file has a second CRC. It can hold no code at all, so one
    known instruction in the largest code file shows that the switch works.
    """
    probe = receipt["probe"]
    if receipt["size"] != size or receipt["original_crc"] != crc:
        raise ValueError("The rewrite was made from another cache")
    if (not re.fullmatch(r"dyld_shared_cache_arm64e(\.\w+)*", probe["file"]) or probe["offset"] % 4
            or not 0 < probe["offset"] < 1 << 32 or probe["original"] == probe["rewritten"]):
        raise ValueError("Unexpected instruction in the rewrite receipt")
    path = PREFIXES["os"] + str(Path(CACHE).with_name(probe["file"]))
    return receipt["rewritten_crc"], "\n".join((
        f'#define CORAL_PROBE_FILE "{path}"',
        f'#define CORAL_PROBE_AT {probe["offset"]}u',
        f'#define CORAL_PROBE_WAS 0x{probe["original"]:08x}u',
        f'#define CORAL_PROBE_NOW 0x{probe["rewritten"]:08x}u'))


def checks(mount, build, vmstat=False, receipt=None):
    verify(mount / "root", build)
    version = KNOWN[build][0]
    defines = []
    text = [
        f'#define IOS_RELEASE "{version} / {build}"',
        "static const struct file_check files[] = {",
    ]
    paths_on_root = READS
    if vmstat:
        program = mount / "root/usr/bin/vm_stat"
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", program], check=True)
        if subprocess.check_output(["/usr/bin/lipo", "-archs", program], text=True).strip() != "arm64e":
            raise ValueError("Expected the arm64e vm_stat")
        paths_on_root += ("usr/bin/vm_stat",)
    size = 0
    for part, paths in (
        ("root", paths_on_root),
        ("os", (CACHE,)),
        ("app", ("usr/libexec/webinspectord",)),
    ):
        base = (mount / part).resolve(strict=True)
        for path in paths:
            file = base / path
            if (
                file.resolve(strict=True) != file
                or not 0 < file.stat().st_size < 16 << 20
            ):
                raise ValueError(f"Invalid test file {path}")
            data = file.read_bytes()
            if path == CACHE and not data.startswith(b"dyld_v1  arm64e\0"):
                raise ValueError("Unexpected system cache")
            size += len(data)
            crc = zlib.crc32(data)
            entry = f'"{PREFIXES[part]}{path}", {len(data)}u, 0x{crc:08x}u'
            if receipt is not None:
                other = crc
                if path == CACHE:
                    other, define = rewrite_checks(receipt, len(data), crc)
                    defines.append(define)
                entry += f", 0x{other:08x}u"
            text.append(f"    {{{entry}}},")
    print(
        f"iOS {version} {build}, {len(text) - 2} files ({size} bytes) for transfer checks"
    )
    return "\n".join([*defines, *text, "};", ""])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mount", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--build", required=True, choices=KNOWN)
    parser.add_argument("--vmstat", action="store_true")
    parser.add_argument("--rewrite", type=Path, help="receipt from cache_rewrite.py")
    args = parser.parse_args()
    receipt = json.loads(args.rewrite.read_text()) if args.rewrite else None
    args.output.write_text(checks(args.mount, args.build, args.vmstat, receipt))
