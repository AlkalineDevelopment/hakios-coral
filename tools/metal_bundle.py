#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the Metal plug-in bundle in a folder or in the first stage's APFS image."""
import argparse
from array import array
import hashlib
import importlib.util
import json
from pathlib import Path
import plistlib
import re
import stat
import struct
import sys

NAME = "HakiosMetal.bundle"
SEED = "share/hakios-metal-cache"
FOLDERS = ("", "share", SEED)
SOURCE = "8205f6261fcad999bb2dd76b24e578662f9b92ca"
MESA = "592272df3cf01e85e7db300c449df5061092574d099da275d19e97ef0510f8a6"
STAGE = re.compile(re.escape(SEED) + r"/([0-9a-f]{8})-[0-9a-f]{32}\.stage")
KEY = re.compile(rb"\0([0-9a-f]{24}-a640)\0")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def segments(data):
    """Code sections and the signature of a thin 64-bit arm64e bundle."""
    # Magic, arm64, arm64e with a versioned pointer ABI, MH_BUNDLE
    require(data[:16] == bytes.fromhex("cffaedfe 0c000001 02000080 08000000"), "Expected an arm64e bundle")
    count, size = struct.unpack_from("<II", data, 16)
    require(32 + size <= len(data), "Truncated load commands")
    code, signature, at = [], None, 32
    for _ in range(count):
        command, length = struct.unpack_from("<II", data, at)
        require(length >= 8 and at + length <= 32 + size, "Invalid load command")
        if command == 0x19:  # LC_SEGMENT_64
            for i in range(struct.unpack_from("<I", data, at + 64)[0]):
                section = at + 72 + 80 * i
                bytes_, offset = struct.unpack_from("<QI", data, section + 40)
                if struct.unpack_from("<I", data, section + 64)[0] & 0x80000400:
                    require(offset + bytes_ <= len(data) and not (offset | bytes_) % 4, "Invalid code section")
                    code.append((offset, bytes_))
        elif command == 0x1d:  # LC_CODE_SIGNATURE
            require(signature is None, "Two code signatures")
            signature = struct.unpack_from("<II", data, at + 8)
        at += length
    require(code, "No code section")
    return code, signature


def authenticated(word):
    """An instruction of pointer authentication that is not a hint. It traps here."""
    return ((word & 0xfffffbff) == 0xd65f0bff or (word & 0xfedff800) == 0xd61f0800 or
            (word & 0xffff0000) == 0xdac10000 or (word & 0xffe0fc00) == 0x9ac03000 or
            (word & 0xff200400) == 0xf8200400)


def check_signature(data, signature):
    """Every page against an ad hoc SHA-256 code directory, as the kernel will."""
    require(signature is not None, "The plug-in is not signed")
    offset, size = signature
    require(offset + size == len(data), "The signature is not at the end")
    magic, _, count = struct.unpack_from(">3I", data, offset)
    require(magic == 0xfade0cc0 and 0 < count < 16, "Unexpected signature format")
    slots = dict(struct.unpack_from(">2I", data, offset + 12 + 8 * i) for i in range(count))
    require(0 in slots, "Missing code directory")
    at = offset + slots[0]
    (magic, length, _, flags, hashes, name, _, pages, limit, width, kind, _, shift) = struct.unpack_from(">9I4B", data, at)
    require(magic == 0xfade0c02 and at + length <= len(data) and flags & 2 and (width, kind) == (32, 2),
            "Expected an ad hoc SHA-256 code directory")
    require(data[at + name:data.index(b"\0", at + name)] == b"com.hakios.metal", "Wrong signing identifier")
    require(limit == offset and pages == (limit + (1 << shift) - 1) >> shift, "The signature leaves out code")
    for page in range(pages):
        want = data[at + hashes + 32 * page:at + hashes + 32 * (page + 1)]
        part = data[page << shift:min(limit, (page + 1) << shift)]
        require(hashlib.sha256(part).digest() == want, f"Page {page} differs from its signed hash")


def check_seed(data):
    """The plug-in's own rule for a stage: its mark first, FNV-1a last."""
    require(len(data) > 12 and data[:4] == b"HMC2", "Not a compiled shader")
    value = 0xcbf29ce484222325
    for byte in data[:-8]:
        value = ((value ^ byte) * 0x100000001b3) & 0xffffffffffffffff
    require(value == struct.unpack("<Q", data[-8:])[0], "Damaged compiled shader")


