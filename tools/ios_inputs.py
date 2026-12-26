#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare a pinned iPhone12,1 restore for a local Mac lab using diskutil image."""

import argparse
import ctypes
import hashlib
import importlib.util
import json
import os
import plistlib
import shutil
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from ios_checks import verify
from ios_sparse import containers
from ipsw_inventory import KNOWN, inventory

DISKUTIL = "/usr/sbin/diskutil"
PARTS = {"root": "OS", "os": "Cryptex1,SystemOS", "app": "Cryptex1,AppOS"}
DEVICE_TREE = "Firmware/all_flash/DeviceTree.n104ap.im4p"
CHUNK = 4 << 20


def device_tree(body):
    """Decode the LZFSE DeviceTree payload using macOS Compression."""
    if body[4:16] != b"\x16\x04IM4P\x16\x04dtre":
        raise ValueError("Incorrect IM4P type")
    pos = body.index(b"bvx2")
    size = int.from_bytes(body[pos - 2 : pos], "big")
    stream = body[pos : pos + size]
    if (
        body[pos - 4 : pos - 2] != b"\x04\x82"
        or len(stream) != size
        or not stream.endswith(b"bvx$")
    ):
        raise ValueError("Unsupported device tree layout")
    decode = ctypes.CDLL("/usr/lib/libcompression.dylib").compression_decode_buffer
    ptr, count = ctypes.c_void_p, ctypes.c_size_t
    decode.argtypes = [ptr, count, ptr, count, ptr, ctypes.c_int]
    decode.restype = count
    out = ctypes.create_string_buffer(CHUNK)
    n = decode(out, len(out), stream, len(stream), None, 0x801)
    if not 0 < n < len(out):
        raise ValueError("Incorrect LZFSE length")
    return out.raw[:n]


def make_identity(tool, tree, out):
    spec = importlib.util.spec_from_file_location("mkidentity", tool)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    parsed, end = mod.parse(tree)
    if end != len(tree) or dict(parsed[0])["target-type"] != b"N104\0":
        raise ValueError("Unexpected device tree target")
    raw = out / "DeviceTree.bin"
    raw.write_bytes(tree)
    subprocess.run(
        [sys.executable, tool, "--blob", out / "identity.bin", raw], check=True
    )


def components(archive):
    manifest = plistlib.loads(archive.read("BuildManifest.plist"))
    item = manifest["BuildIdentities"][0]
    if (item["Info"]["DeviceClass"], item["Info"]["RestoreBehavior"]) != (
        "n104ap",
        "Erase",
    ):
        raise ValueError("Unexpected restore identity")
    paths = {k: item["Manifest"][v]["Info"]["Path"] for k, v in PARTS.items()}
    if item["Manifest"]["DeviceTree"]["Info"]["Path"] != DEVICE_TREE:
        raise ValueError("Missing N104 device tree")
    for name in paths.values():
        if Path(name).name != name or not name.endswith((".dmg.aea", ".dmg")):
            raise ValueError("Unexpected component name")
    return paths


def digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def mount_image(image, point, build, key):
    if point.is_symlink():
        raise ValueError("Mount point is a symlink")
    point.mkdir(exist_ok=True)
    if not point.is_mount():
        if any(point.iterdir()):
            raise ValueError("Refusing to hide existing files under a mount")
        subprocess.run(
            [
                DISKUTIL,
                "image",
                "attach",
                "--readOnly",
                "--nobrowse",
                "--mountPoint",
                point,
                image,
            ],
            check=True,
        )
    info = plistlib.loads(subprocess.check_output([DISKUTIL, "info", "-plist", point]))
    names = {
        "root": build + ".N104OS",
        "os": build + ".N104SystemCryptex",
        "app": "AppCryptex",
    }
    if (
        not point.is_mount()
        or info["MountPoint"] != str(point)
        or info["BusProtocol"] != "Disk Image"
        or info["WritableVolume"]
        or info["WritableMedia"]
        or not info["VolumeName"].endswith(names[key])
    ):
        raise ValueError("Unexpected mount type, build or permissions")