def check(files, key=None):
    """files: relative name to (mode, bytes), with None as the bytes of a folder."""
    require(all(not stat.S_ISLNK(mode) for mode, _ in files.values()), "Unexpected link in the bundle")
    for name in FOLDERS:
        require(name in files and files[name][1] is None and stat.S_IMODE(files[name][0]) == 0o755,
                f"Every program has to pass through /{name}")
    stages = sorted(name for name in files if STAGE.fullmatch(name))
    other = set(files) ^ {*FOLDERS, "HakiosMetal", "Info.plist", *stages}
    require(not other and stages, f"Missing or unexpected files: {sorted(other)}")
    require(stat.S_IMODE(files["HakiosMetal"][0]) == 0o755, "The plug-in cannot be loaded by every program")
    require(all(stat.S_IMODE(files[name][0]) == 0o444 for name in ("Info.plist", *stages)), "Unexpected file mode")
    plist = plistlib.loads(files["Info.plist"][1])
    require(plist["CFBundleExecutable"] == "HakiosMetal" and plist["CFBundlePackageType"] == "BNDL" and
            plist["NSPrincipalClass"] == "HakiosMetalDevice", "Wrong bundle information")
    data = files["HakiosMetal"][1]
    code, signature = segments(data)
    for offset, size in code:
        words = array("I", data[offset:offset + size])
        require(not any(map(authenticated, words)), "Pointer authentication was not rewritten")
    check_signature(data, signature)
    built = KEY.findall(data)
    require(len(built) == 1 and (key is None or built[0].decode() == key), "Wrong shader compiler key")
    require(len({STAGE.fullmatch(name)[1] for name in stages}) == 1, "Compiled shaders of several compilers")
    for name in stages:
        check_seed(files[name][1])
    return built[0].decode(), len(stages)


def read_folder(path):
    files = {}
    for item in (path, *sorted(path.rglob("*"))):
        name = "" if item == path else item.relative_to(path).as_posix()
        mode = item.lstat().st_mode
        files[name] = (mode, item.read_bytes() if stat.S_ISREG(mode) else None)
    return files


def read_stage(image, reader):
    """The same from the finished image, with the pinned HakiOS APFS reader."""
    spec = importlib.util.spec_from_file_location("apfs", reader)
    apfs = importlib.util.module_from_spec(spec)
    sys.modules["apfs"] = apfs
    spec.loader.exec_module(apfs)
    container = apfs.Container(str(image))
    files = {}
    try:
        volume = apfs.pick_volume(container, "Root")
        found = volume.lookup("/" + NAME)
        if not found:
            return files
        pending = [("", found[0])]
        while pending:
            name, number = pending.pop()
            inode = volume.inode(number)
            require((inode.owner, inode.group) == (0, 0), "The bundle does not belong to root")
            files[name] = (inode.mode, None if inode.is_dir else inode.contents())
            if inode.is_dir:
                pending.extend(((name + "/" if name else "") + entry, child)
                               for entry, child, _ in volume.dir_entries(number))
    finally:
        container.close()
    return files


def extract(files, target):
    for name, (mode, data) in sorted(files.items()):
        path = target / name
        if data is None:
            path.mkdir(mode=0o700)
        else:
            with path.open("xb") as out:
                out.write(data)
    for name, (mode, _) in files.items():
        (target / name).chmod(stat.S_IMODE(mode))


def manifest(files, key):
    return {"source": SOURCE, "mesa": MESA, "key": key,
            "files": {name: {"mode": f"{stat.S_IMODE(mode):04o}", "bytes": len(data),
                             "sha256": hashlib.sha256(data).hexdigest()}
                      for name, (mode, data) in sorted(files.items()) if data is not None}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path, help="bundle folder, or the stage with --apfs")
    parser.add_argument("--apfs", type=Path, help="HakiOS tools/apfs/apfs.py, to read an image")
    parser.add_argument("--key", help="expected compiler key")
    parser.add_argument("--extract", type=Path, help="copy the checked files to a new folder")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--manifest", type=Path, help="write the list of files")
    group.add_argument("--compare", type=Path, help="require exactly the files of this list")
    args = parser.parse_args()
    contents = read_stage(args.bundle, args.apfs) if args.apfs else read_folder(args.bundle)
    compiler, seeds = check(contents, args.key)
    result = manifest(contents, compiler)
    if args.compare:
        require(json.loads(args.compare.read_text()) == result, "The bundle differs from the built plug-in")
    if args.manifest:
        with args.manifest.open("x") as out:
            out.write(json.dumps(result, indent=1) + "\n")
    if args.extract:
        extract(contents, args.extract)
    print(f"Verified {NAME}, arm64e, signed, {len(contents['HakiosMetal'][1])} bytes, {seeds} compiled shaders")