def prepare(base, common, build):
    archive = base / f"iPhone12,1_{KNOWN[build][0]}_{build}_Restore.ipsw"
    if inventory(archive) != build:
        raise ValueError("Wrong archive")
    members, mount, out = (base / name for name in ("members", "mounted", "test"))
    for directory in (members, mount, out):
        directory.mkdir(exist_ok=True)
    tool = common / "arch/arm64/boot/mkidentity.py"
    disk = out / "system.apfs"
    receipts = base / "inputs.json"
    cached = json.loads(receipts.read_text()) if receipts.exists() else {}
    if cached and cached.get("archive") != KNOWN[build][2]:
        raise ValueError("Wrong archive receipt. Use a clean build directory")
    stats = {"archive": KNOWN[build][2], "images": {}}
    with zipfile.ZipFile(archive) as z:
        paths = components(z)
        make_identity(tool, device_tree(z.read(DEVICE_TREE)), out)
        for key, name in paths.items():
            dest = members / name
            if not dest.exists():
                with tempfile.TemporaryDirectory(dir=members) as tmp:
                    f = Path(tmp) / name
                    with z.open(name) as source, f.open("xb") as target:
                        shutil.copyfileobj(source, target, length=CHUNK)
                    f.replace(dest)
            if dest.is_symlink() or dest.stat().st_size != z.getinfo(name).file_size:
                raise ValueError("Bad cached image")
            sha = digest(dest)
            known = cached.get("images", {}).get(name)
            if not known:
                with z.open(name) as source:
                    known = hashlib.file_digest(source, "sha256").hexdigest()
            if sha != known:
                raise ValueError("Cached image differs from restore")
            stats["images"][name] = sha
            mount_image(dest, mount / key, build, key)
    verify(mount / "root", build)
    if disk.exists() and cached.get("disk"):
        if disk.is_symlink() or digest(disk) != cached["disk"]:
            raise ValueError("Cached virtual disk differs from receipt")
        stats["disk"] = cached["disk"]
    else:
        # Convert with the OS utility. Never write a source mount or a physical device.
        if shutil.disk_usage(base).free < 30 << 30:
            raise ValueError("Need 30 GiB free after extracting the three members")
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            path = Path(tmp) / "system.apfs"
            with path.open("xb") as target:
                for key, name in paths.items():
                    raw = Path(tmp) / f"{key}.dmg"
                    subprocess.run(
                        [
                            DISKUTIL,
                            "image",
                            "create",
                            "from",
                            "--format",
                            "RAW",
                            members / name,
                            raw,
                        ],
                        check=True,
                    )
                    with raw.open("rb") as source:
                        shutil.copyfileobj(source, target, length=CHUNK)
                    raw.unlink()
            with path.open("rb") as stream:
                containers(stream)
            stats["disk"] = digest(path)
            if disk.exists():
                if disk.is_symlink() or digest(disk) != stats["disk"]:
                    raise ValueError(
                        "Existing untracked image differs. Leaving it unchanged"
                    )
            else:
                path.replace(disk)
    with disk.open("rb") as stream:
        starts, blocks = containers(stream)
    receipts.write_text(json.dumps(stats, indent=2) + "\n")
    print(f"{build} ready. Starts {starts}, {blocks} blocks, SHA-256 {stats['disk']}")


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", choices=KNOWN)
    args = parser.parse_args()
    lab = Path(
        os.environ.get("CORAL_LAB", Path.home() / "Developer/coral-lab")
    ).resolve()
    common = Path(os.environ.get("HAKIOS", lab / "hakios-dev")).resolve()
    if sys.platform != "darwin":
        parser.error("Requires macOS diskutil image and Compression")
    revision = subprocess.check_output(
        ["git", "-C", common, "rev-parse", "HEAD"], text=True
    ).strip()
    if revision != "af2c28996adea7dabcc63fe323a8170e1e8b9dd3":
        parser.error("Wrong common revision")
    subprocess.run(
        [
            "git",
            "-C",
            common,
            "diff",
            "--exit-code",
            "HEAD",
            "--",
            "arch/arm64/boot/mkidentity.py",
        ],
        check=True,
    )
    prepare(lab / "private/apple" / args.build, common, args.build)
